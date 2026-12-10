# Shiftloom Motion Align for Nuke and After Effects

## Nuke 17.1 on Linux

A native two-input node that aligns generated Source footage to the original Target timeline. Analyze finds matching frames and repairs flagged frames using Source pixels. A normal Nuke Write renders the result.

**[Download the Linux x86-64 plug-in for Nuke 17.1](https://github.com/NickPittas/Shiftloom-Motion-Align-Nuke/raw/refs/heads/main/downloads/ShiftloomMotionAlign-Nuke17.1-Linux-x86_64-136c57f4.zip)** · **[Installation guide](docs/INSTALL.md)**

The guide covers extraction, startup registration in `init.py`, adding **Shiftloom → Motion Align** to the Nodes menu in `menu.py`, and finding the node with Tab search.

Verified in Nuke 17.1v1 on Linux, using conventional Nuke linear color management and directly connected non-raw Reads. On the 747-frame reference clip, Analyze took 116.89 seconds. Your timing will depend on the machine, footage, and graph.

## After Effects 26.5 on Windows

Apply **Shiftloom Motion Align** to the original footage layer (Target) and select the generated footage in the effect’s **Source** control. Each layer keeps its own frame rate and frame range. The Windows build includes mixed-rate matching, quiet previews before analysis, and a cancellable Analyze progress dialog.

**[Download the Windows x64 plug-in for After Effects 26.5](https://github.com/NickPittas/Shiftloom-Motion-Align-Nuke/raw/refs/heads/main/downloads/ShiftloomMotionAlign-AE26.5-Windows-x64-c52d2090.zip)** · **[After Effects installation and usage](docs/INSTALL-AE.md)**

The Windows package matches the binary installed on Kamino-3. Live AE verification of the progress dialog, Cancel button, and mixed-rate render remains pending.

## Source and packages

The source snapshot comes from Shiftloom revision `c52d20902643b162a48f04b7cfba538984d92759`. It includes both native adapters, their shared C++ engine, the companion CLI and the CMake build definitions. The Linux Nuke download remains the tested build from `136c57f489816c26afb6d6666910552da1c1465f`. Building from source requires OpenCV 4.12.0 and the SDK for the selected host.

| Package | ZIP SHA-256 |
| --- | --- |
| Nuke 17.1 · Linux x86-64 | `9fd97f8de6eeb2dbd410088c7fa0d25680a58308c4cd853e16316c78acb4e2af` |
| After Effects 26.5 · Windows x64 | `ae1580432b3208868a6c2817eeccc49140399f4085a950a61c0ce7e279de6a3e` |
