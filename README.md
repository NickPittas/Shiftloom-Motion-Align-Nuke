# Shiftloom Motion Align for Nuke

A native two-input node that aligns generated Source footage to the original Target timeline. Analyze finds matching frames and repairs flagged frames using Source pixels. A normal Nuke Write renders the result.

**[Download the Linux x86-64 plug-in for Nuke 17.1](https://github.com/NickPittas/Shiftloom-Motion-Align-Nuke/raw/refs/heads/main/downloads/ShiftloomMotionAlign-Nuke17.1-Linux-x86_64-136c57f4.zip)** · **[Installation guide](docs/INSTALL.md)**

The guide covers extraction, startup registration in `init.py`, adding **Shiftloom → Motion Align** to the Nodes menu in `menu.py`, and finding the node with Tab search.

Verified in Nuke 17.1v1 on Linux, using conventional Nuke linear color management and directly connected non-raw Reads. On the 747-frame reference clip, Analyze took 116.89 seconds. Your timing will depend on the machine, footage, and graph.

## Source and package

The repository includes the Nuke adapter, its shared C++ engine, the companion CLI, and CMake configuration. The source matches the verified Shiftloom revision `136c57f489816c26afb6d6666910552da1c1465f`. Building the Nuke target requires the Nuke 17.1 NDK and OpenCV 4.12.0. The ready-to-install ZIP includes the three private OpenCV runtime libraries and their license notices.

ZIP SHA-256: `9fd97f8de6eeb2dbd410088c7fa0d25680a58308c4cd853e16316c78acb4e2af`.
