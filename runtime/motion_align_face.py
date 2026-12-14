#!/usr/bin/env python3
"""Motion Align face worker (plan 6.88 R1 · T8a): inference-only MediaPipe Tasks Face Landmarker.

Protocol (D4 contract, .local/evidence/motion-align-face-runtime.md), stdout carries nothing else:
  request  = big-endian u32 JSON header length (max 1 KiB), the header, then exactly `bytes` RGB bytes
  reply    = big-endian u32 JSON length (max 256 KiB), the JSON object
The header is {"v":1,"seq":N,"stream":"target"|"source","graph":G,"w":W,"h":H,"bytes":3*W*H}.
The reply echoes v, seq, stream and graph plus either "faces" (0-2 entries of {"xyz", "scores",
"matrix"}) or "error". One request is in flight; closing stdin ends the session cleanly.

No media paths, model downloads, tracking logic, cost functions, edits or graph evaluation happen here,
and no face is ever identified: the observations are returned as measured. The delegate is CPU only and
the model asset path is the one the caller passed with --model (already provisioned and verified).
"""

import argparse
import json
import math
import struct
import sys

HEADER_LIMIT = 1024
REPLY_LIMIT = 256 * 1024
# Admission bound on one picture: 16,777,216 pixels, the format ceiling the analysis path reserves for.
MAX_PIXELS = 16_777_216
LANDMARKS = 478
SCORES = 52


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


def build_faces(result, *, crop=None):
    """The validated face list of one response, or a raised ValueError naming the mismatch."""
    landmarks_list = result.face_landmarks or []
    blendshapes_list = result.face_blendshapes or []
    matrices_list = result.facial_transformation_matrixes or []
    count = len(landmarks_list)
    if count > 2:
        raise ValueError("more than two faces were returned")
    if len(blendshapes_list) != count or len(matrices_list) != count:
        raise ValueError("the face result lists do not match")
    faces = []
    for landmarks, blendshapes, matrix in zip(landmarks_list, blendshapes_list, matrices_list):
        if len(landmarks) != LANDMARKS:
            raise ValueError("a face does not have 478 landmarks")
        xyz = []
        for point in landmarks:
            x, y, z = point.x, point.y, point.z
            if not (finite(x) and finite(y) and finite(z)):
                raise ValueError("a landmark is not finite")
            if crop is not None:
                left, top, side, width, height = crop
                # The caller scales depth by the full image width, just like x.
                x = (x * side + left) / width
                y = (y * side + top) / height
                z = z * side / width
                if not (finite(x) and finite(y) and finite(z)):
                    raise ValueError("a remapped landmark is not finite")
            xyz.append([x, y, z])
        scores = {}
        for category in blendshapes:
            name = category.category_name
            if not isinstance(name, str) or not name or not finite(category.score):
                raise ValueError("a blendshape score is not finite")
            if name in scores:
                raise ValueError("a blendshape name is duplicated")
            scores[name] = category.score
        if len(scores) != SCORES:
            raise ValueError("a face does not have 52 distinct scores")
        # MediaPipe returns each matrix as a float32 ndarray: normalize it to nested Python floats
        # (row-major, never transposed) so the shape and finite checks below see Python values and the
        # reply is JSON-serializable. float() keeps NaN/Inf as NaN/Inf, so real nonfinite data is
        # still rejected, and an empty matrix still fails the 4x4 shape check.
        rows = [[float(value) for value in row] for row in matrix]
        if len(rows) != 4 or any(len(row) != 4 for row in rows):
            raise ValueError("the transformation matrix is not 4x4")
        if not all(finite(value) for row in rows for value in row):
            raise ValueError("the transformation matrix is not finite")
        faces.append({"xyz": xyz, "scores": scores, "matrix": rows})
    return faces


def main():
    parser = argparse.ArgumentParser(description="Motion Align face measurements")
    parser.add_argument("--model", required=True, help="the provisioned face_landmarker.task bundle")
    args = parser.parse_args()

    try:
        import numpy as np
        import mediapipe as mp
    except Exception as error:  # a broken environment is an explicit failure, never a silent fallback
        print(f"the face worker cannot import its dependencies: {error}", file=sys.stderr)
        return 1

    try:
        base = mp.tasks.BaseOptions(model_asset_path=args.model, delegate=mp.tasks.BaseOptions.Delegate.CPU)
        options = mp.tasks.vision.FaceLandmarkerOptions(
            base_options=base,
            running_mode=mp.tasks.vision.RunningMode.IMAGE,
            num_faces=2,
            min_face_detection_confidence=0.5,
            min_face_presence_confidence=0.5,
            min_tracking_confidence=0.5,
            output_face_blendshapes=True,
            output_facial_transformation_matrixes=True,
        )
        landmarker = mp.tasks.vision.FaceLandmarker.create_from_options(options)
    except Exception as error:
        print(f"the face worker could not initialize: {error}", file=sys.stderr)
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
            graph = header.get("graph")
            width = header.get("w")
            height = header.get("h")
            declared = header.get("bytes")
            if version != 1 or not isinstance(seq, int) or stream not in ("target", "source") \
                    or not isinstance(graph, int) \
                    or not isinstance(width, int) or not isinstance(height, int) or width < 1 or height < 1 \
                    or not isinstance(declared, int) or declared != 3 * width * height \
                    or width * height > MAX_PIXELS:
                print("the request header is malformed", file=sys.stderr)
                return 1
            rgb = read_exact(stdin, declared)
            if rgb is None:
                break
            echo = {"v": 1, "seq": seq, "stream": stream, "graph": graph}
            try:
                data = np.frombuffer(rgb, dtype=np.uint8).reshape(height, width, 3)
                image = mp.Image(image_format=mp.ImageFormat.SRGB, data=np.ascontiguousarray(data))
                result = landmarker.detect(image)
                faces = build_faces(result)
                if not faces and width != height:
                    side = min(width, height)
                    left = (width - side) // 2
                    top = (height - side) // 2
                    image = mp.Image(
                        image_format=mp.ImageFormat.SRGB,
                        data=np.ascontiguousarray(data[top:top + side, left:left + side]),
                    )
                    faces = build_faces(landmarker.detect(image), crop=(left, top, side, width, height))
            except Exception as error:
                # An explicit per-request failure; the caller ends the session on it.
                try:
                    send(stdout, {**echo, "error": str(error)})
                except Exception:
                    pass
                print(f"the face measurement failed: {error}", file=sys.stderr)
                return 1
            send(stdout, {**echo, "faces": faces})
    return 0


if __name__ == "__main__":
    sys.exit(main())