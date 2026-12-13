# Shiftloom Motion Align & Frame Repair

Two OpenFX nodes for Nuke 17.1 that work on the timing of a shot.

- **Motion Align** retimes generated footage to match the original shot. Use it when an action happens too early or too late in the generated version.
- **Frame Repair** finds repeated frames and rebuilds the frames you choose from surrounding footage. Use it when a shot briefly freezes or skips.

## Install or update on Linux

1. Get `Shiftloom-Nuke-Linux.run` from **Releases**. It contains both nodes for Linux x86-64.
2. Let any jobs finish, save your work and close Nuke.
3. Open a terminal in the folder containing the installer and run the command below. Enter your Linux password if prompted.

   ```bash
   bash Shiftloom-Nuke-Linux.run
   ```

4. Reopen Nuke. Hover over the Node Graph, press **Tab** and type **Shiftloom**. Both nodes also appear in the **Shiftloom** toolbar group.

Use the same command for updates. It replaces both installed bundles without keeping backups. You don’t need to edit `init.py` or `menu.py`.

## Motion Align

1. Add `ShiftloomMotionAlign` and double-click it to open Properties.
2. Connect the **generated clip** to **Source** and the **original shot** to **Target**.
3. Choose **Retime method**. Start with **Whole Frames** to use existing frames unchanged. Leave **Detect cuts** and **Follow Performance** off.
4. Click **Analyse**. You can track or cancel the job in Nuke’s **Progress** panel.
5. When **Status** says **Result ready**, connect the node to the Viewer and compare the timing with Target.

**Retime method** works with Follow Performance on or off. Click **Analyse** again after changing it.

- **Automatic** uses the standard alignment solver. Enable **Keep whole Source frames** to prevent warping. With Follow Performance on, Automatic uses whole frames.
- **Whole Frames** always uses existing Source frames.
- **RIFE CPU** and **RIFE CUDA** synthesize in-between frames where the timing calls for them. Exact matches keep the original Source pixels.

Enable **Follow Performance** for facial or lip timing. It unlocks **Priority**, **Pairs** and **Hold after frame**.

## Frame Repair

1. Add `ShiftloomFrameRepair` and connect the clip to **Source**.
2. Click **Analyse**. Review the repeated frames it adds to the editable **Frames** list.
3. Remove any intentional holds. You can also enter individual frames or ranges yourself, for example `32, 48-50`.
4. Choose **FFmpeg** under **Engine** and click **Generate**. Check **Status**, then scrub through the repaired frames in the Viewer.

Only the listed frames are candidates for repair. Other frames pass through unchanged.

## Requirements and saved results

- Work at full resolution in a single view.
- **FFmpeg** needs the `minterpolate` filter and must be on Nuke’s `PATH`.
- **Follow Performance** needs Shiftloom’s face runtime. **RIFE CPU** and **RIFE CUDA** need the corresponding RIFE setup. These optional runtimes are separate from the plug-ins.
- Keep the **Results folder** with your project when moving a script. The nodes use files in that folder to render saved results.

## Guides

- [Linux setup, troubleshooting and removal](docs/INSTALL.md)
- [Nuke on Windows](docs/INSTALL-Nuke-Windows.md)
- [Motion Align for After Effects on Windows](docs/INSTALL-AE.md)
