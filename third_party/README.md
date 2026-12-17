# third_party

Everything the Motion Align / Frame Repair plug-ins need to build, other than the host SDKs that are installed
on the machine (Nuke 17.1, After Effects, Visual Studio 2022 Build Tools, Rust, CMake, a C++ compiler).
Nothing here is a build tree; no build output may be committed.

| Folder | What | Used by | README |
| --- | --- | --- | --- |
| `opencv-4.12.0-linux/` | OpenCV 4.12.0 install (core, imgproc, video; shared, `$ORIGIN` runpath) | Nuke plug-in, Linux | [README](opencv-4.12.0-linux/README.md) |
| `opencv-4.12.0-windows/` | OpenCV 4.12.0 install (same modules; static, `/MD`, vc17) | AE plug-ins, Windows | [README](opencv-4.12.0-windows/README.md) |
| `ae-sdk/` | After Effects SDK 27 (headers, Util, PiPLtool, resources) | AE plug-ins | [README](ae-sdk/README.md) |
| `shiftloom-engines/` | Rust engine crate (align / repair) | `cmake/SharedEngines.cmake` | [README](shiftloom-engines/README.md) |
| `cargo-vendor/`, `cargo-home/` | All Rust crates (crates.io + two git deps), vendored, plus the offline Cargo config | Rust bridge (Linux + Windows) | [README](cargo-vendor/README.md) |

The top-level `CMakeLists.txt` defaults `OpenCV_DIR`, `SHIFTLOOM_AE_SDK_DIR`, `SHIFTLOOM_ENGINES_DIR` and
`SHIFTLOOM_CARGO_HOME` to these folders; every one stays overridable with `-D...`.
Build steps: [docs/BUILD.md](../docs/BUILD.md).
