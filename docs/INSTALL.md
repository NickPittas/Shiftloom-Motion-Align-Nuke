# Nuke 17.1 on Linux x86-64

## OpenFX candidate d368c4d

Use `Shiftloom-Nuke-17.1-Linux-x86-64-dev-d368c4d.zip`. Avoid Linux 4429407, which omitted the required OpenCV libraries. Keep the new bundles intact. Each contains the three OpenCV 4.12 libraries alongside the plug-in, worker scripts and license notices.

### Install or replace both bundles

Finish all Nuke jobs, save your work and exit Nuke before replacing the installed files. In the directory containing the ZIP, run this block in Bash or Zsh. It checks the archive and all 22 files, then moves any previous Shiftloom bundles outside the OFX search path before copying the new ones.

```sh
(
  set -eu
  zip=Shiftloom-Nuke-17.1-Linux-x86-64-dev-d368c4d.zip
  echo "4285daf19543785aae6202134891410be9d6b7a914d2c573da2ce29656652f75  $zip" | sha256sum -c -
  stage=$(mktemp -d)
  unzip -q "$zip" -d "$stage"
  cd "$stage"
  sha256sum -c SHA256SUMS
  dest=/usr/OFX/Nuke
  sudo mkdir -p "$dest"
  backup=$(sudo mktemp -d /var/backups/shiftloom-ofx.XXXXXXXX)
  echo "Previous bundles go in $backup"
  for bundle in ShiftloomFrameRepair.ofx.bundle ShiftloomMotionAlign.ofx.bundle; do
    if [ -e "$dest/$bundle" ]; then sudo mv "$dest/$bundle" "$backup/"; fi
    sudo cp -a "$bundle" "$dest/"
  done
  (cd "$dest" && sha256sum -c "$stage/SHA256SUMS")
)
```

Start Nuke normally. Avoid loading duplicate copies via `OFX_PLUGIN_PATH`. For a one-session trial on a machine without an existing copy, point the search path at the extracted folder containing both bundles.

```sh
OFX_PLUGIN_PATH="/path/to/extracted-folder${OFX_PLUGIN_PATH:+:$OFX_PLUGIN_PATH}" /opt/Nuke17.1v1/Nuke17.1
```

### Find the nodes

Open **Shiftloom** on the Nodes toolbar or press **Tab** over the Node Graph and search for `ShiftloomMotionAlign` or `ShiftloomFrameRepair`. Double-click the node to open Properties. No startup script is required. The Nuke classes are `OFXcom.shiftloom.MotionAlign_v1` and `OFXcom.shiftloom.FrameRepair_v1`.

### First use

1. **Motion Align** — Connect generated footage to Source and the original to Target. For the verified workflow, enable **Keep whole Source frames**, leave **Detect cuts** and **Follow Performance** off, then click **Analyse**. Watch Nuke’s Progress panel and wait for **Result ready** in Status before viewing the result. Follow Performance enables Priority, Sampling, Pairs and Hold controls.
2. **Frame Repair** — Connect Source and press **Analyse**. The editable **Frames** field lists new repeated frames. If there are none, Status says so. Choose **FFmpeg** and press **Generate** to repair the listed frames. The Nuke process needs `ffmpeg` on PATH with the `minterpolate` filter. Check the repaired frame in the Viewer. Standard premultiplied RGBA input is supported.
3. Use full resolution, single view and the correct input colorspaces. Keep the stored result folders available when moving a script.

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
