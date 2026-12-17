#!/usr/bin/env python3
"""Motion Align pose worker: inference-only MediaPipe Tasks Pose Landmarker (People analysis mode).

Protocol (R4 C6), stdout carries nothing else; the framing is the Face worker's:
  request  = big-endian u32 JSON header length (max 4 KiB), the header, then exactly `bytes` RGB8 bytes,
             top-down rows of the canvas picture
  reply    = big-endian u32 JSON length (max 64 KiB), the JSON object
The header is {"v":1,"seq":N,"stream":"target"|"source","frame":F,"w":W,"h":H,"bytes":3*W*H}.
The reply echoes v, seq, stream and frame plus either "poses" (0-8 entries of {"lm": 33 x
[x, y, visibility|null, presence|null]}, x and y normalised to the picture) or "error".
One request is in flight; closing stdin ends the session cleanly.

No media paths, model downloads, tracking logic, cost functions or graph evaluation happen here, and
nobody is identified: the landmarks are returned as measured. The delegate is CPU only and the model
asset path is the one the caller passed with --model (already provisioned and verified).
"""

import argparse
import json
import math
import struct
import sys

HEADER_LIMIT = 4 * 1024
REPLY_LIMIT = 64 * 1024
# Admission bound on one picture: the analysis record's canvas bound (width * height <= 2^28).
MAX_PIXELS = 1 << 28
MAX_POSES = 8
LANDMARKS = 33


def read_exact(stream, count):
    """Exactly `count` bytes, or None on a clean end of input."""
    buf = bytearray()
    while len(buf) < count:
        chunk = stream.read(count - len(buf))
        if not chunk:
            return None
        buf.extend(chunk)
    return bytes(buf)


def send(stdout, payload):
    body = json.dumps(payload, allow_nan=False, separators=(",", ":")).encode("utf-8")
    if len(body) > REPLY_LIMIT:
        raise RuntimeError("the reply is too large")
    stdout.write(struct.pack(">I", len(body)))
    stdout.write(body)
    stdout.flush()


def finite(value):
    return isinstance(value, (int, float)) and not isinstance(value, bool) and math.isfinite(value)


def unit_or_none(value, name):
    """A confidence the model may leave unset: None, or a finite number in [0, 1]."""
    if value is None:
        return None
    if not finite(value) or value < 0.0 or value > 1.0:
        raise ValueError(f"a landmark {name} is outside [0, 1]")
    return float(value)


def build_poses(result):
    """The validated pose list of one response, or a raised ValueError naming the mismatch."""
    poses_in = result.pose_landmarks or []
    if len(poses_in) > MAX_POSES:
        raise ValueError("more than eight poses were returned")
    poses = []
    for landmarks in poses_in:
        if len(landmarks) != LANDMARKS:
            raise ValueError("a pose does not have 33 landmarks")
        lm = []
        for point in landmarks:
            x, y = point.x, point.y
            if not (finite(x) and finite(y)):
                raise ValueError("a landmark is not finite")
            lm.append([float(x), float(y),
                       unit_or_none(getattr(point, "visibility", None), "visibility"),
                       unit_or_none(getattr(point, "presence", None), "presence")])
        poses.append({"lm": lm})
    return poses


def main():
    parser = argparse.ArgumentParser(description="Motion Align pose measurements")
    parser.add_argument("--model", required=True, help="the provisioned pose_landmarker_full.task bundle")
    args = parser.parse_args()

    try:
        import numpy as np
        import mediapipe as mp
    except Exception as error:  # a broken environment is an explicit failure, never a silent fallback
        print(f"the pose worker cannot import its dependencies: {error}", file=sys.stderr)
        return 1

    try:
        base = mp.tasks.BaseOptions(model_asset_path=args.model, delegate=mp.tasks.BaseOptions.Delegate.CPU)
        options = mp.tasks.vision.PoseLandmarkerOptions(
            base_options=base,
            running_mode=mp.tasks.vision.RunningMode.IMAGE,
            num_poses=MAX_POSES,
        )
        landmarker = mp.tasks.vision.PoseLandmarker.create_from_options(options)
    except Exception as error:
        print(f"the pose worker could not initialize: {error}", file=sys.stderr)
        return 1

    stdin = sys.stdin.buffer
    stdout = sys.stdout.buffer
    with landmarker:
        while True:
            head = read_exact(stdin, 4)
            if head is None:
                # The caller closed stdin: the session ends cleanly.
                break
            (size,) = struct.unpack(">I", head)
            if size == 0 or size > HEADER_LIMIT:
                print(f"the request header length {size} is out of bounds", file=sys.stderr)
                return 1
            header_bytes = read_exact(stdin, size)
            if header_bytes is None:
                break
            try:
                header = json.loads(header_bytes)
            except Exception:
                print("the request header is not JSON", file=sys.stderr)
                return 1
            if not isinstance(header, dict):
                print("the request header is not an object", file=sys.stderr)
                return 1
            version = header.get("v")
            seq = header.get("seq")
            stream = header.get("stream")
            frame = header.get("frame")
            width = header.get("w")
            height = header.get("h")
            declared = header.get("bytes")
            if version != 1 or not isinstance(seq, int) or isinstance(seq, bool) \
                    or stream not in ("target", "source") \
                    or not isinstance(frame, int) or isinstance(frame, bool) \
                    or not isinstance(width, int) or not isinstance(height, int) or width < 1 or height < 1 \
                    or not isinstance(declared, int) or declared != 3 * width * height \
                    or width * height > MAX_PIXELS:
                print("the request header is malformed", file=sys.stderr)
                return 1
            rgb = read_exact(stdin, declared)
            if rgb is None:
                break
            echo = {"v": 1, "seq": seq, "stream": stream, "frame": frame}
            try:
                data = np.frombuffer(rgb, dtype=np.uint8).reshape(height, width, 3)
                image = mp.Image(image_format=mp.ImageFormat.SRGB, data=np.ascontiguousarray(data))
                poses = build_poses(landmarker.detect(image))
            except Exception as error:
                # An explicit per-request failure; the caller ends the session on it.
                try:
                    send(stdout, {**echo, "error": str(error)})
                except Exception:
                    pass
                print(f"the pose measurement failed: {error}", file=sys.stderr)
                return 1
            send(stdout, {**echo, "poses": poses})
    return 0


if __name__ == "__main__":
    sys.exit(main())
