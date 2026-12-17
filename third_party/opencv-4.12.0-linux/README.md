# OpenCV 4.12.0 (Linux install tree)

- Version: 4.12.0 (modules: core, imgproc, video only)
- Origin: https://github.com/opencv/opencv/archive/refs/tags/4.12.0.tar.gz (tag `4.12.0`, commit `cbee6841638edb6fbc8110df7cd52bb8e3d66211`)
- Source archive SHA-256: `44c106d5bb47efec04e531fd93008b3fcd1d27138985c5baf4eafac0e1ec9e9d` (95,254,890 bytes; identical from the `/archive/4.12.0.tar.gz` URL form). Not stored in git (over the 95 MB file limit); the build script downloads it to `~/.cache/shiftloom-ma-build/src/` and verifies the hash.
- Build policy: `cmake/OpenCV-4.12.0-linux.cmake` (Release, SSE2 baseline, no dispatch, `-fno-fast-math -ffp-contract=off`, no IPP/OpenCL/TBB/OpenMP, shared libs, literal `$ORIGIN` runpath).
- Built 2026-12-17 on Dathomir with GCC 16.2.1, CMake 4.5.1 (32 s on 32 threads).

Rebuild (regenerates this folder exactly from source):

    scripts/build-opencv-linux.sh

which runs, with the build tree in `~/.cache/shiftloom-ma-build/opencv-4.12.0-linux-build`:

    cmake -S <opencv-4.12.0 source> -B <build> -G "Unix Makefiles" -C cmake/OpenCV-4.12.0-linux.cmake -DCMAKE_INSTALL_PREFIX=third_party/opencv-4.12.0-linux
    cmake --build <build> --parallel $(nproc)
    cmake --install <build>        # then share/opencv4 (Haar/LBP cascades) is removed: unused

CMake finds it at `lib/cmake/opencv4` (the default `OpenCV_DIR` on Linux).
