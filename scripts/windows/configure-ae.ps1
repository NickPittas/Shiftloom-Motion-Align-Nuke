<#
.SYNOPSIS
  Configure the After Effects plug-ins (Frame Repair, Motion Align 2, Controls) with Visual Studio 2022.
.DESCRIPTION
  Every dependency defaults to the copy committed under third_party/ (OpenCV 4.12.0 static, AE SDK 27,
  shiftloom-engines, vendored Cargo crates). The build directory lives OUTSIDE the repository.
  Requires: Visual Studio 2022 Build Tools (C++ + CMake), Rust (rustup, stable x86_64-pc-windows-msvc, >= 1.95).
  No network access is needed.
#>
param(
    [string]$RepoPath  = '',
    [string]$BuildDir  = '',
    [string]$OpenCVDir = '',     # default: <repo>\third_party\opencv-4.12.0-windows\x64\vc17\staticlib
    [string]$AeSdkDir  = '',     # default: <repo>\third_party\ae-sdk\AfterEffectsSDK
    [string]$EnginesDir = '',    # default: <repo>\third_party\shiftloom-engines
    [string]$CargoHome = ''      # default: <repo>\third_party\cargo-home
)
. "$PSScriptRoot\_common.ps1"
if (-not $RepoPath)  { $RepoPath = Get-ShiftloomRepo }
if (-not $BuildDir)  { $BuildDir = Get-ShiftloomDefaultBuildDir }
$tp = Join-Path $RepoPath 'third_party'
if (-not $OpenCVDir)  { $OpenCVDir  = Join-Path $tp 'opencv-4.12.0-windows\x64\vc17\staticlib' }
if (-not $AeSdkDir)   { $AeSdkDir   = Join-Path $tp 'ae-sdk\AfterEffectsSDK' }
if (-not $EnginesDir) { $EnginesDir = Join-Path $tp 'shiftloom-engines' }
if (-not $CargoHome)  { $CargoHome  = Join-Path $tp 'cargo-home' }
function Fwd($p) { $p -replace '\\', '/' }

if ((Resolve-Path $BuildDir -ErrorAction SilentlyContinue) -and ((Resolve-Path $BuildDir).Path.StartsWith($RepoPath, 'OrdinalIgnoreCase'))) {
    throw "BuildDir must be outside the repository: $BuildDir"
}
foreach ($p in $OpenCVDir, $AeSdkDir, $EnginesDir, $CargoHome) { if (-not (Test-Path $p)) { throw "Missing dependency folder: $p" } }
if (-not (Get-Command cargo.exe -ErrorAction SilentlyContinue)) {
    $env:PATH = "$env:USERPROFILE\.cargo\bin;$env:PATH"
    if (-not (Get-Command cargo.exe -ErrorAction SilentlyContinue)) { throw 'cargo.exe not found (install Rust via rustup).' }
}
Assert-NoOtherBuild
$cmake = Get-ShiftloomCMake
New-Item -ItemType Directory -Force $BuildDir | Out-Null

& $cmake -S $RepoPath -B $BuildDir -G 'Visual Studio 17 2022' -A x64 `
    "-DOpenCV_DIR=$(Fwd $OpenCVDir)" -DOpenCV_STATIC=ON `
    "-DSHIFTLOOM_AE_SDK_DIR=$(Fwd $AeSdkDir)" `
    "-DSHIFTLOOM_ENGINES_DIR=$(Fwd $EnginesDir)" `
    "-DSHIFTLOOM_CARGO_HOME=$(Fwd $CargoHome)" `
    -DSHIFTLOOM_BUILD_AE=OFF -DSHIFTLOOM_MA_BUILD_CLI=OFF -DSHIFTLOOM_MA_BUILD_NUKE=OFF `
    -DSHIFTLOOM_BUILD_FR_CORE=ON -DSHIFTLOOM_BUILD_STORE=ON -DSHIFTLOOM_BUILD_ENGINE_PERF=ON `
    -DSHIFTLOOM_BUILD_AE_FRAME_REPAIR=ON -DSHIFTLOOM_BUILD_AE_MOTION_ALIGN2=ON
if ($LASTEXITCODE -ne 0) { throw "configure failed (exit $LASTEXITCODE)" }
"Configured. Build with: scripts\windows\build-ae.ps1 -BuildDir `"$BuildDir`""
