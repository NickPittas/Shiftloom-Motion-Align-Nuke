# Install Shiftloom Motion Align for After Effects on Windows

Download **ShiftloomMotionAlign-AE26.5-Windows-x64-c52d2090.zip** from the repository’s `downloads` folder. This package contains the native 64-bit Windows effect for After Effects 26.5.

## Install or update

1. Save your project. After any active renders finish, quit After Effects and close its render processes.
2. Extract the ZIP. Copy `ShiftloomMotionAlignAE.aex` into your After Effects installation’s `Support Files\Plug-ins` folder. For After Effects 2026 the usual location is `C:\Program Files\Adobe\Adobe After Effects 2026\Support Files\Plug-ins`. Windows may ask for administrator approval.
3. If an earlier copy is installed, move it outside the plug-in folder as a backup before copying the new file. Keep a single installed copy so AE loads the intended build.
4. Open After Effects and look under **Effect → Shiftloom → Shiftloom Motion Align**.

To check the installed file in PowerShell, run the following command and compare the result with the SHA-256 below.

```powershell
Get-FileHash 'C:\Program Files\Adobe\Adobe After Effects 2026\Support Files\Plug-ins\ShiftloomMotionAlignAE.aex' -Algorithm SHA256
```

**Plug-in SHA-256** `2059aff2963288317afeaf4a3e2b533e031af255b64f71cf77470218b593e0e6`

## Align two clips

1. Put both clips in the composition. Apply the effect to the **original footage layer**. This layer is the **Target** and supplies the output timing.
2. In Effect Controls, set **Source** to the **generated footage layer** and use the **Source** stage of the layer picker. Leave each clip at its own rate. A 24 fps Source and a 25 fps Target can have different frame counts and trims.
3. Set the composition preview to **Full** and press **Analyze**. Until an analysis is available the effect produces an empty preview. After a successful analysis, the effect renders pixels from the selected Source donors on the Target timeline.

The progress dialog is designed to show the current stage and a cumulative work bar with **Cancel**. The fraction measures work completed. A single host frame read can delay the next update or cancellation. Analyze outcomes appear in the effect’s **Status** control.

## Verification

This Windows x64 build was compiled against the Adobe 27.0 SDK and installed for After Effects 26.5. The installed binary’s checksum was verified. The shared solver reproduced all 747 Target decisions from the reference run. An interactive check of the progress dialog and Cancel button and a full mixed-rate render in AE 26.5 remain outstanding.
