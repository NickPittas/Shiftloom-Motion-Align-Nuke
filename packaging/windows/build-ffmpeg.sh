#!/usr/bin/env bash
# Build the isolated Windows interpolation helper in an empty directory.
set -euo pipefail
archive=ffmpeg-8.0.1.tar.xz
curl --fail --location "https://ffmpeg.org/releases/$archive" -o "$archive"
echo "05ee0b03119b45c0bdb4df654b96802e909e0a752f72e4fe3794f487229e5a41  $archive" | sha256sum --check
tar -xf "$archive"
cd ffmpeg-8.0.1
./configure --target-os=mingw32 --arch=x86_64 --cross-prefix=x86_64-w64-mingw32- \
    --disable-autodetect --disable-everything --disable-network --disable-doc --disable-debug \
    --disable-ffplay --disable-ffprobe --enable-ffmpeg --enable-protocol=pipe --enable-demuxer=rawvideo \
    --enable-muxer=rawvideo,null --enable-decoder=rawvideo --enable-encoder=rawvideo \
    --enable-filter=minterpolate,format,scale --extra-ldflags=-static
make -j8 ffmpeg.exe
