#!/usr/bin/env python3
"""Shiftloom GIMM-VFI / BiM-VFI worker: the RIFE worker protocol ``shiftloom-rife-1`` with more models.

This wrapper imports the unchanged ``rife_worker.py`` (its sha256 is pinned below, so a qualified
profile still covers the code that runs) and replaces three of its module globals: ``load_runtime``,
``run_model`` and ``MAX_PAYLOAD``. Everything else (framing, request parsing, ordering, error and exit
codes, cancel/close) is RIFE's. The ``open`` message may carry ``"model": "gimm" | "bim"``; without a
model (or ``"rife"``) the RIFE behaviour is exactly the original.

Runtime layout (``<runtime>`` = ``python/vfi``; written by ``runtime/vfi_setup.py``):
  manifest.json, runtime-lock.txt,
  source/gimm/{src, configs/gimmvfi/gimmvfi_f_arb.yaml, pretrained_ckpt/{gimmvfi_f_arb_lpips.pt,flowformer_sintel.pth}}
  source/bim/{modules, utils, pretrained/bim_vfi.pth}
  manifest.json: {"schema": "shiftloom-vfi-runtime-1", "runtime_lock_sha256",
                  "models": {"gimm": {"source_tree_sha256", "checkpoint_sha256", "flowformer_sha256"},
                             "bim":  {"source_tree_sha256", "checkpoint_sha256"}}}

GIMM-VFI: fp32, motion estimated at ds_factor = min(0.5, 960 / max(w, h)), frame padded to 32
(replicate, split top/bottom and left/right like the repo's InputPadder), full-size output.
BiM-VFI: pyr_level 6 (the measured setting), padded by the model itself; the final-level synthesis runs
tiled with tile_cfg (n, n, 128, 36), n = ceil(sqrt(padded_pixels / (1920 x 1152))), None when n == 1.
Out of graphics memory is RIFE's named error path (exit code 3); no retry, no CPU fallback.
"""
import hashlib
import json
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
RIFE_WORKER_SHA256 = "c696d26ce65d864ee586e0a173b287f269c89d3c700f63e3eceb3929177250ed"
VFI_MAX_PAYLOAD = 1024 * 1024 * 1024 + 64  # 8K float32 request = 796 MB; the u32 frame header is the only hard limit
MANIFEST_SCHEMA = "shiftloom-vfi-runtime-1"
ADAPTER_VFI = "shiftloom-vfi-worker-1"

GIMM_CKPT = ("pretrained_ckpt/gimmvfi_f_arb_lpips.pt", 122823503,
             "f2d52a1424d857a921e56fb82d9312ec27d58bbcbd58a7c3534593b9e6157858")
GIMM_FLOWFORMER = ("pretrained_ckpt/flowformer_sintel.pth", 65066969,
                   "a7ae0cf958312bea17a0b01fe95b34a4fe3ff0c937d0dee3afeec872bd506ac8")
BIM_CKPT = ("pretrained/bim_vfi.pth", 82749822,
            "510cbcb07a7f8fcb17b4da241bbee2a6e20a8eb9bb423cf4df4815b7cd6d1cc0")
GIMM_CONFIG = "configs/gimmvfi/gimmvfi_f_arb.yaml"
BIM_PYR_LEVEL = 6          # measured setting; padded 1080p = 1920x1152, 4K = 3840x2176
BIM_REF_PIXELS = 1920 * 1152
BIM_TILE_OVERLAP, BIM_TILE_GUARD = 128, 36
GIMM_PAD = 32
# Smallest frame either model accepts, both dimensions. BiM runs forward at pyr_level 6 (division by 2**7 = 128):
# a 128 px side leaves a 1x1 feature map at the deepest level and InstanceNorm refuses it; 256 is the smallest
# multiple that leaves 2x2 (measured: 256x256 runs). GIMM's FlowFormer builds a 4-level correlation pyramid
# on features at ds/8 (ds 0.5 for small frames): a 64 px side gives a 1x1 level and avg_pool fails; 256 px gives
# 16 px features, enough for every level (measured: 256x256 runs). Smaller requests are padded to this, larger are untouched.
VFI_MIN_SIDE = 256
VFI_MEM_FRACTION = 0.896   # the P2c-2 measurement that fit (BiM 4K, 20.78 GiB reserved) ran under this cap

# The sha256 check runs before the module is imported, so unqualified code never executes.
sys.dont_write_bytecode = True


def _refuse(message):
    body = json.dumps({"event": "error", "id": None, "code": "worker_sha", "message": message},
                      separators=(",", ":")).encode()
    out = sys.stdout.buffer
    out.write(struct.pack(">I", len(body) + 1) + b"J" + body)
    out.flush()
    os._exit(2)


def _import_rife_worker():
    path = os.path.join(HERE, "rife_worker.py")
    with open(path, "rb") as f:
        actual = hashlib.sha256(f.read()).hexdigest()
    if actual != RIFE_WORKER_SHA256:
        _refuse("rife_worker.py differs from the version this wrapper is qualified for")
    sys.path.insert(0, HERE)
    import rife_worker as rw
    return rw


rw = _import_rife_worker()
Fail = rw.Fail
_rife_load_runtime = rw.load_runtime
_rife_run_model = rw.run_model
rw.MAX_PAYLOAD = VFI_MAX_PAYLOAD


def _preimport_native():
    """Windows native-DLL import deadlock: a module whose DLL initialises for the first time while
    rife_worker's stdin reader thread is blocked in a read never returns (seen at ``import scipy.special``
    inside ``load_runtime``). rife_worker.main() starts that thread, so everything native that the model
    import chains pull in is imported here, at module level, before main() runs. A missing module (the RIFE
    runtime has no cupy) is skipped; the model's own import then reports it on ``open``."""
    import importlib

    for mod in ("numpy", "torch", "scipy.special", "scipy.interpolate", "scipy.ndimage", "scipy.linalg",
                "cupy", "yaml", "einops", "omegaconf", "timm"):
        try:
            importlib.import_module(mod)
        except Exception:
            pass


_preimport_native()


def note(text):
    rw.note("vfi: " + text)


class VfiModel:
    """What load_runtime returns for gimm/bim; RIFE keeps returning its own model object."""

    def __init__(self, name, net, source):
        self.name = name
        self.net = net
        self.source = source


def _check_file(root, spec, manifest_value, what):
    rel, nbytes, sha = spec
    path = os.path.join(root, rel)
    if os.path.getsize(path) != nbytes or rw.sha256_file(path) != sha:
        raise Fail("weights", f"{what} is not the pinned file")
    if manifest_value != sha:
        raise Fail("manifest", f"the manifest does not pin the {what} digest")
    return path


def _stage_check(msg):
    runtime = os.path.realpath(msg["runtime_dir"])
    if not os.path.isdir(runtime):
        raise Fail("runtime", "the runtime directory does not exist")
    with open(os.path.join(runtime, "manifest.json"), "rb") as f:
        manifest_bytes = f.read()
    manifest = json.loads(manifest_bytes)
    if manifest.get("schema") != MANIFEST_SCHEMA:
        raise Fail("manifest", "the runtime manifest has an unexpected schema")
    lock_sha = rw.sha256_file(os.path.join(runtime, "runtime-lock.txt"))
    if lock_sha != manifest.get("runtime_lock_sha256"):
        raise Fail("runtime_lock", "runtime-lock.txt differs from the manifest")
    return runtime, manifest, manifest_bytes, lock_sha


def load_runtime(msg):
    name = msg.get("model", "rife")
    if name == "rife":
        return _rife_load_runtime(msg)
    if name not in ("gimm", "bim"):
        raise Fail("model", f"unknown model {name!r}")
    backend = msg.get("backend", "cuda")
    if backend != "cuda":
        raise Fail("backend", f"{name} runs on CUDA only; the CPU backend is refused")
    runtime, manifest, manifest_bytes, lock_sha = _stage_check(msg)
    entry = manifest.get("models", {}).get(name)
    if not isinstance(entry, dict):
        raise Fail("manifest", f"the manifest has no {name} entry")
    source = os.path.join(runtime, "source", name)
    note(f"checking the staged {name} runtime")
    ckpt_spec = GIMM_CKPT if name == "gimm" else BIM_CKPT
    ckpt = _check_file(source, ckpt_spec, entry.get("checkpoint_sha256"), f"{name} checkpoint")
    if name == "gimm":
        _check_file(source, GIMM_FLOWFORMER, entry.get("flowformer_sha256"), "FlowFormer checkpoint")
    tree = rw.tree_sha256(source)
    if tree != entry.get("source_tree_sha256"):
        raise Fail("source_tree", f"the staged {name} source differs from its recorded digest")

    import torch

    if not torch.cuda.is_available():
        raise Fail("no_cuda", f"no CUDA device is available for {name}")  # never a silent CPU fallback
    device = torch.device("cuda:0")
    # Same per-process cap as the measured run: the allocator frees its cache and stays inside the card
    # instead of spilling into shared memory on Windows. A real out-of-memory still raises (exit code 3).
    torch.cuda.set_per_process_memory_fraction(VFI_MEM_FRACTION, 0)
    note(f"torch {torch.__version__} imported")

    if name == "gimm":
        # FlowFormer reads pretrained_ckpt/flowformer_sintel.pth relative to the working directory.
        os.chdir(source)
        sys.path.insert(0, os.path.join(source, "src"))
        from models import create_model
        from utils.config import augment_defaults, load_config

        config = augment_defaults(load_config(os.path.join(source, GIMM_CONFIG)))
        net, _ = create_model(config.arch)
        net = net.to(device)
        state = torch.load(ckpt, map_location="cpu", weights_only=True)
        net.load_state_dict(state["state_dict"], strict=True)
    else:
        import types

        sys.path.insert(0, source)
        for mod_name, rel in (("modules", "modules"), ("modules.components", "modules/components"), ("utils", "utils")):
            mod = types.ModuleType(mod_name)
            mod.__path__ = [os.path.join(source, rel)]
            sys.modules[mod_name] = mod
        sys.modules["modules.components"].register = lambda reg_name: (lambda cls: cls)
        from modules.components.bim_vfi.bim_vfi import BiMVFI

        net = BiMVFI(pyr_level=3, feat_channels=32)
        state = torch.load(ckpt, map_location="cpu", weights_only=False)  # the repo's own pickle
        net.load_state_dict(state["model"])
        net = net.to(device)
        if not hasattr(type(net.sn), "forward_tiled"):
            raise Fail("patch", "the staged BiM source lacks the tiled-synthesis patch")
    net.eval()
    model = VfiModel(name, net, source)

    # One tiny pair so the cupy kernels compile inside the open deadline.
    side = VFI_MIN_SIDE
    pair = torch.linspace(0, 1, side * side * 3).reshape(1, 3, side, side)
    run_model(model, torch, device, pair, pair.flip(3), side, side, 0.5)
    note(f"{name} ready on cuda:0")

    ident = {
        "event": "ready",
        "protocol": rw.PROTOCOL,
        "adapter": ADAPTER_VFI,
        "model": name,
        "backend": "cuda",
        "device": "cuda",
        "device_name": torch.cuda.get_device_name(0),
        "torch": torch.__version__,
        "python": sys.version.split()[0],
        "source_tree_sha256": tree,
        "flownet_sha256": ckpt_spec[2],
        "runtime_lock_sha256": lock_sha,
        "manifest_sha256": hashlib.sha256(manifest_bytes).hexdigest(),
        "transport": rw.TRANSPORT,
    }
    return model, torch, device, ident


def _gimm_forward(model, torch, device, t0, t1, w, h, t):
    import torch.nn.functional as F

    ds = min(0.5, 960.0 / max(w, h))
    pad_h = (((h // GIMM_PAD) + 1) * GIMM_PAD - h) % GIMM_PAD
    pad_w = (((w // GIMM_PAD) + 1) * GIMM_PAD - w) % GIMM_PAD
    pad = [pad_w // 2, pad_w - pad_w // 2, pad_h // 2, pad_h - pad_h // 2]

    def prep(x):
        return F.pad(x.to(device), pad, mode="replicate") if any(pad) else x.to(device)

    xs = torch.cat((prep(t0).unsqueeze(2), prep(t1).unsqueeze(2)), dim=2)
    coord = [(model.net.sample_coord_input(1, xs.shape[-2:], [t], device=device, upsample_ratio=ds), None)]
    ts = [t * torch.ones(1, device=device, dtype=torch.float32)]
    out = model.net(xs, coord, t=ts, ds_factor=ds)["imgt_pred"][0]
    top, left = pad[2], pad[0]
    out = out[:, :, top:top + h, left:left + w].clamp(0, 1)
    return out, f"ds_factor={ds:g}"


def _bim_forward(model, torch, device, t0, t1, w, h, t):
    div = 2 ** (BIM_PYR_LEVEL + 1)
    padded = (-(-h // div) * div) * (-(-w // div) * div)
    n = 1
    while n * n * BIM_REF_PIXELS < padded:
        n += 1
    model.net.sn.tile_cfg = (n, n, BIM_TILE_OVERLAP, BIM_TILE_GUARD) if n > 1 else None
    ts = torch.full((1, 1, 1), float(t), dtype=torch.float32, device=device)
    out = model.net(img0=t0.to(device), img1=t1.to(device), time_step=ts, pyr_level=BIM_PYR_LEVEL)["imgt_pred"]
    return out.clamp(0, 1), f"tiles={n}x{n}"


def run_model(model, torch, device, t0, t1, w, h, timestep):
    """RIFE's own function for RIFE; GIMM/BiM: two CPU NCHW float32 [0,1] tensors in, HWC ``<f4`` out."""
    if not isinstance(model, VfiModel):
        return _rife_run_model(model, torch, device, t0, t1, w, h, timestep)
    import time

    import numpy as np

    if not (0.0 < timestep < 1.0):
        raise Fail("timestep", f"{model.name} needs a timestep strictly between 0 and 1")
    t = float(timestep)
    torch.cuda.synchronize()
    started = time.perf_counter()
    pw, ph = max(w, VFI_MIN_SIDE), max(h, VFI_MIN_SIDE)
    if (pw, ph) != (w, h):  # replicate-pad bottom/right up to the minimum, crop the result back to the request
        import torch.nn.functional as F

        t0 = F.pad(t0, [0, pw - w, 0, ph - h], mode="replicate")
        t1 = F.pad(t1, [0, pw - w, 0, ph - h], mode="replicate")
    with torch.inference_mode():
        out, detail = (_gimm_forward if model.name == "gimm" else _bim_forward)(model, torch, device, t0, t1, pw, ph, t)
        out = out[:, :, :h, :w]
        if (pw, ph) != (w, h):
            detail += f" padded_from={w}x{h}"
    torch.cuda.synchronize()
    free, total = torch.cuda.mem_get_info()
    note(f"{model.name} {w}x{h} t={t:g} {detail} {(time.perf_counter() - started) * 1000:.0f} ms "
         f"reserved_max={torch.cuda.max_memory_reserved() / 2**30:.2f} GiB free={free / 2**30:.2f}/{total / 2**30:.2f} GiB")
    return np.ascontiguousarray(out.detach().to("cpu", dtype=torch.float32).permute(0, 2, 3, 1)[0],
                                dtype=np.dtype("<f4"))


rw.load_runtime = load_runtime
rw.run_model = run_model

if __name__ == "__main__":
    try:
        code = rw.main()
    except BaseException:
        import traceback

        traceback.print_exc()
        code = 1
    rw.leave(code)
