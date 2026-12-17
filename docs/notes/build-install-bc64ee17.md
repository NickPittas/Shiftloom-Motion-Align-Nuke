# Build + install, commit bc64ee17 (Kamino-3)

## Paths
- AE SDK root: `D:\ShiftloomBuild\deps\ae-sdk-27\AfterEffectsSDK` (no nested zip)
- OpenCV 4.12.0 static install: `D:\ShiftloomBuild\deps\opencv-install` (OpenCV_DIR = `.../x64/vc17/staticlib`)
- Build dir: `D:\ShiftloomBuild\ma-ae-src-bc64ee17\out`; staging: `out\staging\AfterEffects\`
- Logs: `D:\ShiftloomBuild\cfg-bc64ee17.log`, `D:\ShiftloomBuild\build-bc64ee17.log`

## Commands and exit codes
1. Expand-Archive SDK zip -> ae-sdk-27: 0
2. Download opencv 4.12.0 zip (100 MB), expand: 0
3. cmake -S opencv -B opencv-build -C OpenCV-4.12.0-windows.cmake -G "Visual Studio 17 2022" -A x64: 0
4. cmake --build opencv-build --config Release --parallel 4: 0
5. cmake --install opencv-build --config Release --prefix opencv-install: 0
6. cmake configure Shiftloom (flags exactly as briefed; no cargo fetch needed): 0
7. cmake --build out --config Release --target ShiftloomFrameRepairAE ShiftloomMotionAlign2AE ShiftloomControls --parallel 2: 0
8. Copy 3 .aex to the Program Files Shiftloom folder (AfterFX.exe not running): OK

## Warnings
Whole build log has 4 warnings. None are in MotionAlign2AE.cpp, PanelHost.inl, Dispatch.cpp or Canvas.cpp:
- Rust: `shiftloom-engines` (lib) 1 warning, `inputs_target_shot` never used
- C4005 NOMINMAX macro redefinition: engine/Analysis.cpp(29), engine/Reconstruction.cpp(16)

## SHA-256 (built == installed, verified)
| File | SHA-256 |
|---|---|
| ShiftloomMotionAlign2AE.aex | BD5E21231E9FC4FCE8C9AB3394F6E7EAB09828635C93042DBB7D69C7A93D3121 |
| ShiftloomFrameRepairAE.aex | D36A846254D6A626BF599CABB06F00B5EDEBBD37105B159AECC732DD14263F1E |
| ShiftloomControls.aex | E1B70FC0AE35AA6C4B933E90C9CA3C0E886CE5EB7EDD32BE29368494687EF5CD |

Install dir: `C:\Program Files\Adobe\Adobe After Effects 2026\Support Files\Plug-ins\Shiftloom\`
ShiftloomRetimeAE.aex, rife_worker.py, runtime, tools, CEP panels, %LOCALAPPDATA%\ShiftloomPlugins and the backup were not touched.

## Cleanup
Deleted: `ma-ae-src-c2d9c369` (0.20 GB), `deps\src-bc64ee17.tar` (17.4 MB), `deps\engines.tar` (0.2 MB), OpenCV build dir, downloaded zip, extracted OpenCV source, OpenCV temp logs.
Kept: `out\` (0.18 GB, mostly cargo bridge cache; kept for incremental rebuild), ae-sdk-27, opencv-install, shiftloom-engines, r4-test.
Free space on D: 112.0 GB.
