# Install Shiftloom Motion Align for After Effects on Windows

Package: **ShiftloomMotionAlign-AE26.5-Windows-x64-b6722596.zip** (native 64-bit Windows effect for After Effects 26.5; Shiftloom revision `892bb80f`, adapter `b6722596`).

## Install or update

1. Save your project. After any active renders finish, quit After Effects and close its render processes.
2. Extract the ZIP. Copy `ShiftloomMotionAlignAE.aex` into your After Effects installation's `Support Files\Plug-ins` folder. For After Effects 2026 the usual location is `C:\Program Files\Adobe\Adobe After Effects 2026\Support Files\Plug-ins`. Windows may ask for administrator approval.
3. If an earlier copy is installed, such as a `c52d2090` build, move it outside the plug-in folder as a backup before copying the new file. Keep a single installed copy so After Effects loads the intended build.
4. Open After Effects and look under **Effect → Shiftloom → Shiftloom Motion Align**. Existing instances retain their saved alignment until you press **Analyze** again.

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

Changing Source or either checkbox after a successful analysis sets Status to *Settings changed: Analyze again*. Press **Analyze** to apply the new settings.

## Colour

Analyze accepts RGB matrix profiles with Rec.709/sRGB primaries and matching linear, sRGB, BT.709 or gamma 2.4 transfer curves in all three channels. If the profile falls outside the supported ranges, the log gives the reason.

## Log file

After success, the log records the settings and a frame-by-frame list of Source choices. A refusal records the settings and reason. Cancellation and failure record the reason. The log lives at `%APPDATA%\Shiftloom\logs\motion-align-ae.log`. The file rolls to `motion-align-ae.old.log` above 1 MiB. Logging is best effort and silent; if the file cannot be written, nothing is shown.

## Evidence and limits

This Windows x64 build used the Adobe 27.0 SDK. The packaged effect matches the installed build by SHA-256. Interactive verification of whole-frame timing on the glove shot is pending. The repository README links the exact build source.
