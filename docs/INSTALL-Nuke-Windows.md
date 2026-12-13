# Install Shiftloom plug-ins for Nuke 17.1 on Windows

This page covers the prerelease OFX packages (dev 4429407) and, in the legacy section, the earlier native-module DLL package. 64-bit Windows only; for Linux see [docs/INSTALL.md](INSTALL.md) and for downloads the [repository README](../README.md).

## Prerelease OFX packages (dev 4429407)

These are prerelease development builds of two OpenFX plug-ins for Nuke 17.1 on 64-bit Windows: **Shiftloom Frame Repair** and **Shiftloom Motion Align**, shipped as OFX bundles instead of the native DLL described below. They were compiled and packaged from source; no live verification in a Nuke window is claimed yet.

- Release page: <https://github.com/NickPittas/Shiftloom-Motion-Align-Nuke/releases/tag/nuke-ofx-17.1-dev-4429407>
- File: `Shiftloom-Nuke-17.1-Win64-dev-4429407.zip` (SHA-256 `961434045cab0e41da3860cc406d69e2810da1a4eeb0332504af1c85d069d51b`; compare against the release page)
- ZIP root contents: `ShiftloomFrameRepair.ofx.bundle/`, `ShiftloomMotionAlign.ofx.bundle/` and `SHA256SUMS`

### Install

Finish or cancel every running job, render and analysis in Nuke first. Never restart Nuke while any task is running.

1. Extract the ZIP to a folder you control. Check the ZIP against the SHA-256 on the release page, then check every member (PowerShell, from the extracted folder):

   ```powershell
   Get-Content .\SHA256SUMS | ForEach-Object {
     $sum, $file = $_ -split '  ', 2
     if ((Get-FileHash $file -Algorithm SHA256).Hash -ieq $sum) { "OK  $file" } else { "FAIL  $file" }
   }
   ```

   Every line must say `OK`. Stop and re-download on any mismatch.

2. Copy the two bundles intact into the system OFX folder with an elevated PowerShell (copy the whole `.ofx.bundle` folders). Create the destination directory first and stop at the first failure:

   ```powershell
   $ErrorActionPreference = 'Stop'
   New-Item -ItemType Directory -Force -Path 'C:\Program Files\Common Files\OFX\Nuke' | Out-Null
   Copy-Item -Recurse .\ShiftloomFrameRepair.ofx.bundle, .\ShiftloomMotionAlign.ofx.bundle 'C:\Program Files\Common Files\OFX\Nuke\'
   ```

   If any command fails, stop; do not continue and do not restart Nuke.

   Nuke loads OFX plug-ins from its plug-in paths; see Foundry's [Loading OFX plug-ins](https://learn.foundry.com/nuke/current/content/comp_environment/configuring_nuke/loading_ofx_plugins.html).

3. Restart Nuke (all jobs finished, per the note above).

### Load for one session without installing

Point `OFX_PLUGIN_PATH` at the extracted folder, then start Nuke from that same session; if the bundles load, they load for that session only. If `OFX_PLUGIN_PATH` already has a value in this session, prepend this folder to the existing entries instead of replacing them. The block below sets the variable for that single Nuke launch only and restores the previous value afterward; when the variable was unset before, the restore leaves it unset:

```powershell
$prev = $env:OFX_PLUGIN_PATH
try {
    if ($prev) {
        $env:OFX_PLUGIN_PATH = "C:\path\to\extracted-folder;$prev"
    } else {
        $env:OFX_PLUGIN_PATH = 'C:\path\to\extracted-folder'
    }
    nuke
} finally {
    $env:OFX_PLUGIN_PATH = $prev
}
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

- **Upgrade**: finish all jobs, delete only `ShiftloomFrameRepair.ofx.bundle` and `ShiftloomMotionAlign.ofx.bundle` from `C:\Program Files\Common Files\OFX\Nuke`, copy the new bundles, restart Nuke. If `OFX_PLUGIN_PATH` was set for a session load, remove only the Shiftloom entry from it, or restore the prior value recorded before the change; do not clear the variable when it holds other entries.
- **Removal**: delete those two bundle folders. If `OFX_PLUGIN_PATH` was set for a session load, remove only the Shiftloom entry from it, or restore the prior value; do not clear the variable when it holds other entries. No other Nuke files, settings or plug-ins are touched.

### Troubleshooting

- **Nodes missing from Tab search**: confirm both `.ofx.bundle` folders sit directly in `C:\Program Files\Common Files\OFX\Nuke` (or in the `OFX_PLUGIN_PATH` folder), restart Nuke after all jobs finished, and check Nuke's startup log for load errors.
- **Checksum mismatch**: re-download the ZIP; do not install it.
- **Analyse/Generate refuses**: read **Status**; it names the missing piece (FFmpeg/`minterpolate`, RIFE profile, face runtime or CUDA device). Provision or install the named piece and retry.

## Earlier packages: native module install (legacy)

This package targets Foundry Nuke 17.1v2 on 64-bit Windows. It uses Nuke's `DDImage.dll` and the Windows and MSVC runtime libraries available on the host. OpenCV 4.12.0 is statically linked.

## Load and add the node

1. Extract the ZIP to a fixed directory you control. Keep `ShiftloomMotionAlignNuke17_1.dll` at that location.
2. In Nuke's Script Editor, run the snippet below once per session. Replace the illustrative path with the absolute path to the extracted DLL.

```python
import nuke

nuke.load(r"C:/NukePlugins/Shiftloom/ShiftloomMotionAlignNuke17_1.dll")
nuke.menu("Nodes").addCommand(
    "Shiftloom/Motion Align", lambda: nuke.createNode("ShiftloomMotionAlign")
)
```

Choose **Shiftloom > Motion Align** from the node toolbar. For automatic loading, put the `nuke.load(...)` call and its import in your existing user `init.py`. Put the menu registration and its import in `menu.py`. This also makes the node class available in terminal Nuke.

## Connect and analyze

- **Target** takes the original frames that establish the output timing and geometry.
- **Source** takes the generated frames that will be aligned to the Target.
- **Match mask** optionally takes a Roto alpha on the Target timeline to guide matching during Analyze. Leave it disconnected for an unmasked Analyze.
- **Detect cuts** is off by default. Turn it on when you want Analyze to detect shot boundaries.
- **Keep whole Source frames** (default off, directly below **Detect cuts**): turn it on and press **Analyze** to give every Target frame one complete, unaltered Source frame, with no warp and no blend. It takes effect on the next Analyze; an existing result is not changed. Uncertain frames are still listed in **Status**, and when timing is uncertain a Source frame can repeat or be skipped.
- Click **Analyze**, confirm the intended Target frame range in Nuke's panel, and read the **Status** field for the result. Run Analyze again after changing the inputs or analysis options.

The node’s **Abort** button requests cancellation and preserves the previous completed analysis.

## Package records and evidence

`MANIFEST.json` identifies the source, binary and direct imports. `SHA256SUMS.txt` covers every other ZIP member.

- DLL: `ShiftloomMotionAlignNuke17_1.dll`, SHA-256 `55ab4b2247de094df310544a53dc1a08227cbb4a4dcc4a957da62fba37983fac`, 2,304,512 bytes, built for Nuke 17.1v2 x64.
- Source: `nuke-9b8b944d-source.zip`, SHA-256 `abb522110b79d1589342b9bb77096cdc715da4630180b28ea833cba10586da08`. It is the `c7cc2a6f` source, with `engine/FastSolve.cpp` and `engine/FastSolve.h` from `b6722596` and `nuke/Plugin.cpp` from `9b8b944d`.
- Checked: configure, build, PE32+ x64 DLL type, the `DDImage.dll` import, and the control names (including Match mask, Detect cuts and Keep whole Source frames) in the binary. The Windows module has **not** been loaded in Nuke yet. The behavior evidence for this source (64 Direct frames, no warps or blends, nine exact full-raster RGBA comparisons, refusal of unequal shot counts) comes from the Linux Nuke 17.1v1 build; it is not a Windows result.
- Not yet checked: first load in Windows Nuke; a positive whole-frame match across a real multi-shot edit; the checkbox and the reopened Status seen in a Nuke window; cancelling during a whole-frame solve.

OpenCV 4.12.0 is licensed under Apache License 2.0. The package includes the OpenCV license and the license for its bundled zlib 1.3.1, copyright 1995-2024 Jean-loup Gailly and Mark Adler.
