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
- Click **Analyze**, confirm the intended Target frame range in Nuke's panel, and read the **Status** field for the result. Run Analyze again after changing the inputs or analysis options.

The node’s **Abort** button requests cancellation and preserves the previous completed analysis.

## Package records

`MANIFEST.json` identifies the source commit, binary, and direct imports. `SHA256SUMS.txt` covers every other ZIP member. This build has compile, link, and static binary verification. Host verification of this DLL is pending.

OpenCV 4.12.0 is licensed under Apache License 2.0. The package includes the OpenCV license and the license for its bundled zlib 1.3.1, copyright 1995-2024 Jean-loup Gailly and Mark Adler.
