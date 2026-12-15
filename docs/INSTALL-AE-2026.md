# Shiftloom for After Effects 2026 on Windows

Use Windows x64, After Effects 2026 in the default Adobe location, an NVIDIA GPU with a CUDA 12.8 compatible driver and 15 GB free. Sign in as the Windows user who runs AE. Administrator permission is required for Adobe’s plug-in and panel folders. The runtime belongs to the installing account. A custom SHIFTLOOM_PLUGIN_RUNTIME must be unset.

1. Save your work, finish any renders and close AE.
2. Run `Shiftloom-AE-2026-Online.exe` and confirm the Windows prompt. Setup starts automatically, uses Windows TLS settings and retries failed online downloads with the built-in Windows downloader when available. No GitHub software or login is required. For offline installation, put `ae2026-effects.zip` and `ae2026-runtime-01.zip` through `ae2026-runtime-04.zip` from the same release in a `packages` folder beside the EXE. Leave them zipped. Setup verifies their sizes and SHA-256 hashes.
3. Leave the installer open until it closes automatically. It verifies the SHA-256 of every archive, loads the Face model and checks CUDA. Verified downloads are reused on subsequent runs.
4. Start AE, open **Window → Shiftloom.jsx** and select a footage layer. The panel controls Motion Align 2, Frame Repair and RIFE Retimer.

The installer replaces the dedicated Shiftloom plug-in folder and panel. Existing versions are backed up under `%ProgramFiles%\Shiftloom\Backups\AE2026`. Replaced runtime components are backed up under `%LOCALAPPDATA%\ShiftloomPlugins\Backups`. Projects and the results folder stay in place. The installer tries to restore previous components on failure. Keep the backups until you have verified your projects.

## Building the release

Run `packaging/windows/build.ps1 -Output C:\Builds\AE-Release` from the distribution checkout on the Windows packaging machine with the tested effects, dock, CPython 3.12.9, Face, RIFE and qualification profiles installed. Use a fresh release tag in Installer.cs for changed payloads. Upload the EXE, its checksum and all ZIPs from packages as individual assets of that tag. The local mirror option accepts only HTTP on 127.0.0.1 and uses the same embedded checksums as the GitHub download.
