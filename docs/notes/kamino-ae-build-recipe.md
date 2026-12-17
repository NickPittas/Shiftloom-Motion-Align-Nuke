# Kamino-3 AE build recipe (offline, existing toolchains only)

Research deliverable, 2026-12-16. Read-only discovery; nothing on Kamino-3 was configured, built, installed or deleted. Access verified: `ssh -o BatchMode=yes nick@kamino-3` works with existing keys (default ssh resolution of `kamino-3`; no explicit ~/.ssh/config Host entry needed). Every command below runs fully offline — no downloads, installs, admin rights, and no changes to existing Kamino-3 folders except the new build/source folder it creates.

## Recovered values (evidence: file + line)

Source of evidence: most recent successful AE build cache
`C:\Users\Nick\Projects\Shiftloom\build\ae-dock-2ccd02e3\cep-1797373197789\out\CMakeCache.txt`
(last write 12/16/2026 00:20:21; newest of 20 CMakeCache.txt files found in AE-named build folders under `C:\Users\Nick\Projects\Shiftloom\build\`).

| Value | Cache line | Content |
| --- | --- | --- |
| Generator | `CMAKE_GENERATOR:INTERNAL` | `Visual Studio 17 2022` |
| Platform | `CMAKE_GENERATOR_PLATFORM:INTERNAL` | `x64` |
| Generator instance | `CMAKE_GENERATOR_INSTANCE:INTERNAL` | `C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools` |
| CMake | `CMAKE_COMMAND:INTERNAL` | `C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe` |
| Cargo home | `SHIFTLOOM_CARGO_HOME:PATH` | `C:/Users/Nick/.cargo` |
| Engines dir | `SHIFTLOOM_ENGINES_DIR:PATH` | `C:/Users/Nick/Projects/Shiftloom/build/host-plugins-94c2acd/engine-07bb2692` |
| AE SDK | `SHIFTLOOM_AE_SDK_DIR:UNINITIALIZED` | `C:/Users/Nick/Projects/Shiftloom/build/ae-sdk-t21/sdk-27.0.0-win/AfterEffectsSDK` |
| AE headers/tools/util | `SHIFTLOOM_AE_HEADERS_DIR` / `SHIFTLOOM_AE_PIPLTOOL` / `SHIFTLOOM_AE_UTIL_DIR` | same SDK tree (`Examples/Headers`, `Examples/Resources/PiPLtool.exe`, `Examples/Util`) |
| OpenCV | `OpenCV_DIR:UNINITIALIZED`, `OpenCV_STATIC:BOOL` | `C:/Users/Nick/Projects/Shiftloom/build/opencv-4.12.0-install-windows/x64/vc17/staticlib`, `ON` (4.12.0, components core imgproc video) |
| Target enables | `SHIFTLOOM_BUILD_AE_FRAME_REPAIR:BOOL=ON`, `SHIFTLOOM_BUILD_AE_MOTION_ALIGN2:BOOL=ON` | the two AE targets |
| Extra enables | `SHIFTLOOM_BUILD_FR_CORE=ON`, `SHIFTLOOM_BUILD_STORE=ON`, `SHIFTLOOM_BUILD_ENGINE_PERF=ON` | as in prior cache |
| Off switches | `SHIFTLOOM_BUILD_AE=OFF`, `SHIFTLOOM_MA_BUILD_CLI=OFF`, `SHIFTLOOM_MA_BUILD_NUKE=OFF` | keep set, matches prior cache |
| Build config | (no CMAKE_BUILD_TYPE in cache; VS multi-config) | build with `--config Release` |

UNKNOWN (not guessed): whether a build type beyond `--config Release` is expected (VS generator has no single CMAKE_BUILD_TYPE); exact RIFE-specific cache variables — none RIFE-named appear in the recovered cache beyond `SHIFTLOOM_BUILD_ENGINE_PERF`; the RIFE qualification target `shiftloom_rife_qualify` is required by the reviewed build line (build/council-nuke/shot28-analysis-modes-r4-T24-env.md:12) but its configure variables come from the distribution's own CMake, not this cache.

## Existence checks (done, evidence = command output 2026-12-16)

- `SHIFTLOOM_CARGO_HOME` `C:\Users\Nick\.cargo` EXISTS with populated offline cache: `bin`, `git`, `registry`, `.crates.toml`, and `registry\{cache,index,src}\index.crates.io-1949cf8c6b5b557f` present. This is the variable whose emptiness (`$ENV{CARGO_HOME}` unset) caused the failed configure in `motion28-base-6722092a-20261216T145815Z-bfb1db25/logs/configure.log` (`cmake/SharedEngines.cmake:8`). Fix = pass `-DSHIFTLOOM_CARGO_HOME=C:/Users/Nick/.cargo` explicitly (prior successful cache proves this value works).
- `SHIFTLOOM_ENGINES_DIR` `...\host-plugins-94c2acd\engine-07bb2692` EXISTS (`src`, `Cargo.toml`, `Cargo.lock`).
- AE SDK path EXISTS (`True`). OpenCV staticlib path EXISTS (`True`).

## Transfer (offline, tar over ssh as previously used)

From the local distribution checkout `/home/npittas/.t3/projects/shiftloom` (HEAD `2be46bf66e9e6ebbecf83be286b92ded2aebe581` at research time):

```bash
git -C /home/npittas/.t3/projects/shiftloom archive HEAD \
  -o build/ma-github-distribution-9b8b944d/shiftloom-src.tar
ssh nick@kamino-3 "powershell -NoProfile -Command \"New-Item -ItemType Directory -Force 'C:\Users\Nick\Projects\Shiftloom\build\ma-ae-src-<commit>' | Out-Null\""
cat build/ma-github-distribution-9b8b944d/shiftloom-src.tar | \
  ssh nick@kamino-3 "powershell -NoProfile -Command \"\$d='C:\Users\Nick\Projects\Shiftloom\build\ma-ae-src-<commit>'; tar -xf - -C \$d\""
```

(Extract lands directly under the build folder root as `ma-ae-src-<commit>\src\...` per the prior pattern; adjust `<commit>` to the actual short hash. Verify afterwards: `Get-FileHash` of the archive on both sides.)

## Configure (PowerShell, offline)

```powershell
$S = 'C:\Users\Nick\Projects\Shiftloom\build\ma-ae-src-<commit>'
$B = "$S\out"
$C = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
& $C -S $S -B $B -G "Visual Studio 17 2022" -A x64 `
  "-DSHIFTLOOM_AE_SDK_DIR=C:/Users/Nick/Projects/Shiftloom/build/ae-sdk-t21/sdk-27.0.0-win/AfterEffectsSDK" `
  "-DSHIFTLOOM_CARGO_HOME=C:/Users/Nick/.cargo" `
  "-DSHIFTLOOM_ENGINES_DIR=C:/Users/Nick/Projects/Shiftloom/build/host-plugins-94c2acd/engine-07bb2692" `
  "-DOpenCV_DIR=C:/Users/Nick/Projects/Shiftloom/build/opencv-4.12.0-install-windows/x64/vc17/staticlib" `
  -DOpenCV_STATIC=ON `
  -DSHIFTLOOM_BUILD_AE=OFF -DSHIFTLOOM_MA_BUILD_CLI=OFF -DSHIFTLOOM_MA_BUILD_NUKE=OFF `
  -DSHIFTLOOM_BUILD_FR_CORE=ON -DSHIFTLOOM_BUILD_STORE=ON -DSHIFTLOOM_BUILD_ENGINE_PERF=ON `
  -DSHIFTLOOM_BUILD_AE_FRAME_REPAIR=ON -DSHIFTLOOM_BUILD_AE_MOTION_ALIGN2=ON
```

Pass gate: configure completes; log no longer shows `SharedEngines.cmake:8` error. OpenCV/SDK lines above are defaults from the recovered cache; if CMake's own search finds them (as the failed run already found AfterEffectsSDK, OpenCV 4.12.0 vc17 staticlib and the engines dir), the explicit `-D` forms are belt-and-braces and harmless.

## Build

```powershell
& $C --build $B --config Release --target ShiftloomFrameRepairAE ShiftloomMotionAlign2AE shiftloom_rife_qualify --parallel 2
```

(`--parallel 2` matches prior Kamino-3 usage recorded in build/council-nuke/32539c9/status.md:7. The three-target line is build/council-nuke/shot28-analysis-modes-r4-T24-env.md:12.)

## Disqualifier compliance

No network download or install, no admin rights (all paths under `C:\Users\Nick\...` and the installed VS BuildTools), uses only existing toolchains (VS 2022 BuildTools + its bundled CMake, `.cargo` registry cache, staged AE SDK 27, OpenCV 4.12.0 static install, engine-07bb2692) already present on Kamino-3. The only filesystem change is the new source+build folder it creates.

## Correction (2026-12-16, T18a run on d34285fd)
`shiftloom_rife_qualify` does not exist at this commit. Build only: `--target ShiftloomFrameRepairAE ShiftloomMotionAlign2AE`. Configure exit 0; both .aex built (MotionAlign2AE SHA-256 D82632DB…5249).
