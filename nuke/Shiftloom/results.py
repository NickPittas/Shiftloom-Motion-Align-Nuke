"""Read-only view of the OFX store v1 index. No writes or payload decoding."""

import re
import struct
import uuid
from hashlib import sha256
from pathlib import Path


def groups(values):
    result = []
    for value in sorted(values):
        if result and result[-1][1] == value - 1:
            result[-1] = (result[-1][0], value)
        else:
            result.append((value, value))
    return result


def span(a, b):
    return str(a) if a == b else f"{a}-{b}"


def frames(text):
    # Same inclusive signed tokens as framerepair/Requests.cpp. Never silently
    # truncate a malformed or unreasonably large list during a panel edit.
    result = set()
    for part in text.replace(",", " ").split():
        m = re.fullmatch(r"(-?[0-9]+)(?:-(-?[0-9]+))?", part)
        if not m:
            raise ValueError(f"Invalid frame range {part}")
        lo, hi = int(m[1]), int(m[2] or m[1])
        if lo > hi or hi - lo + len(result) > 500000:
            raise ValueError(f"Check frame range {part}")
        result.update(range(lo, hi + 1))
    return result


def pairs(text):
    result = {}
    for line in text.splitlines():
        if line.strip():
            a, b = line.split(":")
            if int(a) in result and result[int(a)] != int(b):
                raise ValueError(f"Conflicting matches at {a}")
            result[int(a)] = int(b)
    return result


class Snapshot:
    def __init__(self, text, motion):
        self.rows, self.files, self.settings, self.matches = {}, {}, {}, {}
        self.path = None
        self.frames = set()
        self.hold = None
        if not text:
            return
        if not text.startswith("SLRS:"):
            raise ValueError("Unrecognised result")
        raw = bytes.fromhex(text[5:])
        if sha256(raw[:-32]).digest() != raw[-32:]:
            raise ValueError("Damaged result index")
        offset = 0

        def take(size):
            nonlocal offset
            offset += size
            if offset > len(raw) - 32:
                raise ValueError("Incomplete result index")
            return raw[offset - size : offset]

        def number(fmt="I"):
            return struct.unpack("<" + fmt, take(struct.calcsize("<" + fmt)))[0]

        def string():
            return take(number()).decode()

        if take(4) != b"SLRM" or number() != 1 or number("B") != (2 if motion else 1):
            raise ValueError("Unsupported result version or node type")
        uid, generation, root = string(), string(), Path(string())
        if not root.is_absolute() or any(
            str(uuid.UUID(v)) != v for v in (uid, generation)
        ):
            raise ValueError("Invalid result location")
        self.path = root / uid / generation
        take(32)
        self.settings = {string(): string() for _ in range(number())}
        take(16 * number())
        self.frames = frames(string())
        self.matches = {number("q"): number("q") for _ in range(number())}
        held, end = number("B"), number("q")
        self.hold = end if held else None
        take(1)
        inputs = []
        for _ in range(number()):
            inputs.append((number("B"), number("q")))
            string()
            take(32)
        for _ in range(number()):
            name, size = string(), number("Q")
            if not re.fullmatch(r"[a-zA-Z0-9_-][a-zA-Z0-9_.-]*", name):
                raise ValueError("Invalid payload")
            self.files[name] = size
            take(32)
        for _ in range(number()):
            frame = number("q")
            string()
            resolved = number("B") == 1
            keys = [inputs[number()] for _ in range(number())]
            donors = tuple(
                n for role, n in keys if role == 1 and (motion or n != frame)
            )
            count = number()
            take(count * 4)
            recipe = take(number())
            method = "Repaired" if resolved else "Unresolved"
            if motion:
                method = "RIFE" if count > 1 else "Saved"
                if len(recipe) in (5, 13) and recipe[0] == 1:
                    if count == 1:
                        method = ("Direct", "Single warp", "Double warp")[recipe[1]]
                    elif len(recipe) == 13:
                        method += (
                            f" · phase {struct.unpack_from('<d', recipe, 5)[0]:.4f}"
                        )
                    if recipe[2]:
                        method += " · Held"
                    if recipe[3]:
                        method += " · Uncertain"
            self.rows[frame] = (donors, method, resolved)
        if offset != len(raw) - 32:
            raise ValueError("Unexpected result data")
