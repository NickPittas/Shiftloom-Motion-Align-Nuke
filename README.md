# Shiftloom Motion Align for Nuke and After Effects

## Current downloads

[Download the latest release](https://github.com/NickPittas/Shiftloom-Motion-Align-Nuke/releases/latest)

| Host | Download | Source | Install guide |
| --- | --- | --- | --- |
| Nuke 17.1 · Linux x86-64 | [`ShiftloomMotionAlign-Nuke17.1-Linux-x86_64-c7cc2a6f-r2.zip`](https://github.com/NickPittas/Shiftloom-Motion-Align-Nuke/raw/refs/heads/main/downloads/ShiftloomMotionAlign-Nuke17.1-Linux-x86_64-c7cc2a6f-r2.zip) | top-level `engine/`, `nuke/`, `cmake/`, `CMakeLists.txt` (Shiftloom `c7cc2a6f`) | [docs/INSTALL.md](docs/INSTALL.md) |
| Nuke 17.1v2 · Windows x64 | [ShiftloomMotionAlign-Nuke17.1v2-win-x64-c7cc2a6f.zip](https://github.com/NickPittas/Shiftloom-Motion-Align-Nuke/raw/refs/heads/main/downloads/ShiftloomMotionAlign-Nuke17.1v2-win-x64-c7cc2a6f.zip) | top-level source (`c7cc2a6f`) | [Windows Nuke guide](docs/INSTALL-Nuke-Windows.md) |
| After Effects 26.5 · Windows x64 | [`ShiftloomMotionAlign-AE26.5-Windows-x64-b6722596.zip`](https://github.com/NickPittas/Shiftloom-Motion-Align-Nuke/raw/refs/heads/main/downloads/ShiftloomMotionAlign-AE26.5-Windows-x64-b6722596.zip) | [`after_effects_b6722596/`](after_effects_b6722596) or the exact archive [`ShiftloomMotionAlign-AE26.5-build-source-b6722596.zip`](https://github.com/NickPittas/Shiftloom-Motion-Align-Nuke/raw/refs/heads/main/downloads/ShiftloomMotionAlign-AE26.5-build-source-b6722596.zip) (Shiftloom `892bb80f`, adapter `b6722596`) | [docs/INSTALL-AE.md](docs/INSTALL-AE.md) |

Older packages remain in `downloads/` for history (Nuke `136c57f4`, After Effects `c52d2090`). Use the package for your host and OS above.

## Nuke 17.1

Connect the original footage to **Target** (input 0) and the generated footage to **Source** (input 1). To guide timing, connect an animated Roto drawn on the Target timeline to the optional **Match mask** (input 2). Controls on the node, as shipped in `nuke/Plugin.cpp`: **Status** (read-only), **Analyze**, **Abort** and **Detect cuts** (default off, for the next Analyze). Leave Detect cuts off for a single shot. **Analyze** opens Nuke’s Render panel. Set the full Target range and confirm. **Abort** requests cancellation. Run Analyze again after changing the guide.

A confident match outputs the entire selected Source frame, including alpha. When a pose is missing, Motion Align makes a best-effort repair and lists approximate, filled, and held frame ranges in **Status**.

**Keep whole Source frames** is an After Effects control. In Nuke, connect **Match mask** in the Node Graph. To check a Linux update, create a fresh node and verify the loaded module’s path and checksum using [docs/INSTALL.md](docs/INSTALL.md).

The Windows module was built against Nuke 17.1v2 and verified offline. A Windows host-load check is pending. In terminal Nuke 17.1v1 on Linux, the cut-enabled reference run reproduced all 747 frame decisions and took 117.1 seconds to analyze.

## After Effects 26.5 on Windows

Apply **Shiftloom Motion Align** to the original footage layer (Target) and select the generated footage in the effect's **Source** control, then press **Analyze**. Each layer keeps its own frame rate and frame range.

- **Detect cuts** (default off): infer shot boundaries; off treats each layer as one shot.
- **Keep whole Source frames** (default off): every Target frame becomes a clean whole Source frame, with no warp or blend.
- Analyze outcomes are logged to `%APPDATA%\Shiftloom\logs\motion-align-ae.log`.
- The working-space profile must use Rec.709/sRGB primaries and a supported transfer curve (linear, sRGB, BT.709 or gamma 2.4).

Evidence limits: the binary is the one compiled and installed on the build machine (checksum below). This release claims no completed interactive After Effects verification of its progress dialog, Cancel, Whole frames or Detect cuts, nor of a mixed-rate render.

## Source layout

The two hosts were built from different revisions of the shared engine, so the trees are kept apart:

- **Top-level source** (`engine/`, `nuke/`, `cli/`, `cmake/`, `CMakeLists.txt`) is the Nuke source and maps to Shiftloom `c7cc2a6f9c20cdf3a122f97ce95381d36c1bd894`. It does not build the current After Effects plug-in.
- **`after_effects_b6722596/`** is the exact extracted build source of the current After Effects plug-in (Shiftloom `892bb80f`, adapter `b6722596`), with its own engine copy. Its bundled Nuke adapter predates Detect cuts and Match mask. Build Nuke from the top-level source. To rebuild the current AE binary use this tree or the exact archive, not the top-level files. `SOURCE-SHA256.txt` lists every file's hash.
- **`after_effects/`** at the top level is an older snapshot, superseded; see its README.

Building from source requires OpenCV 4.12.0 and the SDK for the selected host.

## Checksums

| File | SHA-256 |
| --- | --- |
| Nuke zip `ShiftloomMotionAlign-Nuke17.1-Linux-x86_64-c7cc2a6f-r2.zip` | `3641efaa3daf79dee7853dc48ce11119513ce4e4a83a9a3ba1407465271d9203` |
| Nuke `ShiftloomMotionAlignNuke17_1.so` | `1465d78aad3bffd510f4fa591a7630913956bac83f3a2569b02e62f93c1a4e11` |
| Windows Nuke ZIP | `d5200b409a0bcc4c46947bab3583aa3e0050a076245623daa05c6efa06d57cf5` |
| Windows Nuke DLL | `e8f7078f9a72efb9ccf71a90c6178e3f84e3595588b340009c05f58b0568ab12` |
| AE zip `ShiftloomMotionAlign-AE26.5-Windows-x64-b6722596.zip` | `ab2104e8a87dd9852da7002d6e5f6f6f0f3ccaa6e709f2ed8d9d238bef53289c` |
| AE `ShiftloomMotionAlignAE.aex` (2,258,432 bytes) | `8102dbf342f6f6d6bf36ee13b1b4b8c91b5701e5d05c4c6b6307cf60e43a49d1` |
| AE build source `ShiftloomMotionAlign-AE26.5-build-source-b6722596.zip` | `bfafdd364cf5e94b3629227f4e2a663b8bd79737234f267f1fcb4c34924b0dd2` |

The binary packages include their third-party notices under `licenses/`.
