"""Explicit, offline-at-render-time plug-in provisioning. Never imported by a host."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import subprocess
import sys
import tempfile
import urllib.request

TOOLS = Path(__file__).resolve().parent
MODEL_URL = "https://storage.googleapis.com/mediapipe-models/face_landmarker/face_landmarker/float16/1/face_landmarker.task"
MODEL_SHA = "64184e229b263107bc2b804c6625db1341ff2bb731874b0bcc2fe6544e0bc9ff"
MODEL_BYTES = 3758596


def runtime_root():
    override = os.getenv("SHIFTLOOM_PLUGIN_RUNTIME")
    if override:
        path = Path(override)
    elif os.name == "nt":
        path = Path(os.environ["LOCALAPPDATA"]) / "ShiftloomPlugins/runtime"
    else:
        data = os.getenv("XDG_DATA_HOME") or Path(os.environ["HOME"]) / ".local/share"
        path = Path(data) / "ShiftloomPlugins/runtime"
    if not path.is_absolute():
        raise SystemExit("The plug-in runtime directory must be absolute")
    return path


def face(root):
    runtime = root / "python/motion-align-face/1.4.0"
    model = root / "models/motion-align-face/float16-1/face_landmarker.task"
    lock = TOOLS / "motion-align-face-lock.txt"
    lock_sha = hashlib.sha256(lock.read_bytes()).hexdigest()
    if runtime.exists() or runtime.is_symlink():
        raise SystemExit(f"Refusing to overwrite {runtime}")
    if not model.exists():
        model.parent.mkdir(parents=True, exist_ok=True)
        with urllib.request.urlopen(MODEL_URL, timeout=15) as response:
            data = response.read(MODEL_BYTES + 1)
        if len(data) != MODEL_BYTES or hashlib.sha256(data).hexdigest() != MODEL_SHA:
            raise SystemExit("Face model download failed verification")
        with tempfile.TemporaryDirectory(dir=model.parent) as tmp:
            item = Path(tmp) / model.name
            item.write_bytes(data)
            os.link(item, model)
    if model.stat().st_size != MODEL_BYTES or hashlib.sha256(model.read_bytes()).hexdigest() != MODEL_SHA:
        raise SystemExit(f"Face model failed verification at {model}")
    runtime.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=runtime.parent) as tmp:
        stage = Path(tmp) / "face"
        venv = stage / "venv"
        python = venv / ("Scripts/python.exe" if os.name == "nt" else "bin/python")
        subprocess.run([sys.executable, "-I", "-m", "venv", venv], check=True)
        pip = [python, "-I", "-m", "pip", "--isolated"]
        subprocess.run([*pip, "install", "--disable-pip-version-check", "--no-cache-dir",
                        "--only-binary=:all:", "--require-hashes", "-r", lock], check=True)
        subprocess.run([*pip, "check"], check=True)
        # EOF requests normal shutdown after MediaPipe opens the actual model.
        subprocess.run([python, "-I", "-B", "-u", TOOLS / "motion_align_face.py", "--model", model],
                       stdin=subprocess.DEVNULL, check=True)
        if hashlib.sha256(lock.read_bytes()).hexdigest() != lock_sha:
            raise SystemExit("Face dependency lock changed during setup")
        receipt = dict(python="3.12.9", platform="windows-x86_64" if os.name == "nt" else "linux-x86_64",
                       protocol=1, model_sha256=MODEL_SHA, lock_sha256=lock_sha)
        (stage / "ready.json").write_text(json.dumps(receipt), encoding="utf-8")
        stage.rename(runtime)
    print(f"Face runtime installed at {runtime}")


def main():
    parser = argparse.ArgumentParser(description="Install a private plug-in runtime without the Shiftloom editor.")
    parser.add_argument("component", choices=("face", "rife"))
    options = parser.parse_args()
    if (sys.platform not in ("linux", "win32") or platform.machine().lower() not in ("amd64", "x86_64")
            or sys.maxsize <= 2**32 or platform.python_implementation() != "CPython"
            or platform.python_version() != "3.12.9"):
        raise SystemExit("Use 64-bit CPython 3.12.9 on Windows or Linux x86-64")
    root = runtime_root()
    if options.component == "face":
        face(root)
    else:
        subprocess.run([sys.executable, "-I", TOOLS / "rife_setup.py", root / "python/rife"], check=True)
        print(f"RIFE runtime staged. Inference still requires a qualified backend profile in {root / 'rife-profiles'}.")


if __name__ == "__main__":
    main()
