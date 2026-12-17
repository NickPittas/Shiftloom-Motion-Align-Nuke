#!/usr/bin/env bash
# Build the private OpenCV 4.12.0 (core, imgproc, video; shared, $ORIGIN runpath) for the Nuke plug-in
# and install it into third_party/opencv-4.12.0-linux.  Policy: cmake/OpenCV-4.12.0-linux.cmake.
#
# Source archive is NOT stored in git (95.25 MB, over our 95 MB limit); it is downloaded once and
# verified against the pinned SHA-256 (GitHub tag archive of opencv/opencv 4.12.0).
# Build tree and source cache live OUTSIDE the repo: ${SHIFTLOOM_MA_CACHE:-~/.cache/shiftloom-ma-build}.
#
# Usage: scripts/build-opencv-linux.sh            (CXX / CC env override the compilers; JOBS overrides -j)
set -euo pipefail

OPENCV_VERSION=4.12.0
OPENCV_URL="https://github.com/opencv/opencv/archive/refs/tags/${OPENCV_VERSION}.tar.gz"
OPENCV_SHA256=44c106d5bb47efec04e531fd93008b3fcd1d27138985c5baf4eafac0e1ec9e9d

repo=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
cache=${SHIFTLOOM_MA_CACHE:-$HOME/.cache/shiftloom-ma-build}
jobs=${JOBS:-$(nproc)}
prefix="$repo/third_party/opencv-4.12.0-linux"
archive="$cache/src/opencv-${OPENCV_VERSION}.tar.gz"
srcdir="$cache/src/opencv-${OPENCV_VERSION}"
builddir="$cache/opencv-4.12.0-linux-build"

for tool in cmake make tar curl sha256sum "${CXX:-c++}" "${CC:-cc}"; do
  command -v "$tool" >/dev/null || { echo "missing tool: $tool" >&2; exit 1; }
done
if pgrep -x -a 'cmake|make|ninja|cc1plus|cargo|rustc' >/dev/null; then
  echo "another build is running; not starting." >&2; pgrep -x -a 'cmake|make|ninja|cc1plus|cargo|rustc' >&2; exit 1
fi

mkdir -p "$cache/src"
if [ ! -f "$archive" ]; then
  curl -fL --retry 3 -o "$archive.part" "$OPENCV_URL"
  mv "$archive.part" "$archive"
fi
echo "$OPENCV_SHA256  $archive" | sha256sum -c -

if [ ! -d "$srcdir" ]; then
  tmp=$(mktemp -d "$cache/src/extract.XXXXXX")
  tar -xzf "$archive" -C "$tmp"
  mv "$tmp/opencv-${OPENCV_VERSION}" "$srcdir"
  rmdir "$tmp"
fi

rm -rf "$builddir" "$prefix"
cmake -S "$srcdir" -B "$builddir" -G "Unix Makefiles" \
  -C "$repo/cmake/OpenCV-4.12.0-linux.cmake" \
  -DCMAKE_INSTALL_PREFIX="$prefix" \
  ${CXX:+-DCMAKE_CXX_COMPILER="$CXX"} ${CC:+-DCMAKE_C_COMPILER="$CC"}
cmake --build "$builddir" --parallel "$jobs"
cmake --install "$builddir"
rm -rf "$prefix/share/opencv4"   # face-detection cascades: unused, not stored in git
echo "OpenCV ${OPENCV_VERSION} installed to $prefix"
find "$prefix" -name 'cmake' -path '*lib*' -prune -print
