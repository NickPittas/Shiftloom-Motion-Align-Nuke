#!/usr/bin/env python3
"""One-time, user-initiated staging of the pinned RIFE 4.26 runtime for Shiftloom (Frame Repair r3, T2).

Run only by the explicit plug-in setup command, never by inference. Network is used here only, and only for the
EXACT pinned artifacts:

* archive  hzwer/RIFE @ HF revision 01fdc7e97404120c243c3ea7b427046e5dc7643e,
           RIFEv4.26_0921.zip (22869906 bytes, SHA-256 pinned below). From the archive ONLY
           RIFE_HDv3.py, IFNet_HDv3.py and flownet.pkl are unpacked (allowlisted by exact member
           name; ``__MACOSX``, ``.DS_Store`` and ``__pycache__``/``*.pyc`` are never used).
* code     model/warplayer.py and model/loss.py from hzwer/Practical-RIFE at the immutable commit
           bbfd2ea90910789a860ea3e2b32a240cd577b75e (MIT). The wrapper RIFE_HDv3.py imports
           ``train_log.IFNet_HDv3`` (the archive's IFNet_HDv3.py), ``model.warplayer`` and
           ``model.loss``, so the staged layout is:

               <root>/source/RIFE_HDv3.py
               <root>/source/train_log/IFNet_HDv3.py
               <root>/source/model/warplayer.py
               <root>/source/model/loss.py
               <root>/source/weights/flownet.pkl

* python   tools/rife-runtime-lock.txt (exact versions, installed with --no-deps; torch stays at
           2.11.0+cu128, the version tools/corridorkey-runtime-lock.txt already proves).

Layout written atomically (staged next to the target, renamed on success):

    <root>/venv/             project-owned virtual environment (nothing else is touched)
    <root>/source/           the five files above
    <root>/runtime-lock.txt  exact ``pip freeze`` of the venv
    <root>/manifest.json     archive revision, digests, code commit, source tree digest, attribution

Attribution: RIFE / Practical-RIFE is (c) hzwer, MIT License
(https://github.com/hzwer/Practical-RIFE). The model archive is distributed through the maintainer's
hzwer/RIFE Hugging Face repository with the maintainer's content statement linking the MIT-licensed
Practical-RIFE repository; model/warplayer.py and model/loss.py come from that MIT repository at the
pinned commit.

Progress is one JSON object per line on stdout: {"stage", "message", "fraction", "done", "total"}.
``total`` is the fixed six-stage work plan (archive, code, venv, packages, verify, lock) and
``done`` counts completed stages: the current stage's index when it starts (archive 0, code 1,
…, lock 5) and 6 once ``stage`` is ``done``. Repeated events inside a stage (per-file download
progress, unpack messages) never change ``done``; an ``error`` keeps the best completed count and
is never success.
"""
import hashlib
import json
import os
import shutil
import ssl
import subprocess
import sys
import tempfile
import urllib.request
import zipfile

HF = "https://huggingface.co"
HF_REV = "01fdc7e97404120c243c3ea7b427046e5dc7643e"
ZIP_URL = f"{HF}/hzwer/RIFE/resolve/{HF_REV}/RIFEv4.26_0921.zip"
ZIP_BYTES = 22869906
ZIP_SHA = "1fa9b9cda3d9b8c3e301359e2595960902f97bf926c08598b0e9957a3f3f760e"
PR_COMMIT = "bbfd2ea90910789a860ea3e2b32a240cd577b75e"
RAW = f"https://raw.githubusercontent.com/hzwer/Practical-RIFE/{PR_COMMIT}"
FLOWNET_BYTES = 24636301
FLOWNET_SHA = "45c7f74156704769dc9f85cfcaf8552e1e926f9399dcfa3a553dee88fac6f53f"

# archive member -> path under source/. Exact allowlist; nothing else is unpacked, never a .pyc.
ZIP_MEMBERS = {
    "RIFEv4.26_0921/RIFE_HDv3.py": "RIFE_HDv3.py",
    "RIFEv4.26_0921/IFNet_HDv3.py": "train_log/IFNet_HDv3.py",
    "RIFEv4.26_0921/flownet.pkl": "weights/flownet.pkl",
}
# Pinned-by-commit files from the MIT repository (no separate digest is published; the immutable
# commit is the pin). Each is sanity-checked for the symbols the wrapper needs.
RAW_FILES = [
    ("model/warplayer.py", "def warp(", "source/model/warplayer.py"),
    ("model/loss.py", "class EPE", "source/model/loss.py"),
]

ATTRIBUTION = (
    "RIFE / Practical-RIFE by hzwer, MIT License (https://github.com/hzwer/Practical-RIFE). "
    f"Model archive RIFEv4.26_0921.zip from the hzwer/RIFE Hugging Face repository @ {HF_REV}, "
    "published by the maintainer with a content statement linking the MIT-licensed Practical-RIFE "
    f"repository. model/warplayer.py and model/loss.py from hzwer/Practical-RIFE @ {PR_COMMIT} (MIT)."
)

HERE = os.path.dirname(os.path.realpath(__file__))
LOCK = os.path.join(HERE, "rife-runtime-lock.txt")
INDEX = "https://download.pytorch.org/whl/cu128"


def _tls():
    # The app's private interpreter ships no CA store; pip carries a certificate bundle of its own.
    try:
        from pip._vendor import certifi
        return ssl.create_default_context(cafile=certifi.where())
    except Exception:
        return ssl.create_default_context()


def venv_python(venv):
    return os.path.join(venv, "Scripts", "python.exe") if os.name == "nt" else os.path.join(venv, "bin", "python")


STAGES = ("archive", "code", "venv", "packages", "verify", "lock")
_DONE = 0  # stages completed so far; events inside a stage never change it


def say(stage, message, fraction=None):
    """Emit one progress line. ``done`` is the count of completed work stages (start-of-next
    convention: archive starts 0, code 1, ... lock 5, successful done 6); repeated events within a
    stage keep it unchanged, and ``error`` retains the best completed count, never success."""
    global _DONE
    if stage == "done":
        done = len(STAGES)
    elif stage in STAGES:
        _DONE = max(_DONE, STAGES.index(stage))
        done = _DONE
    else:
        done = _DONE
    print(json.dumps({"stage": stage, "message": message, "fraction": fraction,
                      "done": done, "total": len(STAGES)}), flush=True)


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def tree_sha256(root):
    h = hashlib.sha256()
    for base, dirs, files in os.walk(root):
        dirs[:] = sorted(d for d in dirs if d != "__pycache__")
        for name in sorted(files):
            if name.endswith(".pyc"):
                continue
            p = os.path.join(base, name)
            if os.path.islink(p):
                raise SystemExit("symbolic link in staged source")
            h.update(os.path.relpath(p, root).replace(os.sep, "/").encode() + b"\0" + sha256_file(p).encode() + b"\n")
    return h.hexdigest()


def download(url, dest, stage, expect_sha=None, expect_bytes=None):
    say(stage, f"Downloading {os.path.basename(dest)}", 0.0)
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    req = urllib.request.Request(url, headers={"User-Agent": "shiftloom-setup"})
    h = hashlib.sha256()
    done = 0
    with urllib.request.urlopen(req, timeout=60, context=_tls()) as r, open(dest, "wb") as f:
        total = int(r.headers.get("Content-Length") or 0)
        last = 0.0
        while True:
            b = r.read(1 << 20)
            if not b:
                break
            f.write(b)
            h.update(b)
            done += len(b)
            if total and done / total - last >= 0.01:
                last = done / total
                say(stage, f"Downloading {os.path.basename(dest)}", last)
    if expect_bytes is not None and done != expect_bytes:
        raise SystemExit(f"{os.path.basename(dest)}: {done} bytes, expected {expect_bytes}")
    if expect_sha is not None and h.hexdigest() != expect_sha:
        raise SystemExit(f"{os.path.basename(dest)}: SHA-256 {h.hexdigest()} is not the pinned {expect_sha}")


def extract_zip(archive, src):
    """Unpack only the allowlisted members; regular files only, exact names, no traversal, never a .pyc."""
    os.makedirs(src, exist_ok=True)
    with zipfile.ZipFile(archive) as z:
        names = z.namelist()
        for member in names:
            target = ZIP_MEMBERS.get(member)
            if target is None:
                continue  # __MACOSX/, .DS_Store, __pycache__/, *.pyc and anything else are never used
            info = z.getinfo(member)
            mode = (info.external_attr >> 16) & 0o170000
            if member.endswith("/") or info.is_dir() or mode == 0o120000:
                raise SystemExit(f"refusing archive member {member}")
            out = os.path.join(src, target)
            os.makedirs(os.path.dirname(out), exist_ok=True)
            with z.open(member) as s, open(out, "wb") as f:
                shutil.copyfileobj(s, f)
        missing = [t for t in ZIP_MEMBERS.values() if not os.path.isfile(os.path.join(src, t))]
        if missing:
            raise SystemExit(f"the archive holds none of: {', '.join(missing)}")
        say("code", f"Unpacked {len(ZIP_MEMBERS)} allowlisted archive members ({len(names)} seen, rest skipped)")


def check_raw(marker_path, marker):
    with open(marker_path, "rb") as f:
        head = f.read(65536)
    if marker.encode() not in head:
        raise SystemExit(f"{marker_path} does not contain {marker!r}; the pinned commit content changed")


_CHILD = None


def _stop_child(*_):
    """Cancel (SIGTERM / CTRL_BREAK): stop the running pip/venv child and wait for it, then exit."""
    child = _CHILD
    if child is not None and child.poll() is None:
        child.terminate()
        try:
            child.wait(timeout=10)
        except Exception:
            child.kill()
            child.wait()
    os._exit(1)


def run(cmd, stage, env=None):
    global _CHILD
    say(stage, " ".join(os.path.basename(c) for c in cmd[:4]))
    _CHILD = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, env=env)
    try:
        out, _ = _CHILD.communicate()
    finally:
        rc = _CHILD.returncode
        _CHILD = None
    if rc != 0:
        raise SystemExit(f"{stage} failed: {out[-1500:]}")
    return out


def main():
    root = os.path.abspath(sys.argv[1])
    if os.path.exists(root):
        raise SystemExit(f"{root} already exists; refusing to overwrite a runtime")
    os.makedirs(os.path.dirname(root), exist_ok=True)
    stage = tempfile.mkdtemp(prefix=".rife-staging-", dir=os.path.dirname(root))
    try:
        src = os.path.join(stage, "source")
        dl = os.path.join(stage, "download")
        download(ZIP_URL, os.path.join(dl, "RIFEv4.26_0921.zip"), "archive", ZIP_SHA, ZIP_BYTES)
        say("code", "Extracting the pinned archive members")
        extract_zip(os.path.join(dl, "RIFEv4.26_0921.zip"), src)
        for rel, marker, target in RAW_FILES:
            download(f"{RAW}/{rel}", os.path.join(stage, target), "code")
            check_raw(os.path.join(stage, target), marker)
        shutil.rmtree(dl)
        flownet = os.path.join(src, "weights", "flownet.pkl")
        if os.path.getsize(flownet) != FLOWNET_BYTES:
            raise SystemExit(f"flownet.pkl: {os.path.getsize(flownet)} bytes, expected {FLOWNET_BYTES}")
        if sha256_file(flownet) != FLOWNET_SHA:
            raise SystemExit(f"flownet.pkl: SHA-256 is not the pinned {FLOWNET_SHA}")

        venv = os.path.join(stage, "venv")
        # Private plug-in environment using the setup interpreter.
        env = dict(os.environ, PYTHONNOUSERSITE="1", PIP_DISABLE_PIP_VERSION_CHECK="1", PIP_REQUIRE_VIRTUALENV="1", PYTHONDONTWRITEBYTECODE="1")
        env.pop("PYTHONPATH", None)
        run([sys.executable, "-I", "-m", "venv", venv], "venv", env)
        py = venv_python(venv)
        # Platform markers in the lock choose the Linux-only CUDA packages or the Windows-only colorama.
        run([py, "-I", "-m", "pip", "install", "--no-deps", "--extra-index-url", INDEX, "-r", LOCK], "packages", env)
        say("verify", "Checking imports")
        run([py, "-I", "-c", "import sys; sys.path.insert(0, sys.argv[1]); import torch, torchvision, numpy; import RIFE_HDv3", src], "verify", env)
        lock = run([py, "-I", "-m", "pip", "freeze"], "lock", env)
        with open(os.path.join(stage, "runtime-lock.txt"), "w") as f:
            f.write(lock)
        for base, dirs, _ in os.walk(src):
            for d in list(dirs):
                if d == "__pycache__":
                    shutil.rmtree(os.path.join(base, d))
                    dirs.remove(d)
        manifest = {
            "schema": "shiftloom-rife-runtime-1",
            "hf_revision": HF_REV,
            "archive": {"url": ZIP_URL, "bytes": ZIP_BYTES, "sha256": ZIP_SHA},
            "practical_rife_commit": PR_COMMIT,
            "raw_files": {rel: f"{RAW}/{rel}" for rel, _, _ in RAW_FILES},
            "flownet": {"bytes": FLOWNET_BYTES, "sha256": FLOWNET_SHA},
            "source_tree_sha256": tree_sha256(src),
            "runtime_lock_sha256": sha256_file(os.path.join(stage, "runtime-lock.txt")),
            "attribution": ATTRIBUTION,
            "notes": "The archive wrapper RIFE_HDv3.py reports self.version = 4.25 although the archive is RIFE 4.26 (0921); the pinned digests are authoritative.",
        }
        with open(os.path.join(stage, "manifest.json"), "w") as f:
            json.dump(manifest, f, indent=1, sort_keys=True)
        os.chmod(flownet, 0o444)
        os.rename(stage, root)
    except BaseException:
        shutil.rmtree(stage, ignore_errors=True)
        raise
    say("done", "RIFE 4.26 is set up", 1.0)


if __name__ == "__main__":
    import signal
    signal.signal(signal.SIGTERM, _stop_child)
    if hasattr(signal, "SIGBREAK"):
        signal.signal(signal.SIGBREAK, _stop_child)
    try:
        main()
    except SystemExit as e:
        if e.code not in (0, None):
            say("error", str(e.code))
            sys.exit(1)