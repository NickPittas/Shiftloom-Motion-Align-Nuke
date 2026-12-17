# Shiftloom for After Effects 2026 and 2027 on Windows

Use Windows x64, After Effects 2026 or 2027, an NVIDIA GPU with a CUDA 12.8 compatible driver and 15 GB free. Sign in as the Windows user who runs AE. Administrator permission is required for Adobe’s plug-in and panel folders. The runtime belongs to the installing account. A custom SHIFTLOOM_PLUGIN_RUNTIME must be unset.

1. Save your work, finish any renders and close AE.
2. Run `Shiftloom-AE-2026-Online.exe` and confirm the Windows prompt. The filename retains 2026 for compatibility with existing links. Setup detects both versions through their executable versions, default paths and Windows registry entries. When several installations are found, choose one. If none are found, select the application folder or its Support Files folder. Click Install. Setup displays progress, uses Windows TLS settings and retries failed online downloads with the built-in Windows downloader when available. No GitHub software or login is required. For offline installation, put `ae2026-runtime-01.zip` through `ae2026-runtime-04.zip` from the same release in a `packages` folder beside the EXE. Leave them zipped. The effects archive is embedded in the EXE. Setup verifies their sizes and SHA-256 hashes.
3. Leave the installer open until the final result dialog appears. It verifies the SHA-256 of every archive, loads the Face model and checks CUDA. Verified downloads are reused on subsequent runs.
4. Start AE, open **Window → Extensions → Shiftloom** and select a footage layer. The panel controls Motion Align 2, Frame Repair and RIFE Retimer.

### Checking or repairing a PC

Run `Shiftloom-AE-Check.exe` under the same Windows account you use for AE. It needs no administrator privileges or system Python, GitHub or Rust installation. It checks the plug-in and dock files, starts the bundled Python environments, loads the Face model and interpolates a small frame using the RIFE weights on CUDA. It does not open AE or change the installation. A passing result does not verify the Analyse buttons in AE.

Setup and Check display the result and the log location. Logs are named `Shiftloom-AE-*.log` under `%TEMP%`. If components are missing, close AE and rerun the online installer. Setup reuses verified downloads, replaces the managed files and rolls back replacements if verification fails. Check the log for driver or permissions errors before retrying. If elevation requires a different Windows account, the per-user runtime may be installed under that account and unavailable to the AE user.

For unattended deployment with multiple versions or a custom location, pass `--quiet "--ae-folder=D:\Adobe\Adobe After Effects 2027"`. Without an unambiguous destination, unattended setup exits before installing.

The installer replaces the dedicated Shiftloom plug-in folder and panel. Existing versions are backed up under `%ProgramFiles%\Shiftloom\Backups\AE2026` or `AE2027`. On another drive, setup uses a `Shiftloom Backups` folder next to Support Files. Replaced runtime components are backed up under `%LOCALAPPDATA%\ShiftloomPlugins\Backups`. Projects and the results folder stay in place. The installer tries to restore previous components on failure. Keep the backups until you have verified your projects.

## Building the release

Build the FFmpeg helper with `packaging/windows/build-ffmpeg.sh` in an empty Linux directory using MinGW-w64. Copy that build directory to `C:\Builds\FFmpeg`. Use `packaging/windows/sign-panel.ps1` with Adobe ZXPSignCmd to sign the CEP folder. Run `packaging/windows/build.ps1 -Output C:\Builds\AE-Release -Extension C:\Builds\Shiftloom.zxp -FfmpegBuild C:\Builds\FFmpeg` from the distribution checkout on the Windows packaging machine with the tested effects, dock, CPython 3.12.9, Face, RIFE and qualification profiles installed. Use a fresh release tag in Installer.cs for changed payloads. Upload the installer and checker, their checksums and all ZIPs from packages as individual assets of that tag. The local mirror option accepts only HTTP on 127.0.0.1 and uses the same embedded checksums as the GitHub download.

## Using the effects independently

Select the footage layer and use Motion Align 2 → Analyse or Frame Repair → Analyse and Generate in Effect Controls. The extension can stay closed. RIFE Retimer renders from its parameter values and keys.

The installer includes the signed Shiftloom ZXP and installs its contents in the shared Adobe CEP extensions directory. It backs up the old Shiftloom ScriptUI panel during upgrade. A ZXP alone requires the matching native effects and runtime. The Windows plug-ins prefer their own FFmpeg interpolation executable in tools. Setup leaves the system PATH unchanged. FFmpeg 8.0.1 is distributed under LGPL 2.1 or later with source, license and build instructions in tools/ffmpeg-source.

## Changing interpolation engines

GIMM-VFI and BiM-VFI need a one-time setup with a separate 64-bit CPython 3.12.9: `python -I runtime/setup.py vfi`. It downloads about 270 MB of model files and builds a private Python environment of several GB (no 397 MB ImageNet file). The Windows installer carries the runtime and checks both models on the GPU.

After a Motion Align analysis with RIFE CUDA, RIFE CPU, GIMM-VFI, BiM-VFI or FFmpeg, select another of those engines and choose **Render timing**. This checks the saved inputs and renders the fractional frames again with the same timing. It never starts a fresh solve. The previous generation remains active until the replacement finishes.

With the dock closed, change the engine and press **Analyse** in Effect Controls. This reuses matching fractional timing automatically. If the saved inputs or alignment settings no longer match, Analyse can run a fresh solve. Automatic and Whole Frames have different timing requirements.

For Frame Repair, change the engine and use **Generate** with the existing repair markers.
