"""Explicit, offline-at-render-time plug-in provisioning. Never imported by a host."""
import argparse
from contextlib import ExitStack
import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tempfile
import urllib.request

WINDOWS_TOOLS = Path(__file__).parent
MODEL_URL = "https://storage.googleapis.com/mediapipe-models/face_landmarker/face_landmarker/float16/1/face_landmarker.task"
MODEL_SHA = "64184e229b263107bc2b804c6625db1341ff2bb731874b0bcc2fe6544e0bc9ff"
MODEL_BYTES = 3758596
POSE_URL = ("https://huggingface.co/litert-community/MediaPipe-PoseLandmarker-Full/resolve/"
            "e356612f3ba14ec42a14f14d0d7d0a14d450de59/pose_landmarker_full.task")
POSE_SHA = "4eaa5eb7a98365221087693fcc286334cf0858e2eb6e15b506aa4a7ecdcec4ad"
POSE_BYTES = 9398198
POSE_NAME = "pose_landmarker_full.task"
POSE_DIR = "models/motion-align-pose/e356612"
POSE_NOT_OWNED = "Pose model path is not owned by setup."
POSE_ATTEMPTS = 3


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
    if os.name == "nt":
        windows_face(root)
        return

    tools = Path(__file__).resolve().parent
    runtime = root / "python/motion-align-face/1.4.0"
    model = root / "models/motion-align-face/float16-1/face_landmarker.task"
    lock = tools / "motion-align-face-lock.txt"
    lock_sha = hashlib.sha256(lock.read_bytes()).hexdigest()
    if pose_runtime_verified(runtime, model, lock_sha):
        pose_linux(root, runtime, tools)
        print(f"Face runtime already verified at {runtime}")
        return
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
        python = venv / "bin/python"
        subprocess.run([sys.executable, "-I", "-m", "venv", venv], check=True)
        pip = [python, "-I", "-m", "pip", "--isolated"]
        subprocess.run([*pip, "install", "--disable-pip-version-check", "--no-cache-dir",
                        "--only-binary=:all:", "--require-hashes", "-r", lock], check=True)
        subprocess.run([*pip, "check"], check=True)
        # EOF requests normal shutdown after MediaPipe opens the actual model.
        subprocess.run([python, "-I", "-B", "-u", tools / "motion_align_face.py", "--model", model],
                       stdin=subprocess.DEVNULL, check=True)
        if hashlib.sha256(lock.read_bytes()).hexdigest() != lock_sha:
            raise SystemExit("Face dependency lock changed during setup")
        receipt = dict(python="3.12.9", platform="linux-x86_64",
                       protocol=1, model_sha256=MODEL_SHA, lock_sha256=lock_sha)
        (stage / "ready.json").write_text(json.dumps(receipt), encoding="utf-8")
        stage.rename(runtime)
    print(f"Face runtime installed at {runtime}")
    pose_linux(root, runtime, tools)


def pose_model_valid(model):
    with model.open("rb") as stream:
        data = stream.read(POSE_BYTES + 1)
    return len(data) == POSE_BYTES and hashlib.sha256(data).hexdigest() == POSE_SHA


def pose_receipt_matches(saved, platform_name, lock_sha):
    """The Face receipt exactly as setup writes it; nothing is ever added to it for the pose model."""
    expected = dict(python="3.12.9", platform=platform_name, protocol=1,
                    model_sha256=MODEL_SHA, lock_sha256=lock_sha)
    return len(saved) <= 4096 and json.loads(saved) == expected


def pose_runtime_verified(runtime, model, lock_sha):
    """True only when an existing Face runtime is fully verified (receipt, interpreter and platform,
    protocol, lock hash, Face model); then setup runs the pose step alone."""
    try:
        receipt = runtime / "ready.json"
        python = runtime / "venv/bin/python"
        if runtime.is_symlink() or not runtime.is_dir() or receipt.is_symlink() or not receipt.is_file():
            return False
        if not python.is_file() or not os.access(python, os.X_OK):
            return False
        if not pose_receipt_matches(receipt.read_bytes()[:4097], "linux-x86_64", lock_sha):
            return False
        if model.is_symlink() or not model.is_file():
            return False
        with model.open("rb") as stream:
            data = stream.read(MODEL_BYTES + 1)
        return len(data) == MODEL_BYTES and hashlib.sha256(data).hexdigest() == MODEL_SHA
    except (OSError, ValueError):
        return False


def pose_owned_linux(root):
    """The owned pose directory and model path; a symlink or a path outside the directory is refused."""
    owned = root / POSE_DIR
    model = owned / POSE_NAME
    for part in (root / "models/motion-align-pose", owned, model):
        if part.is_symlink():
            raise SystemExit(POSE_NOT_OWNED)
    if (owned.exists() and not owned.is_dir()) or (model.exists() and not model.is_file()) \
            or model.parent.resolve() != root.resolve() / POSE_DIR:
        raise SystemExit(POSE_NOT_OWNED)
    return owned, model


def pose_invalid_name(model, number):
    return model.with_name(model.name + ".invalid" + (f".{number}" if number else ""))


def pose_quarantine_linux(model):
    """Rename an invalid owned file to the first free .invalid[.N] (N <= 9); never replaces a file."""
    for number in range(10):
        target = pose_invalid_name(model, number)
        if target.exists() or target.is_symlink():
            continue
        try:
            os.link(model, target)
        except FileExistsError:
            continue
        os.unlink(model)
        return
    raise SystemExit(f"Pose model is invalid and every {model.name}.invalid name is taken; remove one.")


def pose_download():
    """The verified model bytes, retried on a verification mismatch; the destination is not involved."""
    for _ in range(POSE_ATTEMPTS):
        with urllib.request.urlopen(POSE_URL, timeout=15) as response:
            data = response.read(POSE_BYTES + 1)
        if len(data) == POSE_BYTES and hashlib.sha256(data).hexdigest() == POSE_SHA:
            return data
    raise SystemExit("Pose model download failed verification")


def pose_linux(root, runtime, tools):
    owned, model = pose_owned_linux(root)
    owned.mkdir(parents=True, exist_ok=True)
    owned, model = pose_owned_linux(root)
    if model.exists():
        if not pose_model_valid(model):
            pose_quarantine_linux(model)
    if not model.exists():
        data = pose_download()
        with tempfile.TemporaryDirectory(dir=owned) as tmp:
            item = Path(tmp) / POSE_NAME
            item.write_bytes(data)
            try:
                os.link(item, model)  # never replaces a file that appeared meanwhile
            except FileExistsError:
                pass
    owned, model = pose_owned_linux(root)
    if not model.is_file() or not pose_model_valid(model):
        raise SystemExit(f"Pose model failed verification at {model}")
    # EOF requests normal shutdown after MediaPipe opens the actual model.
    subprocess.run([runtime / "venv/bin/python", "-I", "-B", "-u", tools / "motion_align_pose.py",
                    "--model", model], stdin=subprocess.DEVNULL, check=True)
    print(f"Pose model ready at {model}")


def windows_face_user():
    import ctypes as c
    from ctypes import wintypes as w

    kernel = c.WinDLL("kernel32", use_last_error=True)
    security = c.WinDLL("advapi32", use_last_error=True)
    pointer = c.POINTER

    class TokenUser(c.Structure):
        _fields_ = [("sid", w.LPVOID), ("attributes", w.DWORD)]

    def bind(library, name, result, *args):
        function = getattr(library, name)
        function.restype = result
        function.argtypes = args
        return function

    current_process = bind(kernel, "GetCurrentProcess", w.HANDLE)
    current_pid = bind(kernel, "GetCurrentProcessId", w.DWORD)
    process_session = bind(kernel, "ProcessIdToSessionId", w.BOOL, w.DWORD, pointer(w.DWORD))
    close = bind(kernel, "CloseHandle", w.BOOL, w.HANDLE)
    local_free = bind(kernel, "LocalFree", w.HLOCAL, w.HLOCAL)
    open_token = bind(security, "OpenProcessToken", w.BOOL, w.HANDLE, w.DWORD, pointer(w.HANDLE))
    token_info = bind(security, "GetTokenInformation", w.BOOL, w.HANDLE, c.c_int, w.LPVOID,
                      w.DWORD, pointer(w.DWORD))
    valid_sid = bind(security, "IsValidSid", w.BOOL, w.LPVOID)
    sid_string = bind(security, "ConvertSidToStringSidW", w.BOOL, w.LPVOID, pointer(w.LPWSTR))
    known_sid = bind(security, "IsWellKnownSid", w.BOOL, w.LPVOID, c.c_int)
    create_sid = bind(security, "CreateWellKnownSid", w.BOOL, c.c_int, w.LPVOID, w.LPVOID,
                      pointer(w.DWORD))
    duplicate = bind(security, "DuplicateToken", w.BOOL, w.HANDLE, c.c_int, pointer(w.HANDLE))
    membership = bind(security, "CheckTokenMembership", w.BOOL, w.HANDLE, w.LPVOID, pointer(w.BOOL))

    def require(result, api):
        if not result:
            error = c.get_last_error()
            raise RuntimeError(f"{api} failed: {c.WinError(error)}")

    def token_dword(token, information_class, name):
        value = w.DWORD()
        size = w.DWORD()
        require(token_info(token, information_class, c.byref(value), c.sizeof(value), c.byref(size)),
                f"GetTokenInformation({name})")
        if size.value != c.sizeof(value):
            raise RuntimeError(f"GetTokenInformation({name}) returned an unexpected size {size.value}")
        return value.value

    token = w.HANDLE()
    impersonation = w.HANDLE()
    sid_text = w.LPWSTR()
    try:
        require(open_token(current_process(), 0x0008 | 0x0002, c.byref(token)), "OpenProcessToken")
        size = w.DWORD()
        result = token_info(token, 1, None, 0, c.byref(size))  # TokenUser
        error = c.get_last_error()
        if result or error != 122 or size.value < c.sizeof(TokenUser):
            raise RuntimeError(f"GetTokenInformation(TokenUser) size probe returned {result}, "
                               f"{size.value} bytes and Win32 error {error}")
        user = c.create_string_buffer(size.value)
        require(token_info(token, 1, user, c.sizeof(user), c.byref(size)),
                "GetTokenInformation(TokenUser)")
        sid = TokenUser.from_buffer(user).sid
        if not sid or not valid_sid(sid):
            raise RuntimeError("GetTokenInformation(TokenUser) returned an invalid SID")
        require(sid_string(sid, c.byref(sid_text)), "ConvertSidToStringSidW")
        identity = sid_text.value
        # LocalSystem, LocalService and NetworkService.
        if any(known_sid(sid, kind) for kind in (22, 23, 24)):
            raise RuntimeError(f"SID {identity} is a Windows service account")
        if token_dword(token, 20, "TokenElevation") != 0:
            raise RuntimeError(f"SID {identity} is running with an elevated process token")
        session = token_dword(token, 12, "TokenSessionId")
        actual_session = w.DWORD()
        require(process_session(current_pid(), c.byref(actual_session)), "ProcessIdToSessionId")
        if session == 0 or session != actual_session.value:
            raise RuntimeError(f"SID {identity} requires a matching nonzero session. The token session "
                               f"is {session} and the process session is {actual_session.value}")
        interactive = c.create_string_buffer(68)  # SECURITY_MAX_SID_SIZE
        size = w.DWORD(c.sizeof(interactive))
        require(create_sid(11, None, interactive, c.byref(size)), "CreateWellKnownSid(WinInteractiveSid)")
        require(duplicate(token, 1, c.byref(impersonation)), "DuplicateToken(SecurityIdentification)")
        enabled = w.BOOL()
        require(membership(impersonation, interactive, c.byref(enabled)), "CheckTokenMembership")
        if not enabled.value:
            raise RuntimeError(f"SID {identity} lacks enabled Interactive membership")
        return identity
    except RuntimeError as error:
        raise SystemExit(
            f"Face setup refused: {error}. Run setup directly from the intended After Effects "
            "user's unelevated interactive Windows session with the private 64-bit CPython interpreter."
        ) from error
    finally:
        if sid_text:
            local_free(c.cast(sid_text, w.HLOCAL))
        if impersonation:
            close(impersonation)
        if token:
            close(token)


class WindowsFaceFiles:
    def __init__(self):
        import ctypes as c
        from ctypes import wintypes as w

        class FileInformation(c.Structure):
            _fields_ = [("attributes", w.DWORD), ("created", w.FILETIME),
                        ("accessed", w.FILETIME), ("written", w.FILETIME),
                        ("volume_serial", w.DWORD), ("size_high", w.DWORD),
                        ("size_low", w.DWORD), ("links", w.DWORD),
                        ("index_high", w.DWORD), ("index_low", w.DWORD)]

        kernel = c.WinDLL("kernel32", use_last_error=True)
        self.open_file = kernel.CreateFileW
        self.open_file.argtypes = (w.LPCWSTR, w.DWORD, w.DWORD, w.LPVOID, w.DWORD, w.DWORD, w.HANDLE)
        self.open_file.restype = w.HANDLE
        self.get_information = kernel.GetFileInformationByHandle
        self.get_information.argtypes = (w.HANDLE, c.POINTER(FileInformation))
        self.get_information.restype = w.BOOL
        self.close_handle = kernel.CloseHandle
        self.close_handle.argtypes = (w.HANDLE,)
        self.close_handle.restype = w.BOOL
        self.invalid_handle = w.HANDLE(-1).value
        self.information_type = FileInformation
        self.ctypes = c
        self.child_unsettled = False

    def metadata(self, path):
        c = self.ctypes
        read_attributes = 0x0080
        share_read_write_delete = 0x0007
        open_existing = 3
        # FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS
        open_leaf = 0x00200000 | 0x02000000
        handle = self.open_file(str(path), read_attributes, share_read_write_delete, None,
                                open_existing, open_leaf, None)
        if handle == self.invalid_handle:
            error = c.get_last_error()
            if error == 2:  # ERROR_FILE_NOT_FOUND
                return None
            raise OSError(f"CreateFileW({path}): {c.WinError(error)}")
        try:
            info = self.information_type()
            if not self.get_information(handle, c.byref(info)):
                error = c.get_last_error()
                raise OSError(f"GetFileInformationByHandle({path}): {c.WinError(error)}")
            return info
        finally:
            self.close_handle(handle)

    def check(self, path, *, directory, missing=False, create=False):
        drive = path.drive
        if drive.startswith("\\\\?\\"):
            drive = drive[4:]
            if drive[:4].upper() == "UNC\\":
                drive = "\\\\" + drive[4:]
            elif len(drive) != 2 or drive[1] != ":":
                raise ValueError(f"Unsupported Windows drive or share for Face setup: {path}")
        if (not path.is_absolute() or drive.startswith("\\\\.\\")
                or any(Path(part).is_reserved() or part.endswith((" ", "."))
                       or any(character in '<>:"|?*' for character in part) for part in path.parts[1:])):
            raise ValueError(f"Face setup requires an unambiguous absolute Windows path: {path}")
        current = Path(path.anchor)
        for index, part in enumerate(path.parts):
            if index:
                current /= part
            is_directory = index < len(path.parts) - 1 or directory
            info = self.metadata(current)
            if info is None and create and index:
                try:
                    current.mkdir()
                except FileExistsError:
                    pass
                info = self.metadata(current)
            if info is None:
                if missing and index:
                    return None
                raise FileNotFoundError(f"Required Face path is missing (Win32 error 2): {current}")
            if info.attributes & 0x400:  # FILE_ATTRIBUTE_REPARSE_POINT
                raise ValueError(f"Face setup refuses a Windows reparse point: {current}")
            if info.attributes & 0x40 or bool(info.attributes & 0x10) != is_directory:
                raise ValueError(f"Unexpected Face path type (expected "
                                 f"{'directory' if is_directory else 'file'}): {current}")
        return info

    @staticmethod
    def identity(info):
        return (info.volume_serial, info.index_high, info.index_low,
                info.created.dwHighDateTime, info.created.dwLowDateTime)

    def own(self, cleanup, path, *, directory):
        try:
            info = self.check(path, directory=directory)
            if not (info.index_high or info.index_low):
                raise OSError("the filesystem did not return a file ID")
        except Exception as error:
            raise RuntimeError(f"Leaving temporary Face path {path}; ownership could not be verified: "
                               f"{error}") from error
        identity = self.identity(info)
        cleanup.callback(self.remove_owned, path, identity, directory=directory)
        return identity

    def remove_owned(self, path, identity, *, directory):
        if self.child_unsettled:
            print(f"Leaving temporary Face path {path}; a setup child may still be running.", file=sys.stderr)
            return
        try:
            info = self.check(path, directory=directory, missing=True)
            if info is None:
                return
            if self.identity(info) != identity:
                raise OSError("its identity changed")
            if directory:
                shutil.rmtree(path)
            else:
                path.unlink()
        except Exception as error:
            print(f"Leaving temporary Face path {path}: {error}", file=sys.stderr)

    def temporary_directory(self, cleanup, parent):
        self.check(parent, directory=True)
        path = Path(tempfile.mkdtemp(prefix=".face-", dir=parent))
        self.own(cleanup, path, directory=True)
        return path

    def rename(self, source, destination, *, directory, identity):
        info = self.check(source, directory=directory)
        if self.identity(info) != identity:
            raise OSError(f"Face publication source changed: {source}")
        self.check(destination, directory=directory, missing=True)
        try:
            os.rename(source, destination)
        except OSError as error:
            if isinstance(error, FileExistsError) or getattr(error, "winerror", None) in (80, 183):
                raise FileExistsError(f"Face publication collision: {source} -> {destination}: {error}") from error
            raise OSError(f"Could not publish Face path {source} -> {destination}: {error}") from error


def windows_face_model(files, model):
    files.check(model, directory=False)
    with model.open("rb") as stream:
        data = stream.read(MODEL_BYTES + 1)
    if len(data) != MODEL_BYTES or hashlib.sha256(data).hexdigest() != MODEL_SHA:
        raise ValueError(f"Face model failed verification at {model}")


def windows_face_child(files, command, *, stdin=None):
    # An interrupted or failed child can leave descendants (such as ensurepip) running.
    files.child_unsettled = True
    process = None
    try:
        process = subprocess.Popen(command, stdin=stdin)
        status = process.wait()
    except BaseException:
        if process is not None:
            try:
                if process.poll() is None:
                    process.terminate()
                process.wait()
            except BaseException as error:
                print(f"Could not settle Face setup child {process.pid}: {error}", file=sys.stderr)
        raise
    if status:
        raise subprocess.CalledProcessError(status, command)
    files.child_unsettled = False


def windows_pose_valid(files, model):
    files.check(model, directory=False)
    with model.open("rb") as stream:
        data = stream.read(POSE_BYTES + 1)
    return len(data) == POSE_BYTES and hashlib.sha256(data).hexdigest() == POSE_SHA


def windows_pose_runtime_verified(files, runtime, model, lock_sha):
    """Windows twin of pose_runtime_verified: receipt, interpreter and platform, protocol, lock hash and
    Face model must all verify, else the existing Face guards apply unchanged."""
    try:
        receipt = runtime / "ready.json"
        files.check(runtime, directory=True)
        files.check(runtime / "venv/Scripts/python.exe", directory=False)
        files.check(receipt, directory=False)
        with receipt.open("rb") as stream:
            saved = stream.read(4097)
        if not pose_receipt_matches(saved, "windows-x86_64", lock_sha):
            return False
        windows_face_model(files, model)
        return True
    except (OSError, ValueError):
        return False


def windows_pose(files, root, runtime, worker):
    owned = root / POSE_DIR
    model = owned / POSE_NAME
    try:
        files.check(owned, directory=True, create=True)
        present = files.check(model, directory=False, missing=True) is not None
    except ValueError as error:
        raise SystemExit(POSE_NOT_OWNED) from error
    if present and not windows_pose_valid(files, model):
        for number in range(10):
            target = pose_invalid_name(model, number)
            if files.check(target, directory=False, missing=True) is not None:
                continue
            identity = files.identity(files.check(model, directory=False))
            try:
                files.rename(model, target, directory=False, identity=identity)
            except FileExistsError:
                continue
            break
        else:
            raise SystemExit(f"Pose model is invalid and every {model.name}.invalid name is taken; remove one.")
        present = False
    if not present and files.check(model, directory=False, missing=True) is None:
        data = pose_download()
        with ExitStack() as model_cleanup:
            item = files.temporary_directory(model_cleanup, owned) / model.name
            files.check(item, directory=False, missing=True)
            with item.open("xb") as stream:
                stream.write(data)
            item_identity = files.identity(files.check(item, directory=False))
            try:
                files.rename(item, model, directory=False, identity=item_identity)
            except FileExistsError:
                # The next check reads and validates the winner; it is never replaced.
                pass
    if not windows_pose_valid(files, model):
        raise ValueError(f"Pose model failed verification at {model}")
    python = runtime / "venv/Scripts/python.exe"
    files.check(python, directory=False)
    files.check(worker, directory=False)
    windows_face_child(files, [python, "-I", "-B", "-u", worker, "--model", model], stdin=subprocess.DEVNULL)
    print(f"Pose model ready at {model}")


def windows_face(root):
    files = WindowsFaceFiles()
    runtime = root / "python/motion-align-face/1.4.0"
    model = root / "models/motion-align-face/float16-1/face_landmarker.task"
    lock = WINDOWS_TOOLS / "motion-align-face-lock.txt"
    worker = WINDOWS_TOOLS / "motion_align_face.py"
    interpreter = Path(sys.executable)
    receipt = runtime / "ready.json"
    runtime_move_started = False
    runtime_moved = False

    pose_worker = WINDOWS_TOOLS / "motion_align_pose.py"

    try:
        if files.check(lock, directory=False, missing=True) is not None:
            reuse_sha = hashlib.sha256(lock.read_bytes()).hexdigest()
            if windows_pose_runtime_verified(files, runtime, model, reuse_sha):
                windows_pose(files, root, runtime, pose_worker)
                print(f"Face runtime already verified at {runtime}")
                return
        if files.check(runtime, directory=True, missing=True) is not None:
            raise FileExistsError(f"Refusing to overwrite Face runtime at {runtime}")
        files.check(interpreter, directory=False)
        files.check(worker, directory=False)
        files.check(lock, directory=False)
        lock_sha = hashlib.sha256(lock.read_bytes()).hexdigest()

        if files.check(model, directory=False, missing=True) is None:
            files.check(model.parent, directory=True, create=True)
            with urllib.request.urlopen(MODEL_URL, timeout=15) as response:
                data = response.read(MODEL_BYTES + 1)
            if len(data) != MODEL_BYTES or hashlib.sha256(data).hexdigest() != MODEL_SHA:
                raise ValueError("Face model download failed verification")
            with ExitStack() as model_cleanup:
                item = files.temporary_directory(model_cleanup, model.parent) / model.name
                files.check(item, directory=False, missing=True)
                with item.open("xb") as stream:
                    stream.write(data)
                item_identity = files.identity(files.check(item, directory=False))
                try:
                    files.rename(item, model, directory=False, identity=item_identity)
                except FileExistsError:
                    # The next check reads and validates the winner under the setup token.
                    pass
        windows_face_model(files, model)

        files.check(runtime.parent, directory=True, create=True)
        with ExitStack() as stage_cleanup:
            stage = files.temporary_directory(stage_cleanup, runtime.parent) / "face"
            files.check(stage, directory=True, missing=True)
            venv = stage / "venv"
            python = venv / "Scripts/python.exe"
            files.check(venv, directory=True, missing=True)
            files.check(interpreter, directory=False)
            windows_face_child(files, [interpreter, "-I", "-m", "venv", venv])
            files.check(python, directory=False)
            files.check(lock, directory=False)
            pip = [python, "-I", "-m", "pip", "--isolated"]
            windows_face_child(files, [*pip, "install", "--disable-pip-version-check", "--no-cache-dir",
                                       "--only-binary=:all:", "--require-hashes", "-r", lock])
            stage_identity = files.identity(files.check(stage, directory=True))
            if files.check(stage / receipt.name, directory=False, missing=True) is not None:
                raise ValueError(f"Unexpected readiness receipt in private Face stage {stage}")

            runtime_move_started = True
            try:
                files.rename(stage, runtime, directory=True, identity=stage_identity)
            except FileExistsError:
                runtime_move_started = False
                raise
            runtime_moved = True

            python = runtime / "venv/Scripts/python.exe"
            files.check(python, directory=False)
            windows_face_child(files, [python, "-I", "-m", "pip", "--isolated", "check"])
            files.check(python, directory=False)
            files.check(worker, directory=False)
            files.check(model, directory=False)
            windows_face_child(files, [python, "-I", "-B", "-u", worker, "--model", model],
                               stdin=subprocess.DEVNULL)

            files.check(lock, directory=False)
            if hashlib.sha256(lock.read_bytes()).hexdigest() != lock_sha:
                raise ValueError("Face dependency lock changed during setup")
            windows_face_model(files, model)
            if files.identity(files.check(runtime, directory=True)) != stage_identity:
                raise OSError(f"Final Face runtime identity changed: {runtime}")

            expected = dict(python="3.12.9", platform="windows-x86_64", protocol=1,
                            model_sha256=MODEL_SHA, lock_sha256=lock_sha)
            payload = json.dumps(expected).encode("utf-8")
            with ExitStack() as receipt_cleanup:
                descriptor, name = tempfile.mkstemp(prefix=".ready-", suffix=".tmp", dir=runtime)
                candidate = Path(name)
                try:
                    candidate_identity = files.own(receipt_cleanup, candidate, directory=False)
                    with os.fdopen(descriptor, "wb", closefd=False) as stream:
                        stream.write(payload)
                        stream.flush()
                finally:
                    os.close(descriptor)
                if files.identity(files.check(candidate, directory=False)) != candidate_identity:
                    raise OSError(f"Temporary Face receipt identity changed: {candidate}")
                with candidate.open("rb") as stream:
                    saved = stream.read(len(payload) + 1)
                if json.loads(saved) != expected or saved != payload:
                    raise ValueError(f"Temporary Face receipt failed verification: {candidate}")
                try:
                    files.rename(candidate, receipt, directory=False, identity=candidate_identity)
                except FileExistsError:
                    raise
                except BaseException:
                    receipt_cleanup.pop_all()
                    print(f"Face receipt publication could not be confirmed at {receipt}. "
                          f"Leaving {candidate} in place if present.", file=sys.stderr)
                    raise
                receipt_cleanup.pop_all()
                # The receipt rename commits publication. Later errors never undo it.
                runtime_moved = False
                runtime_move_started = False
    except BaseException:
        if runtime_moved:
            print(f"Face setup did not confirm readiness at {receipt}. "
                  f"Leaving this invocation's runtime at {runtime}.", file=sys.stderr)
        elif runtime_move_started:
            print(f"Face runtime publication could not be confirmed at {runtime}. "
                  "Leaving that path in place if present.", file=sys.stderr)
        raise
    print(f"Face runtime installed at {runtime}")
    windows_pose(files, root, runtime, pose_worker)


def main():
    parser = argparse.ArgumentParser(description="Install a private plug-in runtime without the Shiftloom editor.")
    parser.add_argument("component", choices=("face", "rife", "vfi"))
    options = parser.parse_args()
    if (sys.platform not in ("linux", "win32") or platform.machine().lower() not in ("amd64", "x86_64")
            or sys.maxsize <= 2**32 or platform.python_implementation() != "CPython"
            or platform.python_version() != "3.12.9"):
        raise SystemExit("Use 64-bit CPython 3.12.9 on Windows or Linux x86-64")
    if options.component == "face" and os.name == "nt":
        sid = windows_face_user()
    root = runtime_root()
    if options.component == "face":
        if os.name == "nt":
            print(f"Setting up Face as Windows SID {sid} in {root}", flush=True)
            try:
                face(root)
            except (OSError, ValueError, RuntimeError, subprocess.CalledProcessError) as error:
                raise SystemExit(f"Face setup failed: {error}") from error
        else:
            face(root)
    elif options.component == "vfi":
        tools = Path(__file__).resolve().parent
        subprocess.run([sys.executable, "-I", tools / "vfi_setup.py", root / "python/vfi"], check=True)
        print(f"GIMM-VFI and BiM-VFI runtime staged at {root / 'python/vfi'}. Inference still requires qualified backend profiles in {root / 'rife-profiles'}.")
    else:
        tools = Path(__file__).resolve().parent
        subprocess.run([sys.executable, "-I", tools / "rife_setup.py", root / "python/rife"], check=True)
        print(f"RIFE runtime staged. Inference still requires a qualified backend profile in {root / 'rife-profiles'}.")


if __name__ == "__main__":
    main()
