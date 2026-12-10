# Shiftloom Motion Align for Nuke and After Effects

## Nuke 17.1 on Linux

Connect the original footage to **Target** and the generated footage to **Source**. To guide timing, connect an animated Roto drawn on the Target timeline to the optional **Match mask** input. Leave **Detect cuts** off for a single shot. Run **Analyze** again after changing the guide.

A confident match outputs the entire selected Source frame, including alpha. When a pose is missing, Motion Align makes a best-effort repair and lists approximate, filled, and held frame ranges in **Status**.

**[Download the Linux x86-64 plug-in for Nuke 17.1](https://github.com/NickPittas/Shiftloom-Motion-Align-Nuke/raw/refs/heads/main/downloads/ShiftloomMotionAlign-Nuke17.1-Linux-x86_64-c7cc2a6f-r2.zip)** · **[Installation and usage guide](docs/INSTALL.md)**

In terminal Nuke 17.1v1 on Linux, the cut-enabled reference run reproduced all 747 frame decisions and took 117.1 seconds to analyze.

## After Effects 26.5 on Windows

Apply **Shiftloom Motion Align** to the original footage layer (Target) and select the generated footage in the effect’s **Source** control. Each layer keeps its own frame rate and frame range. The Windows build includes mixed-rate matching, quiet previews before analysis, and a cancellable Analyze progress dialog.

**[Download the Windows x64 plug-in for After Effects 26.5](https://github.com/NickPittas/Shiftloom-Motion-Align-Nuke/raw/refs/heads/main/downloads/ShiftloomMotionAlign-AE26.5-Windows-x64-c52d2090.zip)** · **[After Effects installation and usage](docs/INSTALL-AE.md)**

The Windows package matches the binary installed on Kamino-3. Live AE verification of the progress dialog, Cancel button, and mixed-rate render remains pending.

## Source and packages

The plug-in source snapshot and Linux Nuke binary correspond to Shiftloom revision `c7cc2a6f9c20cdf3a122f97ce95381d36c1bd894`. The Windows After Effects package was built from `c52d20902643b162a48f04b7cfba538984d92759`. Building from source requires OpenCV 4.12.0 and the SDK for the selected host.

| Package | ZIP SHA-256 |
| --- | --- |
| Nuke 17.1 · Linux x86-64 | `3641efaa3daf79dee7853dc48ce11119513ce4e4a83a9a3ba1407465271d9203` |
| After Effects 26.5 · Windows x64 | `ae1580432b3208868a6c2817eeccc49140399f4085a950a61c0ce7e279de6a3e` |
