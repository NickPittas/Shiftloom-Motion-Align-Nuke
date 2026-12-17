# Shiftloom for Nuke 17.1 on Linux

Both Linux installers include Motion Align, Frame Repair, RIFE Retimer, the Shiftloom dock, private Python environments, Face, RIFE 4.26, GIMM-VFI, BiM-VFI and CUDA libraries. Install the NVIDIA driver and licensed Nuke separately. The Shiftloom editor and a system Python are unnecessary.

Use x86-64 Linux, kernel 5.4 or newer with pidfd support, Nuke 17.1 and a CUDA-capable NVIDIA GPU compatible with the bundled PyTorch CUDA 12.8 runtime. The native module was built on glibc 2.28. The installer checks the actual dependencies and runs GPU inference before replacing anything. Allow 10 GiB of free space in your user data directory in addition to the download. The included CUDA profile covers up to 2,088,960 padded pixels. It does not qualify 4K or RIFE CPU.

## Online installation

Finish all jobs and close Nuke. For private GitHub releases, install GitHub CLI and sign in with a repository member account using `gh auth login --hostname github.com`. Leave GitHub CLI signed in while installing. Download the online installer and its checksum from the same release. Run as the Nuke user without sudo.

```bash
sha256sum -c Shiftloom-Nuke-17.1-Linux-online.sh.sha256
bash Shiftloom-Nuke-17.1-Linux-online.sh
```

The installer uses curl and GNU tar. It downloads the nodes first, checks the installed runtime against the release and downloads the pinned Python, Face, RIFE CUDA, GIMM-VFI and BiM-VFI archives only when needed. Allow 13 GiB of free space for a first install, plus several GB more for the private GIMM-VFI/BiM-VFI Python environment and its model files (about 270 MB). A compatible update downloads only the small nodes archive. The installer still loads Face and runs RIFE, GIMM-VFI and BiM-VFI on the GPU before switching. Compatible updates leave the existing runtime in place and back up the plug-ins and startup script.

Run the same command after an interruption to resume. Partial files are kept in the ShiftloomPlugins `.downloads` directory until installation succeeds. The installer checks every archive against its embedded size and SHA-256. A damaged download is discarded. For a studio mirror, append `--base-url https://example.org/shiftloom/version` pointing to the matching release assets. Custom mirrors use curl without GitHub credentials.

## Offline installation

Finish all jobs and close Nuke. Place the installer and checksum in one directory. From that directory run as your usual Nuke user without sudo.

```bash
sha256sum -c Shiftloom-Nuke-17.1-Linux-x86_64.run.sha256
bash Shiftloom-Nuke-17.1-Linux-x86_64.run
```

## Running Nuke after either installation

By default the installer uses `/opt/Nuke17.1v1`. For another 17.1 installation set `NUKE_DIR` to its directory before running the installer. Remove any `SHIFTLOOM_PLUGIN_RUNTIME` override when using the bundled runtime. Use the same HOME and XDG_DATA_HOME as your Nuke session.

Open Nuke and look under **Nodes → Shiftloom**. Create a fresh Motion Align, Frame Repair or RIFE Retimer node. Open Shiftloom from Motion Align or Frame Repair for the dock. On a render machine, install under the account that executes the job.

## Upgrade and restore

The installer backs up the native plug-in folder and previous startup file. An offline install or a runtime change also replaces and backs up the per-user ShiftloomPlugins Python and runtime directories, including custom profiles. A compatible online update keeps those directories in place. Saved results, source footage and project files stay in place.

With Nuke closed, move the new `~/.nuke/Shiftloom-17.1` outside Nuke's plug-in paths. Only if the installer replaced the runtime, move the new `cpython` and `runtime` folders out of `${XDG_DATA_HOME:-$HOME/.local/share}/ShiftloomPlugins`. Restore the corresponding backed-up folders to those locations. The installer copies the previous init.py to the backup. If needed, remove only the Shiftloom registration from the live init.py, preserving any later edits. For a first install with no prior files, omit the restore steps.

## Remove the retired Nuke plug-ins on Linux

1. Let all jobs finish, save your work and close Nuke.
2. In `/usr/OFX/Nuke`, remove only `ShiftloomMotionAlign.ofx.bundle` and `ShiftloomFrameRepair.ofx.bundle`. If you installed into a custom OFX folder, remove those two bundles there. Leave other plug-ins and search paths alone.
3. If you installed the artist panel, remove only the following registration line from `~/.nuke/menu.py`.

   ```python
   import Shiftloom; Shiftloom.register()  # Shiftloom artist panel
   ```

4. Check for the installer marker `~/.nuke/Shiftloom/.shiftloom-panel`. Only if present, remove the installer’s files from that directory — `__init__.py`, `delivery.py`, `panel.py`, `preview.py`, `results.py`, `widgets.py` and the marker. Leave unrelated files intact.

Old scripts may open with missing nodes. Keep the originals and avoid saving over them. Preserve your media and Shiftloom result folders.

## Rebuild the offline Linux package

From the distribution checkout, use a Release build of ShiftloomMotionAlignNuke17_1 with Follow, Frame Repair and Store enabled. Build against the Nuke 17.1 SDK and OpenCV 4.12 on an EL8-compatible toolchain for the same glibc baseline. The output directory must contain the module and its three OpenCV libraries. Use a clean, provisioned runtime with private CPython 3.12.9, Face 1.4.0, RIFE, GIMM-VFI (`python/vfi`) and BiM-VFI and the matching CUDA profiles (`cuda.json`, `gimm-cuda.json`, `bim-cuda.json`). The packager reads the committed Nuke menu and dock from HEAD. Keep the module, worker scripts and runtime profile at matching revisions.

```bash
bash packaging/linux/payload.sh build/linux17/out "${XDG_DATA_HOME:-$HOME/.local/share}/ShiftloomPlugins" build/linux17/payload.tar.gz
bash packaging/linux/assemble.sh build/linux17/payload.tar.gz build/installers
```


## Build the online release

Use the same inputs as the offline build. Choose a new output directory and set TAG to the intended GitHub release tag.

```bash
bash packaging/linux/payload.sh build/linux17/out "${XDG_DATA_HOME:-$HOME/.local/share}/ShiftloomPlugins" build/online/assets --online
bash packaging/linux/assemble-online.sh build/online/assets "$TAG"
```

Attach the generated online shell installer and its checksum, `nodes.tar.gz` and every `runtime.partNN.gz` to that tag. Keep the filenames unchanged. The runtime digest file is a build input embedded in the installer. To test before publishing, serve the assets directory on loopback with HTTP byte-range support and pass `--base-url http://127.0.0.1:PORT` to the generated installer.
