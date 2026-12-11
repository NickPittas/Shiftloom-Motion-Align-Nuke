# Shiftloom Motion Align for Nuke 17.1v2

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
