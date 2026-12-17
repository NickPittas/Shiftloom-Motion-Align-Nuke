# OpenCV 4.12.0 (Windows x64 install tree, static)

- Version: 4.12.0 (modules: core, imgproc, video only), static libs, dynamic CRT (`/MD`), `/fp:strict`, SSE2 baseline, vc17.
- Origin: same source as the Linux tree: https://github.com/opencv/opencv/archive/refs/tags/4.12.0.tar.gz, SHA-256 `44c106d5bb47efec04e531fd93008b3fcd1d27138985c5baf4eafac0e1ec9e9d`.
- This folder is a copy of the install built on Kamino-3 (`D:\ShiftloomBuild\deps\opencv-install`, built 2026-12-16), taken 2026-12-17. The Haar/LBP cascade data (`etc/haarcascades`, `etc/lbpcascades`, unused) was left out.
- Static libs (SHA-256):
  - `opencv_core4120.lib` `9f7ecf39c959dcb5e172b06e5cd97f176317d1b30c25677683e4caf708e7f4db`
  - `opencv_imgproc4120.lib` `2d8353c1ec3e17188b4e64d30c6f6dcbf9d69a33ba5ab3356bea5470287ec63b`
  - `opencv_video4120.lib` `dc7454a6ac3ad1ceecdc44c095f15b99bcf58394cee52f42c1391c5ae3cb161b`
- CMake finds it at `x64/vc17/staticlib` (default `OpenCV_DIR` on Windows, with `OpenCV_STATIC=ON`).

Rebuild from source (policy file `cmake/OpenCV-4.12.0-windows.cmake`; PowerShell, Visual Studio 2022 Build Tools, source extracted to `$src`):

    cmake -S $src -B <build> -C cmake/OpenCV-4.12.0-windows.cmake -G "Visual Studio 17 2022" -A x64
    cmake --build <build> --config Release --parallel 2
    cmake --install <build> --config Release --prefix <repo>/third_party/opencv-4.12.0-windows
