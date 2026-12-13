# Shiftloom Motion Align for Nuke and After Effects

## Prerelease: Nuke 17.1 OFX builds (dev 4429407)

> **Warning — Linux dev 4429407: do not install this Linux build.** After a checksum-verified installation of `Shiftloom-Nuke-17.1-Linux-x86-64-dev-4429407.zip`, neither OFX node appeared in Tab search in a live Linux Nuke 17.1 session. Recorded environment: the user's Linux host carries OpenCV `.501` in ldconfig; the build container carried `.412`. The Linux Nuke 17.1v1 cache recorded both binaries without plugin descriptors, and neither node appeared in Tab. The exact loader diagnosis was not logged; no fix and no working Linux install are claimed. Do not work around it by aliasing `.501` or `.412` libraries, populating `/opt/ma-opencv/lib64`, or making any other system changes. The Windows package is separate: this evidence does not change it, and it remains unverified in a Nuke window. The Linux install commands in [docs/INSTALL.md](docs/INSTALL.md) are reference only, for a future corrected package, and loading is not guaranteed.

A prerelease development build ships the two Nuke plug-ins as OpenFX bundles — **Shiftloom Frame Repair** and **Shiftloom Motion Align** — for Nuke 17.1 on Linux x86-64 and Windows x64. These builds were compiled and packaged from source. The live Linux Nuke 17.1 session recorded above showed neither node loaded; no successful load is verified in a Nuke window on any platform yet.

- Release: [nuke-ofx-17.1-dev-4429407](https://github.com/NickPittas/Shiftloom-Motion-Align-Nuke/releases/tag/nuke-ofx-17.1-dev-4429407)
- `Shiftloom-Nuke-17.1-Linux-x86-64-dev-4429407.zip` — SHA-256 `2f0044e7a63d2d1dc499f90630a3dfa38f323bad194be17f53e1afe5e830381b`
- `Shiftloom-Nuke-17.1-Win64-dev-4429407.zip` — SHA-256 `961434045cab0e41da3860cc406d69e2810da1a4eeb0332504af1c85d069d51b`
- Each ZIP contains `ShiftloomFrameRepair.ofx.bundle/`, `ShiftloomMotionAlign.ofx.bundle/` and `SHA256SUMS` at its root.

Install guides: [Linux](docs/INSTALL.md) · [Windows](docs/INSTALL-Nuke-Windows.md). The earlier native-module packages stay documented in the same guides under clearly marked legacy sections.

## Current downloads

[Latest release](https://github.com/NickPittas/Shiftloom-Motion-Align-Nuke/releases/latest). Each file below is also kept in this repository's `downloads/` folder.

| Host | Latest download | Repository copy | Source | Install guide |
| --- | --- | --- | --- | --- |
| Nuke 17.1 · Linux x86-64 | [`ShiftloomMotionAlign-Nuke17.1-Linux-x86_64-9b8b944d.zip`](https://github.com/NickPittas/Shiftloom-Motion-Align-Nuke/releases/latest/download/ShiftloomMotionAlign-Nuke17.1-Linux-x86_64-9b8b944d.zip) | [`downloads/`](downloads/ShiftloomMotionAlign-Nuke17.1-Linux-x86_64-9b8b944d.zip) | [`nuke-9b8b944d-source.zip`](https://github.com/NickPittas/Shiftloom-Motion-Align-Nuke/releases/latest/download/nuke-9b8b944d-source.zip) or the top-level source | [docs/INSTALL.md](docs/INSTALL.md) |
| Nuke 17.1v2 · Windows x64 | [`ShiftloomMotionAlign-Nuke17.1v2-win-x64-9b8b944d.zip`](https://github.com/NickPittas/Shiftloom-Motion-Align-Nuke/releases/latest/download/ShiftloomMotionAlign-Nuke17.1v2-win-x64-9b8b944d.zip) | [`downloads/`](downloads/ShiftloomMotionAlign-Nuke17.1v2-win-x64-9b8b944d.zip) | same as Linux | [docs/INSTALL-Nuke-Windows.md](docs/INSTALL-Nuke-Windows.md) |
| After Effects 26.5 · Windows x64 | [`ShiftloomMotionAlign-AE26.5-Windows-x64-b6722596.zip`](https://github.com/NickPittas/Shiftloom-Motion-Align-Nuke/releases/latest/download/ShiftloomMotionAlign-AE26.5-Windows-x64-b6722596.zip) | [`downloads/`](downloads/ShiftloomMotionAlign-AE26.5-Windows-x64-b6722596.zip) | [`ShiftloomMotionAlign-AE26.5-build-source-b6722596.zip`](https://github.com/NickPittas/Shiftloom-Motion-Align-Nuke/releases/latest/download/ShiftloomMotionAlign-AE26.5-build-source-b6722596.zip) or [`after_effects_b6722596/`](after_effects_b6722596) | [docs/INSTALL-AE.md](docs/INSTALL-AE.md) |

Older packages remain in `downloads/` for history (Nuke `c7cc2a6f` for Linux and Windows, Nuke `136c57f4`, After Effects `c52d2090`). Use the package for your host and OS above.

## Nuke 17.1

This section documents the native-module package `9b8b944d` (Linux `.so`, Windows `.dll`), not the prerelease OFX builds above. The verification evidence below is historical, for that legacy package only.

Connect the original footage to **Target** (input 0) and the generated footage to **Source** (input 1). To guide timing, connect an animated Roto drawn on the Target timeline to the optional **Match mask** (input 2). Controls on the node, as shipped in `nuke/Plugin.cpp`: **Status** (read-only), **Analyze**, **Abort**, **Detect cuts** (default off, for the next Analyze) and **Keep whole Source frames** (below). Leave Detect cuts off for a single shot. **Analyze** opens Nuke’s Render panel. Set the full Target range and confirm. **Abort** requests cancellation. Run Analyze again after changing the guide.

A confident match outputs the entire selected Source frame, including alpha. When a pose is missing, Motion Align makes a best-effort repair and lists approximate, filled, and held frame ranges in **Status**.

**Keep whole Source frames** (default off, directly below **Detect cuts**): turn it on and press **Analyze** to give every Target frame one complete, unaltered Source frame, with no warp and no blend. It takes effect on the next Analyze; an existing result is not changed. Uncertain frames are still listed in **Status**, and when timing is uncertain a Source frame can repeat or be skipped.

After an update on Linux, move the old `~/.nuke/ShiftloomMotionAlign` folder away first (`unzip -n` does not overwrite, so a leftover old copy keeps loading), then create a fresh node and verify the loaded module's path and checksum using [docs/INSTALL.md](docs/INSTALL.md).

**Evidence.** Linux Nuke 17.1v1, 64-frame shot, Match mask connected, Detect cuts off: 64 Direct frames, no warps and no blends. Nine frames were compared across the full raster, RGBA, against their selected Source frames and matched exactly; the other frames were not pixel-compared. Reopening the graph preserved the analysis and reproduced both sampled frames. With Detect cuts on, the clips gave four Target shots and one Source shot; Analyze refused the unequal pairing and kept the earlier result.

**Windows Nuke 17.1v2:** configured, built and checked as a binary only (x64 DLL, `DDImage.dll` import, control names present). It has not been loaded in Windows Nuke yet.

**Still open:** a positive whole-frame match across a real multi-shot edit; the checkbox and the reopened Status seen in a Nuke window; cancelling during a whole-frame solve; the first Windows Nuke load.

## After Effects 26.5 on Windows

Apply **Shiftloom Motion Align** to the original footage layer (Target) and select the generated footage in the effect's **Source** control, then press **Analyze**. Each layer keeps its own frame rate and frame range.

- **Detect cuts** (default off): infer shot boundaries; off treats each layer as one shot.
- **Keep whole Source frames** (default off): every Target frame becomes a clean whole Source frame, with no warp or blend.
- Analyze outcomes are logged to `%APPDATA%\Shiftloom\logs\motion-align-ae.log`.
- The working-space profile must use Rec.709/sRGB primaries and a supported transfer curve (linear, sRGB, BT.709 or gamma 2.4).

Evidence limits: the binary is the one compiled and installed on the build machine (checksum below). This release claims no completed interactive After Effects verification of its progress dialog, Cancel, Whole frames or Detect cuts, nor of a mixed-rate render.

## Source layout

The two hosts were built from different revisions of the shared engine, so the trees are kept apart:

- **Top-level source** (`engine/`, `nuke/`, `cli/`, `cmake/`, `CMakeLists.txt`) is the current Nuke source, identical to `nuke-9b8b944d-source.zip`: Shiftloom `c7cc2a6f9c20cdf3a122f97ce95381d36c1bd894`, plus `engine/FastSolve.cpp` and `engine/FastSolve.h` from `b6722596`, plus `nuke/Plugin.cpp` from `9b8b944d`. It does not build the current After Effects plug-in.
- **`after_effects_b6722596/`** is the exact extracted build source of the current After Effects plug-in (Shiftloom `892bb80f`, adapter `b6722596`), with its own engine copy. Its bundled Nuke adapter predates Detect cuts and Match mask. Build Nuke from the top-level source. To rebuild the current AE binary use this tree or the exact archive, not the top-level files. `SOURCE-SHA256.txt` lists every file's hash.
- **`after_effects/`** at the top level is an older snapshot, superseded; see its README.

Building from source requires OpenCV 4.12.0 and the SDK for the selected host.

## Checksums

| File | SHA-256 |
| --- | --- |
| Nuke Linux zip `ShiftloomMotionAlign-Nuke17.1-Linux-x86_64-9b8b944d.zip` | `30a2e885077bebe0fe32e39da57f0aeb557d8fe3d68247f621a3fbf7f9b23957` |
| Nuke Linux `ShiftloomMotionAlignNuke17_1.so` | `d47517bd7e0ca43c9578e983f7f9016ccce2577bbab5983407b98d438466249d` |
| Nuke Windows zip `ShiftloomMotionAlign-Nuke17.1v2-win-x64-9b8b944d.zip` | `264e51e19dbc053e29aa3e1f598aa512238315fa9d373dcfc64ca098eef44379` |
| Nuke Windows `ShiftloomMotionAlignNuke17_1.dll` | `55ab4b2247de094df310544a53dc1a08227cbb4a4dcc4a957da62fba37983fac` |
| Nuke source `nuke-9b8b944d-source.zip` | `abb522110b79d1589342b9bb77096cdc715da4630180b28ea833cba10586da08` |
| AE zip `ShiftloomMotionAlign-AE26.5-Windows-x64-b6722596.zip` | `ab2104e8a87dd9852da7002d6e5f6f6f0f3ccaa6e709f2ed8d9d238bef53289c` |
| AE `ShiftloomMotionAlignAE.aex` (2,258,432 bytes) | `8102dbf342f6f6d6bf36ee13b1b4b8c91b5701e5d05c4c6b6307cf60e43a49d1` |
| AE build source `ShiftloomMotionAlign-AE26.5-build-source-b6722596.zip` | `bfafdd364cf5e94b3629227f4e2a663b8bd79737234f267f1fcb4c34924b0dd2` |

The binary packages include their third-party notices under `licenses/`.

### Prerelease 4429407

| File | SHA-256 |
| --- | --- |
| Nuke Linux OFX zip `Shiftloom-Nuke-17.1-Linux-x86-64-dev-4429407.zip` | `2f0044e7a63d2d1dc499f90630a3dfa38f323bad194be17f53e1afe5e830381b` |
| Nuke Windows OFX zip `Shiftloom-Nuke-17.1-Win64-dev-4429407.zip` | `961434045cab0e41da3860cc406d69e2810da1a4eeb0332504af1c85d069d51b` |
