# Shiftloom Motion Align & Frame Repair

Two OpenFX nodes for Nuke 17.1 that work on the timing of a shot.

- **Motion Align** retimes generated footage to match the original shot. Use it when an action happens too early or too late in the generated version.
- **Frame Repair** finds repeated frames and rebuilds the frames you choose from surrounding footage. Use it when a shot briefly freezes or skips.

## Install or update on Linux

1. Get `Shiftloom-Nuke-Linux.run` from **Releases**. It contains both nodes for Linux x86-64.
2. Let any jobs finish, save your work and close Nuke.
3. Open a terminal in the folder containing the installer and run the command below. Enter your Linux password if prompted.

   ```bash
   bash Shiftloom-Nuke-Linux.run --panel
   ```

4. Reopen Nuke. Hover over the Node Graph, press **Tab** and type **Shiftloom**. Both nodes also appear in the **Shiftloom** toolbar group.

Select a node and choose **Shiftloom → Open selected node panel**. The panel installs for your account only. Use the same command for updates. It replaces both bundles without keeping backups. Use `--ofx-only` for the bare plug-ins or `--remove-panel` to remove the panel.

The panel uses an sRGB preview for timing comparisons. Use the Nuke Viewer for your project display transform. The panel installer adds the Motion Align Group with selectable output range. Bare OFX nodes lack that Group.

## Motion Align

1. Add `ShiftloomMotionAlign` and double-click it to open Properties.
2. Connect the **generated clip** to **Source** and the **original shot** to **Target**.
3. Choose **Retime method**. Start with **Whole Frames** to use existing frames unchanged. Leave **Detect cuts** and **Follow Performance** off.
4. Click **Analyse**. You can track or cancel the job in Nuke’s **Progress** panel.
5. Choose **Output range**. **Target** uses the original shot’s range, **Source** uses the generated clip’s range, and **User Defined** uses your Start and End frames. Changing delivery length reuses the solve. The mapping table stays in Target time.

The panel installer creates new Motion Align nodes as self-contained Nuke groups. Inside, Nuke’s Retime selects the nearest solved frame for delivery. Existing bare OFX nodes keep their original wiring and range behaviour.

**Retime method** works with Follow Performance on or off. Click **Analyse** again after changing it.

- **Automatic** uses the standard alignment solver. Enable **Keep whole Source frames** to prevent warping. With Follow Performance on, Automatic uses whole frames.
- **Whole Frames** always uses existing Source frames.
- **RIFE CPU** and **RIFE CUDA** synthesize in-between frames where the timing calls for them. Exact matches keep the original Source pixels.

Use **Match frames** to lock one input, scrub the other and add a visual match. Expand **Mapping** to inspect solved frames and repeats. Enable **Follow Performance** for facial or lip timing, priority and holds.

## Frame Repair

1. Add `ShiftloomFrameRepair` and connect the clip to **Source**.
2. Click **Analyse**. Review the repeated frames it adds to the editable **Frames** list.
3. Remove intentional holds. Add the current frame or use **Set In**, **Set Out** and **Add range**. Expand **Repairs** to inspect the donor frames.
4. Choose **FFmpeg** under **Engine** and click **Generate**. Check **Status**, then scrub through the repaired frames in the Viewer.

Only the listed frames are candidates for repair. Other frames pass through unchanged.

## Requirements and saved results

- Work at full resolution in a single view.
- **FFmpeg** needs the `minterpolate` filter and must be on Nuke’s `PATH`.
- **Follow Performance** needs Shiftloom’s face runtime. **RIFE CPU** and **RIFE CUDA** need the corresponding RIFE setup. These optional runtimes are separate from the plug-ins.
- **Open folder** shows the active result. Linux defaults to `~/.local/share/Shiftloom/PluginResults` or `$XDG_DATA_HOME/Shiftloom/PluginResults`. **Destination** affects the next solve or generation. Keep existing folders at their saved paths. **Clear previews** only clears panel thumbnails.

## Guides

- [Linux setup, troubleshooting and removal](docs/INSTALL.md)
- [Nuke on Windows](docs/INSTALL-Nuke-Windows.md)
- [Motion Align for After Effects on Windows](docs/INSTALL-AE.md)
