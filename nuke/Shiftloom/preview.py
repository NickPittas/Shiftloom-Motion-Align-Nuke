"""Request one thumbnail from the OFX already loaded by this Linux Nuke process."""

import ctypes as C
import itertools
import os

from PySide6.QtGui import QImage

_serial = itertools.count(1)
_modules = {}


def module(kind):
    if kind not in _modules:
        name = "Shiftloom" + kind + ".ofx"
        suffix = f"/{name}.bundle/Contents/Linux-x86-64/{name}"
        with open(
            "/proc/self/maps", encoding="utf-8", errors="surrogateescape"
        ) as maps:
            paths = {
                line.split(None, 5)[5].rstrip("\n")
                for line in maps
                if line.endswith(suffix + "\n")
            }
        if len(paths) != 1:
            raise RuntimeError(f"Expected one loaded {name} bundle, found {len(paths)}")
        path = paths.pop()
        lib = C.CDLL(path, mode=os.RTLD_NOLOAD | os.RTLD_LOCAL)
        lib.ShiftloomPreviewBegin.argtypes = [C.c_uint64, C.c_int, C.c_int]
        lib.ShiftloomPreviewEnd.argtypes = [
            C.c_uint64,
            C.c_void_p,
            C.c_int,
            C.POINTER(C.c_int),
            C.POINTER(C.c_int),
            C.c_void_p,
            C.c_int,
        ]
        _modules[kind] = lib
    return _modules[kind]


def capture(node, kind, role, frame):
    lib = module(kind)
    token = next(_serial)
    pixels = C.create_string_buffer(800 * 450 * 3)
    error = C.create_string_buffer(512)
    w, h = C.c_int(), C.c_int()
    if not lib.ShiftloomPreviewBegin(token, role, frame):
        raise RuntimeError("A preview is already being evaluated")
    try:
        node["shiftloomPreview"].execute()
    finally:
        ok = lib.ShiftloomPreviewEnd(
            token, pixels, len(pixels), C.byref(w), C.byref(h), error, len(error)
        )
    if not ok:
        raise RuntimeError(
            error.value.decode(errors="replace") or "No preview returned"
        )
    return QImage(
        pixels.raw, w.value, h.value, w.value * 3, QImage.Format_RGB888
    ).copy()
