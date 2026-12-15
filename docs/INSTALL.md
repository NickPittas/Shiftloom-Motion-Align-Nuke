# Shiftloom for Nuke 17.1 on Linux

This offline installer includes Motion Align, Frame Repair, RIFE Retimer, the Shiftloom dock, private Python environments, Face, RIFE 4.26 and CUDA libraries. Install the NVIDIA driver and licensed Nuke separately. The Shiftloom editor and a system Python are unnecessary.

Use x86-64 Linux, kernel 5.4 or newer with pidfd support, Nuke 17.1 and a CUDA-capable NVIDIA GPU compatible with the bundled PyTorch CUDA 12.8 runtime. The native module was built on glibc 2.28. The installer checks the actual dependencies and runs GPU inference before replacing anything. Allow 10 GiB of free space in your user data directory in addition to the download. The included CUDA profile covers up to 2,088,960 padded pixels. It does not qualify 4K or RIFE CPU.

## Install

Finish all jobs and close Nuke. Place the installer and checksum in one directory. From that directory run as your usual Nuke user without sudo.

```bash
sha256sum -c Shiftloom-Nuke-17.1-Linux-x86_64.run.sha256
bash Shiftloom-Nuke-17.1-Linux-x86_64.run
```

By default the installer uses `/opt/Nuke17.1v1`. For another 17.1 installation set `NUKE_DIR` to its directory before running the installer. Remove any `SHIFTLOOM_PLUGIN_RUNTIME` override when using the bundled runtime. Use the same HOME and XDG_DATA_HOME as your Nuke session.

Open Nuke and look under **Nodes → Shiftloom**. Create a fresh Motion Align, Frame Repair or RIFE Retimer node. Open Shiftloom from Motion Align or Frame Repair for the dock. On a render machine, install under the account that executes the job.

## Upgrade and restore

Each installation replaces the native plug-in folder and the per-user ShiftloomPlugins Python and runtime directories. This also replaces custom profiles in that runtime. It moves the previous directories into the printed backup folder before switching. Saved results, source footage and project files stay in place.

With Nuke closed, move the new `~/.nuke/Shiftloom-17.1` outside Nuke's plug-in paths. Move the new `cpython` and `runtime` folders out of `${XDG_DATA_HOME:-$HOME/.local/share}/ShiftloomPlugins`. Restore the corresponding backed-up folders to those locations. The installer copies the previous init.py to the backup. If needed, remove only the Shiftloom registration from the live init.py, preserving any later edits. For a first install with no prior files, omit the restore steps.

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

From the distribution checkout, use a Release build of ShiftloomMotionAlignNuke17_1 with Follow, Frame Repair and Store enabled. Build against the Nuke 17.1 SDK and OpenCV 4.12 on an EL8-compatible toolchain for the same glibc baseline. The output directory must contain the module and its three OpenCV libraries. Use a clean, provisioned runtime with private CPython 3.12.9, Face 1.4.0, RIFE and the matching CUDA profile. The packager reads the committed Nuke menu and dock from HEAD. Keep the module, worker scripts and runtime profile at matching revisions.

```bash
bash packaging/linux/payload.sh build/linux17/out "${XDG_DATA_HOME:-$HOME/.local/share}/ShiftloomPlugins" build/linux17/payload.tar.gz
bash packaging/linux/assemble.sh build/linux17/payload.tar.gz build/installers
```
