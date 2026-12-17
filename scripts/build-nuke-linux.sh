#!/usr/bin/env bash
# Build the Shiftloom Motion Align / Frame Repair Nuke 17.1 plug-in on Linux.
# Inputs: Nuke 17.1 install (NDK headers + libDDImage), third_party/opencv-4.12.0-linux (see
# scripts/build-opencv-linux.sh), third_party/shiftloom-engines + third_party/cargo-home (vendored Rust crates).
# Build tree is OUTSIDE the repo: ${SHIFTLOOM_MA_CACHE:-~/.cache/shiftloom-ma-build}/nuke.  Does NOT install anywhere.
#
# Usage: scripts/build-nuke-linux.sh [NUKE_ROOT]     (default /opt/Nuke17.1v1; env NUKE_ROOT, CXX, CC, JOBS also work)
set -euo pipefail

repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
nuke=${1:-${NUKE_ROOT:-/opt/Nuke17.1v1}}
cache=${SHIFTLOOM_MA_CACHE:-$HOME/.cache/shiftloom-ma-build}
builddir="$cache/nuke"
jobs=${JOBS:-$(nproc)}
opencv_dir="$repo/third_party/opencv-4.12.0-linux/lib/cmake/opencv4"

[ -d "$nuke/cmake" ] || { echo "Nuke install not found: $nuke (expected $nuke/cmake)" >&2; exit 1; }
[ -f "$opencv_dir/OpenCVConfig.cmake" ] || { echo "OpenCV missing: run scripts/build-opencv-linux.sh first" >&2; exit 1; }
for tool in cmake make cargo "${CXX:-c++}" "${CC:-cc}"; do
  command -v "$tool" >/dev/null || { echo "missing tool: $tool" >&2; exit 1; }
done
if pgrep -x -a 'cmake|make|ninja|cc1plus|cargo|rustc' >/dev/null; then
  echo "another build is running; not starting." >&2; pgrep -x -a 'cmake|make|ninja|cc1plus|cargo|rustc' >&2; exit 1
fi

mkdir -p "$cache"
cmake -S "$repo" -B "$builddir" -G "Unix Makefiles" \
  -DCMAKE_BUILD_TYPE=Release \
  -DSHIFTLOOM_MA_BUILD_NUKE=ON -DNuke_DIR="$nuke/cmake" \
  -DSHIFTLOOM_BUILD_FR_CORE=ON -DSHIFTLOOM_BUILD_STORE=ON -DSHIFTLOOM_BUILD_ENGINE_PERF=ON \
  -DSHIFTLOOM_MA_BUILD_CLI=OFF -DSHIFTLOOM_BUILD_AE=OFF \
  -DSHIFTLOOM_BUILD_AE_FRAME_REPAIR=OFF -DSHIFTLOOM_BUILD_AE_MOTION_ALIGN2=OFF \
  -DOpenCV_DIR="$opencv_dir" \
  ${CXX:+-DCMAKE_CXX_COMPILER="$CXX"} ${CC:+-DCMAKE_C_COMPILER="$CC"}
cmake --build "$builddir" --target ShiftloomMotionAlignNuke17_1 --parallel "$jobs"

echo "Built plug-in files:"
find "$builddir" -maxdepth 2 \( -name 'ShiftloomMotionAlign*.so' -o -name 'libopencv_*.so.412' -o -name menu.py \) -printf '%p\n' | sort
