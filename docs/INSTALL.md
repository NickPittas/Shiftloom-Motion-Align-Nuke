# Install Shiftloom plug-ins for Nuke 17.1 on Linux

This page covers the prerelease OFX packages (dev 4429407) and, in the legacy section, the earlier native-module packages. Linux x86-64 only; for Windows see [docs/INSTALL-Nuke-Windows.md](INSTALL-Nuke-Windows.md) and for downloads the [repository README](../README.md).

## Prerelease OFX packages (dev 4429407)

> **Warning — do not install this Linux build (dev 4429407).** After a checksum-verified installation of `Shiftloom-Nuke-17.1-Linux-x86-64-dev-4429407.zip`, neither OFX node appeared in Tab search in a live Linux Nuke 17.1 session. Recorded environment: the user's Linux host carries OpenCV `.501` in ldconfig; the build container carried `.412`. The Linux Nuke 17.1v1 cache recorded both binaries without plugin descriptors, and neither node appeared in Tab. The exact loader diagnosis was not logged; no fix and no working Linux install are claimed. Do not work around it by aliasing `.501` or `.412` libraries, populating `/opt/ma-opencv/lib64`, or making any other system changes. The Windows package is documented separately and is unaffected by this Linux evidence. Every install command below is reference only, for a future corrected package, and loading is not guaranteed.

These are prerelease development builds of two OpenFX plug-ins for Nuke 17.1 on Linux x86-64: **Shiftloom Frame Repair** and **Shiftloom Motion Align**, shipped as OFX bundles instead of the native module described below. They were compiled and packaged from source. The live Linux Nuke 17.1 session recorded in the warning above showed neither node loaded; no successful load is verified in a Nuke window yet.

- Release page: <https://github.com/NickPittas/Shiftloom-Motion-Align-Nuke/releases/tag/nuke-ofx-17.1-dev-4429407>
- File: `Shiftloom-Nuke-17.1-Linux-x86-64-dev-4429407.zip` (SHA-256 `2f0044e7a63d2d1dc499f90630a3dfa38f323bad194be17f53e1afe5e830381b`; compare against the release page)
- ZIP root contents: `ShiftloomFrameRepair.ofx.bundle/`, `ShiftloomMotionAlign.ofx.bundle/` and `SHA256SUMS`

### Install

**Reference only.** These commands are written for a future corrected package; do not run them against the affected Linux ZIP (dev 4429407) described in the warning above. No corrected package exists yet that is verified to load; even for a corrected package, loading in Nuke is not guaranteed.

Finish or cancel every running job, render and analysis in Nuke first. Never restart Nuke while any task is running.

1. Extract the corrected-package ZIP and check every member. Replace `corrected-package.zip` with the actual corrected-package filename from the release page, and check the ZIP's SHA-256 against the release page:

   ```sh
   unzip /path/to/corrected-package.zip -d corrected-package
   cd corrected-package
   sha256sum -c SHA256SUMS
   ```

   Every line must end in `OK`. Stop and re-download on any mismatch.

2. Copy the two bundles intact into Nuke's system plug-in folder, preserving the executable bits (`cp -a` keeps them):

   ```sh
   sudo mkdir -p /usr/OFX/Nuke
   sudo cp -a ShiftloomFrameRepair.ofx.bundle ShiftloomMotionAlign.ofx.bundle /usr/OFX/Nuke/
   ```

   Nuke loads OFX plug-ins from its plug-in paths; see Foundry's [Loading OFX plug-ins](https://learn.foundry.com/nuke/current/content/comp_environment/configuring_nuke/loading_ofx_plugins.html).

3. Restart Nuke (all jobs finished, per the note above). Whether the nodes load is not guaranteed and is unverified for any corrected package.

### Load for one session without installing

Point `OFX_PLUGIN_PATH` at the extracted corrected-package folder before starting Nuke; if the bundles load, they load for that session only. If `OFX_PLUGIN_PATH` already has a value, prepend this folder to the existing entries instead of replacing them. The command below sets the variable for that single Nuke launch only and keeps any existing entries:

```sh
OFX_PLUGIN_PATH="/path/to/corrected-package${OFX_PLUGIN_PATH:+:$OFX_PLUGIN_PATH}" nuke
```

### Find the nodes

Press **Tab** in the Node Graph and type `ShiftloomFrameRepair` or `ShiftloomMotionAlign`. No `init.py` or `menu.py` change is required. Both plug-ins request the **Shiftloom** grouping, so they should appear under a Shiftloom group; the exact placement and menu naming inside the host are unverified for this prerelease.

Optional custom toolbar entry: create each node separately via Tab search, select it, and run in Nuke's Python Script Editor to print its class. Do this for Frame Repair and Motion Align one at a time; the two class names are not known in advance:

```python
print(nuke.selectedNode().Class())
```

Use the printed class names in a backed-up copy of your Nuke `menu.py` (on Linux `~/.nuke/menu.py`; on Windows the Nuke user folder that holds your `init.py`/`menu.py`). Back the file up before editing it:

```python
import nuke

nuke.menu("Nodes").addCommand(
    "Shiftloom OFX/Frame Repair",
    lambda: nuke.createNode("REPLACE-WITH-PRINTED-CLASS"),
)
nuke.menu("Nodes").addCommand(
    "Shiftloom OFX/Motion Align",
    lambda: nuke.createNode("REPLACE-WITH-PRINTED-CLASS"),
)
```

Do not guess the class names: replace `REPLACE-WITH-PRINTED-CLASS` in each `addCommand` with exactly the class `Class()` printed for that node. This substitution and the resulting menu entries are unverified for this prerelease. Restart Nuke after editing `menu.py`.

### First use

- **Motion Align**: connect the generated footage to **Source** and the original footage to **Target**. Leave **Follow Performance** off (its default) for first use and press **Analyse**. **Detect cuts**, **Keep whole Source frames** and the optional **Match mask** input behave as described in the legacy section below.
- **Frame Repair**: a single-view filter with one **Source** input. Press **Analyse** to find repeated frames (they are added to **Frames**), then **Generate**. The default **FFmpeg** engine needs `ffmpeg` on your PATH with the `minterpolate` filter.
- Both effects are single-view; the supported setup is full-resolution, directly connected Reads with correct input colorspaces (as in the legacy section below).

**Engine provisioning.** The bundles include the worker scripts only; they install or download nothing themselves.

- **RIFE CPU / RIFE CUDA** (Frame Repair engine; Motion Align **Sampling** under Follow Performance) need the Shiftloom app's provisioned RIFE profile: `<data dir>/python/rife` and `<data dir>/rife-profiles/cpu.json` / `cuda.json`.
- Motion Align **Follow Performance** with **Priority** Face or Lips needs the provisioned face runtime: `<data dir>/python/motion-align-face/1.4.0` and `<data dir>/models/motion-align-face/float16-1/face_landmarker.task`.
- The data dir is `SHIFTLOOM_DATA_DIR` when set, otherwise the Shiftloom app's per-user data folder (`~/.local/share/Shiftloom` on Linux, `%APPDATA%\Shiftloom` on Windows). Provision these through the Shiftloom application.
- Without them, the affected mode refuses with a Status naming the missing piece; there is no fallback.

### Upgrade and removal (scoped to these bundles)

- **Upgrade**: finish all jobs, delete only `ShiftloomFrameRepair.ofx.bundle` and `ShiftloomMotionAlign.ofx.bundle` from `/usr/OFX/Nuke`, copy the new bundles with `sudo cp -a`, restart Nuke. If `OFX_PLUGIN_PATH` was set for a session load, remove only the Shiftloom entry from it, or restore the prior value recorded before the change; do not clear the variable when it holds other entries.
- **Removal**: delete those two bundle folders. If `OFX_PLUGIN_PATH` was set for a session load, remove only the Shiftloom entry from it, or restore the prior value; do not clear the variable when it holds other entries. No other Nuke files, settings or plug-ins are touched.

### Troubleshooting

- **Nodes missing from Tab search**: confirm both `.ofx.bundle` folders sit directly in `/usr/OFX/Nuke` (or in the `OFX_PLUGIN_PATH` folder), restart Nuke after all jobs finished, and check Nuke's startup log for load errors.
- **Checksum mismatch**: re-download the ZIP; do not install it.
- **Analyse/Generate refuses**: read **Status**; it names the missing piece (FFmpeg/`minterpolate`, RIFE profile, face runtime or CUDA device). Provision or install the named piece and retry.

## Earlier packages: native module install (legacy)

This is a local package for Linux x86-64, built against the Nuke 17.1v1 SDK. It is not for Windows, macOS or other Nuke versions.

## 1. Extract the plug-in

Copy `ShiftloomMotionAlign-Nuke17.1-Linux-x86_64-9b8b944d.zip` to the destination PC. If upgrading, exit Nuke after your work has finished and move the existing `~/.nuke/ShiftloomMotionAlign` folder to a backup location outside Nuke's plug-in path. This matters: `unzip -n` never overwrites, so with an old folder still in place it silently keeps the old module and libraries and skips the new ones. From the directory containing the ZIP, run:

```sh
mkdir -p "$HOME/.nuke"
unzip -n ShiftloomMotionAlign-Nuke17.1-Linux-x86_64-9b8b944d.zip -d "$HOME/.nuke"
```

The module should now be at `~/.nuke/ShiftloomMotionAlign/ShiftloomMotionAlignNuke17_1.so`. Keep the three bundled OpenCV libraries beside it. To verify the installed files, run:

```sh
(cd "$HOME/.nuke/ShiftloomMotionAlign" && sha256sum -c SHA256SUMS)
```

## 2. Load the plug-in at startup

Append the following to `~/.nuke/init.py`. Create the file if needed, and keep any existing settings. Loading the module here registers the node when a saved script reopens.

```python
import os
import nuke

nuke.load(os.path.expanduser("~/.nuke/ShiftloomMotionAlign/ShiftloomMotionAlignNuke17_1.so"))
```

## 3. Add it to the Nodes menu and Tab search

Append the following to `~/.nuke/menu.py`. Create the file if needed.

```python
import nuke

nuke.menu("Nodes").addCommand(
    "Shiftloom/Motion Align",
    lambda: nuke.createNode("ShiftloomMotionAlign"),
)
```

Restart Nuke. Choose **Shiftloom → Motion Align** in the Nodes menu, or press **Tab** in the Node Graph and type **Motion Align**.

## 4. Connect and analyze

Controls on the node: **Status** (read-only), **Analyze**, **Abort**, **Detect cuts** and **Keep whole Source frames**. Inputs: **Target** (0), **Source** (1) and the optional **Match mask** (2).

Connect the original footage to **Target** (input 0) and the generated footage to **Source** (input 1). The supported setup uses full-resolution, directly connected Reads with their input colorspaces set correctly, Raw disabled, and the project's color management set to **Nuke** with a **linear** working space. Click **Analyze** to open Nuke’s Render panel. Set the full Target range and confirm. Use an ordinary Write node for the result. The node’s **Abort** button requests cancellation and preserves the previous completed analysis. By default Target and Source are each analyzed as a single shot; tick **Detect cuts** before Analyze only when the footage contains real cuts that should be matched shot by shot (the number of detected shots must then match). The setting applies to the next Analyze and does not change an existing result.

### Keep whole Source frames

**Keep whole Source frames** (default off, directly below **Detect cuts**): turn it on and press **Analyze** to give every Target frame one complete, unaltered Source frame, with no warp and no blend. It takes effect on the next Analyze; an existing result is not changed. Uncertain frames are still listed in **Status**, and when timing is uncertain a Source frame can repeat or be skipped.

### Optional: Match mask

The node has an optional third input, **Match mask**. Original footage goes to **Target**, generated footage to **Source**, and an optional Roto (animated on the Target timeline) goes to **Match mask**; its alpha marks the region whose motion should drive the timing.

- The mask steers frame timing only. On a confident match the output is the full Source frame, RGB and alpha; the mask is never applied to the output.
- It is optional. With nothing connected, or with a mask that is empty, black or one constant value, matching uses the whole frame.
- With **Detect cuts** off the timing stage always runs; with it on it runs only when the mask actually varies in at least one frame.
- Frames where the match is uncertain are listed in **Status** after Analyze (and again when the node is reopened): *approximate*, *no match, filled*, *held* (the previous Source moment repeats, so the picture pauses there) and, when a mask is used, *unguided* frame ranges, together with how many frames are *reliable (clean direct)*.
- The result saved in the script is used as it is when you render. Editing or disconnecting the mask does not change it: click **Analyze** again after changing the guide.

### If Analyze refuses a Raw Read

If Analyze refuses a Raw Read, turn Raw off on that Read. With Continue on error enabled for both attempts, running Analyze again on the same node succeeded. If it was disabled and Status still shows the old refusal, create a fresh Motion Align node, reconnect Target/Source/Match mask, and Analyze again. A new success Status confirms recomputation. A refused or repeated Analyze that did no work does not remove an alignment saved earlier; that saved alignment can still render.

For a one-session load, run the `init.py` snippet in Nuke's Script Editor and then run `nuke.createNode("ShiftloomMotionAlign")`.

## Confirm which module Nuke loaded

After an update, open the script and create a **new** Motion Align node rather than relying on one saved with an older package. Duplicate copies on the plug-in path, such as a stale `~/.nuke/ShiftloomMotionAlign` backup or another `ShiftloomMotionAlignNuke17_1.so`, can be the one that loads. In the Script Editor, run:

```python
import hashlib
for l in sorted({x.split()[-1] for x in open("/proc/self/maps") if "ShiftloomMotionAlign" in x}):
    print(l, hashlib.sha256(open(l, "rb").read()).hexdigest())
```

Every `ShiftloomMotionAlignNuke17_1.so` printed should be the single expected file, with SHA-256 `d47517bd7e0ca43c9578e983f7f9016ccce2577bbab5983407b98d438466249d`. If another path or hash appears, exit Nuke after your work has finished, move the stale copy out of the plug-in path, and start Nuke again.

An empty list means no module with this name appeared in the process map. Check the load path in your startup script and restart Nuke after saving your work.

## Package records and evidence

- Module: `ShiftloomMotionAlignNuke17_1.so`, SHA-256 `d47517bd7e0ca43c9578e983f7f9016ccce2577bbab5983407b98d438466249d`, built for the Nuke 17.1v1 SDK. `SHA256SUMS` covers every other ZIP member, including this guide.
- Source: `nuke-9b8b944d-source.zip`, SHA-256 `abb522110b79d1589342b9bb77096cdc715da4630180b28ea833cba10586da08`. It is the `c7cc2a6f` source, with `engine/FastSolve.cpp` and `engine/FastSolve.h` from `b6722596` and `nuke/Plugin.cpp` from `9b8b944d`.
- Checked on Linux Nuke 17.1v1, 64-frame shot, guide connected to Match mask, Detect cuts off, Keep whole Source frames on: Analyze gave 64 Direct frames with no warps and no blends. Nine frames were compared across the full raster, RGBA, against their selected Source frames and matched exactly; the other frames were not pixel-compared. Reopening the graph preserved the analysis and reproduced both sampled frames. With Detect cuts on, the clips gave four Target shots and one Source shot; Analyze refused the unequal pairing and kept the earlier result.
- Not yet checked: a positive whole-frame match across a real multi-shot edit; the checkbox and the reopened Status seen in a Nuke window; cancelling during a whole-frame solve.
