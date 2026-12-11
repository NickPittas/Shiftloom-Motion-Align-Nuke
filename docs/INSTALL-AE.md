# Install Shiftloom Motion Align for After Effects on Windows

Package: **ShiftloomMotionAlign-AE26.5-Windows-x64-b6722596.zip** (native 64-bit Windows effect for After Effects 26.5; Shiftloom revision `892bb80f`, adapter `b6722596`). It is not for macOS or other Nuke or After Effects versions.

## Install or update

1. Save your project. After any active renders finish, quit After Effects and close its render processes.
2. Extract the ZIP. Copy `ShiftloomMotionAlignAE.aex` into your After Effects installation's `Support Files\Plug-ins` folder. For After Effects 2026 the usual location is `C:\Program Files\Adobe\Adobe After Effects 2026\Support Files\Plug-ins`. Windows may ask for administrator approval.
3. If an earlier copy is installed, such as a `c52d2090` build, move it outside the plug-in folder as a backup before copying the new file. Keep a single installed copy so After Effects loads the intended build.
4. Open After Effects and look under **Effect → Shiftloom → Shiftloom Motion Align**. Apply it as a new effect; do not rely on an instance saved with an earlier build.

To check the installed file in PowerShell, run the following command and compare the result with the SHA-256 below.

```powershell
Get-FileHash 'C:\Program Files\Adobe\Adobe After Effects 2026\Support Files\Plug-ins\ShiftloomMotionAlignAE.aex' -Algorithm SHA256
```

**Plug-in SHA-256** `8102dbf342f6f6d6bf36ee13b1b4b8c91b5701e5d05c4c6b6307cf60e43a49d1` (2,258,432 bytes)

## Align two clips

1. Put both clips in the composition. Apply the effect to the **original footage layer**. This layer is the **Target** and supplies the output timing.
2. In Effect Controls, set **Source** to the **generated footage layer** and use the **Source** stage of the layer picker. Leave each clip at its own rate. A 24 fps Source and a 25 fps Target can have different frame counts and trims.
3. Set the composition preview to **Full** and press **Analyze**. Until an analysis is available the effect produces an empty preview. After a successful analysis, the effect renders pixels from the selected Source donors on the Target timeline.

## Controls

| Control | Meaning |
| --- | --- |
| **Source** | The generated footage layer (stage must stay *Source*). |
| **Analyze** | Runs the alignment, with a cancellable progress dialog. |
| **Status** | Read-only: Not analyzed, Analyzed, Refused (see log file), Analyze cancelled, Settings changed: Analyze again, or Analyzed: some frames uncertain (see log). |
| **Detect cuts** (default off) | Off analyzes Target and Source each as one continuous shot. On infers shot boundaries first. Used only by the next Analyze. |
| **Keep whole Source frames** (default off) | On makes every Target frame a clean whole Source frame, with no warp or blend. Used only by the next Analyze. |

Changing either checkbox after an analysis sets Status to *Settings changed: Analyze again*; press **Analyze** again. There is no Match mask in the After Effects build.

## Colour

The comp's working-space ICC profile must have an exactly linear, sRGB, BT.709 or Rec.709 gamma 2.4 transfer curve. Any other transfer curve, including a different plain gamma, makes Analyze refuse and write the reason to the log. No gamma approximation is attempted.

## Log file

Each Analyze outcome (Analyzed, Refused, Cancelled, Failed), its settings and a per-frame summary are written to `%APPDATA%\Shiftloom\logs\motion-align-ae.log`. The file rolls to `motion-align-ae.old.log` above 1 MiB. Logging is best effort and silent; if the file cannot be written, nothing is shown.

## Evidence and limits

This Windows x64 build was compiled against the Adobe 27.0 SDK. The package's `ShiftloomMotionAlignAE.aex` has the checksum above, which matches the copy installed for After Effects 26.5 on the build machine. The build's source is published beside it (see the repository README). This package makes no claim of completed interactive After Effects verification of the progress dialog, Cancel, Whole frames, Detect cuts or a full mixed-rate render. Windows only; there is no Nuke build in this package.
