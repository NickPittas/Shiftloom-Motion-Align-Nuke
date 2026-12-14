# Shiftloom Motion Align & Frame Repair

**Motion Align** retimes generated footage to match the movement in an original shot. The generated clip is the Source. The original is the Target.

**Frame Repair** finds repeated frames and rebuilds selected frames from surrounding footage. Review the selection before generating to keep intentional holds.

## Nuke 17.1

The OpenFX builds are retired after reports of freezes and repeated errors during playback. Avoid using them in working projects. The native Nuke SDK replacement is in development. There is no verified replacement installer yet.

If you installed an earlier version, follow the removal guide for [Linux](docs/INSTALL.md) or [Windows](docs/INSTALL-Nuke-Windows.md). Keep your original scripts and saved results.

## After Effects on Windows

The current development builds of Motion Align 2 and Frame Repair still need verification inside After Effects. The [earlier Motion Align guide](docs/INSTALL-AE.md) covers the original single effect.

## Releases

Published packages belong in **Releases**. Check the host, platform and version there before installing. Older OpenFX packages are affected by the warning above.
