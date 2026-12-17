# Shiftloom Motion Align & Frame Repair

**Motion Align** retimes generated footage to match the movement in an original shot. The generated clip is the Source. The original is the Target.

**Frame Repair** finds repeated frames and rebuilds selected frames from surrounding footage. Review the selection before generating to keep intentional holds.

## Nuke 17.1

The OpenFX builds are retired after reports of freezes and repeated errors during playback. Avoid using them in working projects. The [native Linux installer](docs/INSTALL.md) includes Motion Align, Frame Repair, Shiftloom Retimer and the Shiftloom dock.

If you installed an earlier version, follow the removal guide for [Linux](docs/INSTALL.md) or [Windows](docs/INSTALL-Nuke-Windows.md). Keep your original scripts and saved results.

## After Effects on Windows

The [Windows installer for After Effects 2026](docs/INSTALL-AE-2026.md) includes Motion Align 2, Frame Repair, Shiftloom Retimer, the Shiftloom panel, Face and RIFE CUDA. The [earlier Motion Align guide](docs/INSTALL-AE.md) covers the original single effect.

## Releases

Published packages belong in **Releases**. Check the host, platform and version there before installing. Older OpenFX packages are affected by the warning above.

## Optional plug-in runtimes

The development package runs independently of the Shiftloom editor. It never starts the editor or connects to an editor service. The Linux installer bundles its own Face, RIFE CUDA, GIMM-VFI and BiM-VFI runtimes. The following setup is for the Windows After Effects development effects.

From the staged AfterEffects directory, use a separate 64-bit CPython 3.12.9 installation. Run `python -I runtime/setup.py face` for Follow Performance or `python -I runtime/setup.py rife` to stage the RIFE model and dependencies, or `python -I runtime/setup.py vfi` to stage GIMM-VFI and BiM-VFI. The `vfi` setup runs once: it downloads about 270 MB of model files and builds a private Python environment of several GB (the environment is most of the size). It does not download the 397 MB ImageNet file, because the staged GIMM source is patched not to fetch it. These explicit setup commands download files. Neither runs when loading a plug-in or rendering. Keep the interpreter installed for the private virtual environments.

The default location is `%LOCALAPPDATA%/ShiftloomPlugins/runtime` on Windows and `$XDG_DATA_HOME/ShiftloomPlugins/runtime` on Linux (defaulting to `~/.local/share/ShiftloomPlugins/runtime`). An absolute `SHIFTLOOM_PLUGIN_RUNTIME` overrides it for both setup and host processes. Use a new directory for a fresh installation. Setup refuses to overwrite an existing runtime.

RIFE also needs a measured, approved `rife-profiles/cpu.json` or `rife-profiles/cuda.json` in that directory. GIMM-VFI and BiM-VFI run on CUDA only and need `rife-profiles/gimm-cuda.json` and `rife-profiles/bim-cuda.json` for the packaged worker and runtime. Setup does not create or copy qualification records. Without a matching record the selected backend remains unavailable. The development builds still require clean-machine provisioning and in-host verification.

New saved effects use the per-user `ShiftloomPlugins/results` directory under the same OS data location. Changing the runtime directory has no effect on saved results. Existing projects continue to read the exact directory stored with each generation. No files are moved or deleted.
