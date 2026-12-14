#!/usr/bin/env python3
"""Shiftloom RIFE 4.26 interpolation worker, protocol ``shiftloom-rife-1`` (Frame Repair r3, T2).

A thin, pinned, local-only frame-interpolation bridge. Rust (T4) owns decode, frame order, attempt
lifetime, cancellation policy and publication. This process only runs the pinned RIFE 4.26 model on
the frames Rust supplies and returns the interpolated frame in memory: no temp images, no output
files, no network. One process serves many requests; the weights stay loaded.

Framing (every message, both directions): a 4-byte big-endian payload length, then the payload.
The first payload byte is the tag:

  'J' (0x4A)  JSON control/event, UTF-8, <= 64 KiB
  'R' (0x52)  interpolation request (host -> worker):
              16-byte struct ">IId": width u32, height u32, timestep float64 (any finite value)
              then img0: width*height*3 uint8 RGB, row-major HWC, [0,255]
              then img1: the same. The payload must be exactly 17 + 6*width*height bytes.
  'F' (0x46)  float interpolation request (host -> worker), transport "f32-extended-1":
              the same 16-byte ">IId" header
              then img0: width*height*3 float32 little-endian RGB, row-major HWC, finite, [0,1]
              then img1: the same. The payload must be exactly 17 + 24*width*height bytes.
              The host owns any normalization; no 8-bit stage and no clamping happens here.
  'I' (0x49)  interpolated frame (worker -> host):
              8-byte struct ">II": width, height
              then width*height*3 float32 little-endian RGB, row-major HWC, [0,1] (not clamped)

  host -> worker JSON ops:
    open    {"proto", "op": "open", "id", "nonce", "runtime_dir", "backend": "cuda" | "cpu"}
    cancel  {"proto", "op": "cancel", "id", "nonce"}
    close   {"proto", "op": "close", "id", "nonce"}
  worker -> host JSON events:
    ready     {"event": "ready", "id", "nonce", "protocol", "adapter", "backend", "device",
               "device_name", "torch", "python", "source_tree_sha256", "flownet_sha256",
               "runtime_lock_sha256", "manifest_sha256", "transport": "f32-extended-1"}
    result    {"event": "result", "id", "seq", "nonce", "width", "height", "sha256",
               "dtype": "float32", "layout": "HWC", "range": [0, 1]}
              ("sha256" covers the whole 'I' payload: tag + header + pixels)
    error     {"event": "error", "id", "code", "message"}
    cancelled {"event": "cancelled", "id", "nonce"}

Contract: geometry is padded to a multiple of 64 with replicate padding and the result is cropped
back to the exact requested size (IFBlock's 1/16 -> x16 interpolation requires it); scale is fixed
at 1.0; fp32 end to end, no autocast; one request in flight, processed strictly in order ("seq"
counts requests). The model call is ``RIFE_HDv3.Model.inference(img0, img1, timestep, scale=1.0)``
returning ``merged[-1]``, RGB [0,1] NCHW. ``cancel`` is cooperative: it takes effect between
requests and after the in-flight result is delivered, then the worker exits. There is no fallback
of any kind: a missing CUDA device, a digest/key/shape mismatch or an oversized message is an error
event, never a silent CPU run, resize or partial result.

Exit codes: 0 clean close / EOF / cancelled, 2 protocol or runtime failure, 3 CUDA out of memory,
4 unexpected exception.
"""
from __future__ import annotations

import hashlib
import json
import math
import os
import queue
import struct
import sys
import threading
from pathlib import Path

PROTOCOL = "shiftloom-rife-1"
ADAPTER = "shiftloom-rife-worker-1"
MAX_JSON = 64 * 1024
MAX_PAYLOAD = 128 * 1024 * 1024 + 64  # covers two 4K uint8 frames plus header; larger is an error
MAX_DIM = 16384
PAD = 64

# Pinned RIFE 4.26 inputs; tools/rife_setup.py stages exactly these (archive + MIT commit).
HF_REV = "01fdc7e97404120c243c3ea7b427046e5dc7643e"
PR_COMMIT = "bbfd2ea90910789a860ea3e2b32a240cd577b75e"
FLOWNET_BYTES = 24636301
FLOWNET_SHA = "45c7f74156704769dc9f85cfcaf8552e1e926f9399dcfa3a553dee88fac6f53f"

TAG_JSON = 0x4A  # 'J'
TAG_REQ = 0x52   # 'R'
TAG_IMG = 0x49   # 'I'
TAG_REQ_F = 0x46  # 'F'
TRANSPORT = "f32-extended-1"

# Start-up code: prioritize Torch DLLs when the worker is launched on Windows (corridorkey precedent).
if os.name == "nt":
    import ctypes

    venv_bin = Path(sys.executable).parent
    torch_lib = venv_bin.parent / "Lib" / "site-packages" / "torch" / "lib"
    if torch_lib.is_dir():
        try:
            os.add_dll_directory(str(torch_lib))
            ctypes.windll.kernel32.SetDllDirectoryW(str(torch_lib))
        except OSError:
            pass
    os.environ.setdefault("KMP_DUPLICATE_LIB_OK", "TRUE")

os.environ["HF_HUB_OFFLINE"] = "1"
os.environ["TRANSFORMERS_OFFLINE"] = "1"
os.environ["PYTHONDONTWRITEBYTECODE"] = "1"
sys.dont_write_bytecode = True

# The protocol owns stdout as binary frames; everything a library prints goes to stderr.
_OUT = sys.stdout.buffer
sys.stdout = sys.stderr
_LOCK = threading.Lock()


def note(text):
    try:
        sys.stderr.write("[rife-worker] " + text + "\n")
        sys.stderr.flush()
    except Exception:
        pass


def send_frame(tag, payload):
    data = bytes([tag]) + payload
    with _LOCK:
        _OUT.write(struct.pack(">I", len(data)))
        _OUT.write(data)
        _OUT.flush()


def send(obj):
    body = json.dumps(obj, separators=(",", ":")).encode()
    if len(body) > MAX_JSON:
        raise RuntimeError("outgoing message too large")
    send_frame(TAG_JSON, body)


class Fail(Exception):
    def __init__(self, code, message):
        super().__init__(message)
        self.code = code
        self.message = message


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def tree_sha256(root):
    """Digest of every regular file under ``root`` (relative path + content digest), sorted."""
    h = hashlib.sha256()
    for base, dirs, files in os.walk(root):
        dirs[:] = sorted(d for d in dirs if d != "__pycache__")
        for name in sorted(files):
            if name.endswith(".pyc"):
                continue
            p = os.path.join(base, name)
            if os.path.islink(p):
                raise Fail("source_tree", "the RIFE source contains a symbolic link")
            h.update(os.path.relpath(p, root).replace(os.sep, "/").encode() + b"\0" + sha256_file(p).encode() + b"\n")
    return h.hexdigest()


class Inbox:
    """stdin reader thread: framed messages in order; ``cancel`` is queued and recognized by the main loop."""

    def __init__(self):
        self.q = queue.Queue()
        self.nonce = None
        threading.Thread(target=self._read, daemon=True).start()

    def _read(self):
        try:
            while True:
                head = sys.stdin.buffer.read(4)
                if len(head) < 4:
                    break
                n = struct.unpack(">I", head)[0]
                if n == 0 or n > MAX_PAYLOAD:
                    raise Fail("protocol", f"message length {n} is out of bounds")
                chunks = []
                left = n
                while left:
                    b = sys.stdin.buffer.read(left)
                    if not b:
                        raise EOFError()
                    chunks.append(b)
                    left -= len(b)
                payload = b"".join(chunks)
                tag, body = payload[0], payload[1:]
                if tag == TAG_JSON:
                    if len(body) > MAX_JSON:
                        raise Fail("protocol", "incoming JSON message too large")
                    try:
                        msg = json.loads(body)
                    except Exception:
                        raise Fail("protocol", "invalid JSON")
                    if not isinstance(msg, dict) or msg.get("proto") != PROTOCOL:
                        raise Fail("protocol", "unsupported protocol")
                    self.q.put(("msg", msg))
                elif tag == TAG_REQ:
                    self.q.put(("infer", body))
                elif tag == TAG_REQ_F:
                    self.q.put(("infer_f", body))
                else:
                    raise Fail("protocol", f"unknown message tag {tag:#04x}")
        except BaseException as e:  # EOF ends the session; anything else is a protocol failure
            self.q.put(("bad", e if isinstance(e, Fail) else Fail("protocol", f"{type(e).__name__}: {e}")))
        finally:
            self.q.put(("eof", None))

    def get(self):
        kind, v = self.q.get()
        if kind == "bad":
            raise v
        if kind == "eof":
            raise EOFError()
        return kind, v


def load_runtime(msg):
    runtime = os.path.realpath(msg["runtime_dir"])
    if not os.path.isdir(runtime):
        raise Fail("runtime", "the runtime directory does not exist")
    manifest_path = os.path.join(runtime, "manifest.json")
    with open(manifest_path, "rb") as f:
        manifest_bytes = f.read()
    manifest = json.loads(manifest_bytes)
    if manifest.get("schema") != "shiftloom-rife-runtime-1":
        raise Fail("manifest", "the runtime manifest has an unexpected schema")
    if manifest.get("hf_revision") != HF_REV or manifest.get("practical_rife_commit") != PR_COMMIT:
        raise Fail("manifest", "the runtime manifest does not name the pinned RIFE inputs")
    source = os.path.join(runtime, "source")
    flownet = os.path.join(source, "weights", "flownet.pkl")
    note("checking the staged runtime")
    if os.path.getsize(flownet) != FLOWNET_BYTES or sha256_file(flownet) != FLOWNET_SHA:
        raise Fail("flownet", "flownet.pkl is not the pinned RIFE 4.26 weights")
    if manifest.get("flownet", {}).get("sha256") != FLOWNET_SHA:
        raise Fail("manifest", "the manifest does not pin the flownet digest")
    tree = tree_sha256(source)
    if tree != manifest.get("source_tree_sha256"):
        raise Fail("source_tree", "the staged RIFE source differs from its recorded digest")
    lock_sha = sha256_file(os.path.join(runtime, "runtime-lock.txt"))
    if lock_sha != manifest.get("runtime_lock_sha256"):
        raise Fail("runtime_lock", "runtime-lock.txt differs from the manifest")

    backend = msg.get("backend", "cuda")
    if backend not in ("cuda", "cpu"):
        raise Fail("backend", f"unknown backend {backend!r}")
    import torch

    if backend == "cuda" and not torch.cuda.is_available():
        raise Fail("no_cuda", "no CUDA device is available for RIFE 4.26")  # never a silent CPU fallback
    device = torch.device("cuda:0" if backend == "cuda" else "cpu")
    note(f"torch {torch.__version__} imported; backend {backend}")

    sys.path.insert(0, source)
    import RIFE_HDv3

    model = RIFE_HDv3.Model()
    model.eval()
    # Explicit safe load: tensors only, then an exact key/shape match (strict=True rejects any
    # missing, unexpected or mis-shaped parameter; the upstream strict=False partial match is banned).
    state = torch.load(flownet, map_location=device, weights_only=True)
    if not isinstance(state, dict) or not all(isinstance(v, torch.Tensor) for v in state.values()):
        raise Fail("weights", "flownet.pkl did not load as a plain tensor state dict")
    keys = list(state)
    if keys and all(k.startswith("module.") for k in keys):  # DDP-saved checkpoint, same strip as upstream
        state = {k[len("module."):]: v for k, v in state.items()}
    # The pinned 4.26 checkpoint carries training-only parameters (teacher.*, caltime.*) that the
    # inference IFNet does not define. Drop exactly those two namespaces; strict=True still
    # rejects any other unexpected, missing or mis-shaped key.
    state = {k: v for k, v in state.items() if not (k.startswith("teacher.") or k.startswith("caltime."))}
    model.flownet.load_state_dict(state, strict=True)
    model.flownet.to(device)
    note("model ready on " + ("cuda:0" if backend == "cuda" else "cpu"))

    ident = {
        "event": "ready",
        "protocol": PROTOCOL,
        "adapter": ADAPTER,
        "backend": backend,
        "device": device.type,
        "device_name": torch.cuda.get_device_name(0) if backend == "cuda" else "cpu",
        "torch": torch.__version__,
        "python": sys.version.split()[0],
        "source_tree_sha256": tree,
        "flownet_sha256": FLOWNET_SHA,
        "runtime_lock_sha256": lock_sha,
        "manifest_sha256": hashlib.sha256(manifest_bytes).hexdigest(),
        "transport": TRANSPORT,
    }
    return model, torch, device, ident


def run_model(model, torch, device, t0, t1, w, h, timestep):
    """Run the pinned model on two CPU NCHW float32 [0,1] tensors; return HWC ``<f4``."""
    import numpy as np
    import torch.nn.functional as F

    def to_model(t):
        t = t.to(device)
        # Pad to a multiple of 64 (replicate) so IFBlock's 1/16 -> x16 interpolation is exact;
        # the result is cropped back to the requested size below.
        ph, pw = (-h) % PAD, (-w) % PAD
        return F.pad(t, (0, pw, 0, ph), mode="replicate") if (ph or pw) else t

    with torch.inference_mode():
        out = model.inference(to_model(t0), to_model(t1), timestep=float(timestep), scale=1.0)
    out = out[:, :, :h, :w]  # exact crop back to the requested geometry
    return np.ascontiguousarray(out.detach().to("cpu", dtype=torch.float32).permute(0, 2, 3, 1)[0],
                                dtype=np.dtype("<f4"))


def interpolate(model, torch, device, body):
    import numpy as np

    if len(body) < 16:
        raise Fail("frame_size", "an interpolation request is too short")
    w, h, timestep = struct.unpack(">IId", body[:16])
    if not (1 <= w <= MAX_DIM and 1 <= h <= MAX_DIM):
        raise Fail("geometry", f"frame dimensions {w}x{h} are out of bounds")
    if len(body) != 16 + 6 * w * h:
        raise Fail("frame_size", f"request payload is {len(body)} bytes, expected {16 + 6 * w * h}")
    if not math.isfinite(timestep):
        raise Fail("timestep", "the timestep must be a finite float")
    img0 = np.frombuffer(body[16:16 + 3 * w * h], dtype=np.uint8).reshape(h, w, 3)
    img1 = np.frombuffer(body[16 + 3 * w * h:16 + 6 * w * h], dtype=np.uint8).reshape(h, w, 3)

    def to_tensor(arr):
        return torch.from_numpy(arr).permute(2, 0, 1).unsqueeze(0).float().div_(255.0)

    frame = run_model(model, torch, device, to_tensor(img0), to_tensor(img1), w, h, timestep)
    return w, h, frame.tobytes()


def interpolate_f(model, torch, device, body):
    import numpy as np

    if len(body) < 16:
        raise Fail("frame_size", "an interpolation request is too short")
    w, h, timestep = struct.unpack(">IId", body[:16])
    if not (1 <= w <= MAX_DIM and 1 <= h <= MAX_DIM):
        raise Fail("geometry", f"frame dimensions {w}x{h} are out of bounds")
    if len(body) != 16 + 24 * w * h:
        raise Fail("frame_size", f"request payload is {len(body)} bytes, expected {16 + 24 * w * h}")
    if not math.isfinite(timestep):
        raise Fail("timestep", "the timestep must be a finite float")
    img0 = np.frombuffer(body[16:16 + 12 * w * h], dtype=np.dtype("<f4")).reshape(h, w, 3)
    img1 = np.frombuffer(body[16 + 12 * w * h:16 + 24 * w * h], dtype=np.dtype("<f4")).reshape(h, w, 3)
    for img in (img0, img1):
        if not (np.isfinite(img).all() and img.min() >= 0.0 and img.max() <= 1.0):
            raise Fail("frame_values", "float donor values must be finite and within [0,1]")

    def to_tensor(arr):
        # astype copies into a writable native-endian array; the values are unchanged.
        return torch.from_numpy(arr.astype(np.float32)).permute(2, 0, 1).unsqueeze(0)

    frame = run_model(model, torch, device, to_tensor(img0), to_tensor(img1), w, h, timestep)
    if not np.isfinite(frame).all():
        raise Fail("nonfinite", "the interpolated frame holds non-finite values")
    return w, h, frame.tobytes()


def main():
    # Import the heavy native modules BEFORE the stdin reader thread exists (matanyone2 precedent:
    # a daemon thread blocked in a stdio read deadlocks OpenBLAS DLL init on Windows).
    try:
        import numpy  # noqa: F401
        import torch  # noqa: F401
    except Exception:
        pass  # load_runtime re-imports and reports the failure on "open"
    inbox = Inbox()
    model = torch = device = None
    seq = 0
    try:
        while True:
            kind, v = inbox.get()
            if kind in ("infer", "infer_f"):
                if model is None:
                    raise Fail("protocol", "an interpolation request arrived before open")
                seq += 1
                step = interpolate_f if kind == "infer_f" else interpolate
                w, h, pixels = step(model, torch, device, v)
                payload = struct.pack(">II", w, h) + pixels
                if len(payload) + 1 > MAX_PAYLOAD:
                    raise Fail("geometry", "the interpolated frame exceeds the message bound")
                send_frame(TAG_IMG, payload)
                # Binary requests carry no id; correlation is by seq and strict order (one in flight).
                send({"event": "result", "id": None, "seq": seq, "nonce": inbox.nonce,
                      "width": w, "height": h, "sha256": hashlib.sha256(bytes([TAG_IMG]) + payload).hexdigest(),
                      "dtype": "float32", "layout": "HWC", "range": [0, 1]})
                continue
            op = v.get("op")
            rid = v.get("id")
            if op == "open":
                if model is not None:
                    raise Fail("protocol", "already open")
                inbox.nonce = v["nonce"]
                model, torch, device, ident = load_runtime(v)
                send({**ident, "id": rid, "nonce": inbox.nonce})
            elif op == "cancel":
                send({"event": "cancelled", "id": rid, "nonce": inbox.nonce})
                return 0
            elif op == "close":
                return 0
            else:
                raise Fail("protocol", f"unknown op {op!r}")
    except EOFError:
        return 0
    except Fail as e:
        send({"event": "error", "id": None, "code": e.code, "message": e.message})
        return 2
    except torch_oom() as e:
        send({"event": "error", "id": None, "code": "out_of_memory", "message": str(e)[:2000]})
        return 3
    except Exception as e:
        import traceback

        traceback.print_exc(file=sys.stderr)
        send({"event": "error", "id": None, "code": "exception", "message": f"{type(e).__name__}: {e}"[:2000]})
        return 4


def torch_oom():
    try:
        import torch

        return torch.cuda.OutOfMemoryError
    except Exception:
        return ()


def leave(code):
    """Flush the protocol and log streams, then exit without interpreter finalization (the daemon
    stdin reader holds the stdio buffer lock; matanyone2 precedent)."""
    for stream in (_OUT, sys.stderr):
        try:
            stream.flush()
        except Exception:
            pass
    os._exit(code)


if __name__ == "__main__":
    try:
        code = main()
    except BaseException:
        import traceback

        traceback.print_exc()
        code = 1
    leave(code)