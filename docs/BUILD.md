# Building from a fresh clone

Everything except the host applications and compilers is in the repo ([third_party/README.md](../third_party/README.md)):
OpenCV 4.12.0 (Linux + Windows), the After Effects SDK 27, the Rust engine crate and all Rust crates (vendored, offline).
Build trees always live **outside** the repo; no script installs into Nuke or After Effects except `install-ae.ps1`.

## Nuke 17.1 plug-in (Linux)

Needs: Nuke 17.1 at `/opt/Nuke17.1v1` (NDK headers + `libDDImage`), GCC/Clang, CMake >= 3.20, make, Rust (rustup, >= 1.95), curl.

    git clone https://github.com/NickPittas/Shiftloom-Motion-Align-Nuke.git && cd Shiftloom-Motion-Align-Nuke
    scripts/build-opencv-linux.sh     # one-time: downloads + verifies OpenCV 4.12.0 source, installs into third_party/opencv-4.12.0-linux
    scripts/build-nuke-linux.sh       # or: scripts/build-nuke-linux.sh /path/to/Nuke17.1vN

(`third_party/opencv-4.12.0-linux` is already committed, so the first script only needs re-running to rebuild OpenCV.
See [its README](../third_party/opencv-4.12.0-linux/README.md) for source URL and SHA-256.)

Output, in `~/.cache/shiftloom-ma-build/nuke/` (override with `SHIFTLOOM_MA_CACHE`): `ShiftloomMotionAlignNuke17_1.so`,
the symlinks `ShiftloomMotionAlign.so`, `ShiftloomFrameRepairNDK.so`, `ShiftloomRetime.so`, `libopencv_{core,imgproc,video}.so.412`,
`menu.py`, `tools/`, `shiftloom_native/`. The script prints them and installs nothing; copy that folder to a directory on `NUKE_PATH`
(see [INSTALL.md](INSTALL.md)).

Environment: `CXX` / `CC` choose the compilers, `JOBS` the parallelism. The scripts refuse to start if another cmake/make/cargo build is running.

Baseline on Dathomir, 2026-12-17 (GCC 16.2.1, CMake 4.5.1, cargo 1.100.1, 32 threads): OpenCV 32 s, Nuke plug-in 18 s, both passed.

## After Effects plug-ins (Windows)

Needs: Windows x64, Visual Studio 2022 Build Tools (C++ workload; its bundled CMake is used), Rust via rustup
(`x86_64-pc-windows-msvc`, >= 1.95, `%USERPROFILE%\.cargo\bin`), After Effects 2026 for installing. No network is needed.
Run in PowerShell from the clone:

    scripts\windows\preflight-ae.ps1                      # optional: free disk, running builds, AfterFX
    scripts\windows\configure-ae.ps1                      # Visual Studio 17 2022, x64; build dir %LOCALAPPDATA%\shiftloom-ma-build\ae-out
    scripts\windows\build-ae.ps1                          # Release: ShiftloomFrameRepairAE, ShiftloomMotionAlign2AE, ShiftloomControls
    scripts\windows\install-ae.ps1                        # close After Effects first; copies .aex + CEP bridge.jsx, checks hashes (needs admin for Program Files)

Output: `<BuildDir>\staging\AfterEffects\{ShiftloomMotionAlign2AE,ShiftloomFrameRepairAE,ShiftloomControls}.aex`; log `<BuildDir>\build.log`.
All scripts take `-BuildDir`; `configure-ae.ps1` also takes `-RepoPath`, `-OpenCVDir`, `-AeSdkDir`, `-EnginesDir`, `-CargoHome`
(defaults: the folders under `third_party/`); `install-ae.ps1` takes `-PluginDir`. The configure command it runs is equivalent to:

    cmake -S <repo> -B <build> -G "Visual Studio 17 2022" -A x64 -DOpenCV_DIR=<repo>/third_party/opencv-4.12.0-windows/x64/vc17/staticlib -DOpenCV_STATIC=ON
      -DSHIFTLOOM_AE_SDK_DIR=<repo>/third_party/ae-sdk/AfterEffectsSDK -DSHIFTLOOM_ENGINES_DIR=<repo>/third_party/shiftloom-engines
      -DSHIFTLOOM_CARGO_HOME=<repo>/third_party/cargo-home -DSHIFTLOOM_BUILD_AE=OFF -DSHIFTLOOM_MA_BUILD_CLI=OFF -DSHIFTLOOM_MA_BUILD_NUKE=OFF
      -DSHIFTLOOM_BUILD_FR_CORE=ON -DSHIFTLOOM_BUILD_STORE=ON -DSHIFTLOOM_BUILD_ENGINE_PERF=ON
      -DSHIFTLOOM_BUILD_AE_FRAME_REPAIR=ON -DSHIFTLOOM_BUILD_AE_MOTION_ALIGN2=ON

Status of the Windows scripts: derived from the scripts that produced the 2026-12-16/17 Kamino-3 build; parse-checked
(PowerShell parser, 0 errors) but not re-run from a fresh clone (policy: no Windows builds from this task). Background:
[notes/kamino-ae-build-recipe.md](notes/kamino-ae-build-recipe.md).

## Not in the repo (by design)

Nuke itself, After Effects, Visual Studio Build Tools, Rust/CMake/compilers, and the OpenCV source archive (95.25 MB; the script downloads it
and checks SHA-256 `44c106d5…e9d`).
