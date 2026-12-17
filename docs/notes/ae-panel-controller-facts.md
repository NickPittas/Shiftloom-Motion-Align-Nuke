# AE panel controller: T1 facts (Kamino-3, 2026-12-17)

Recorded by the orchestrator from the T1 desktop tester's report (Haiku, aftereffectsmcp + windows-mcp). Observations only. Project: `D:\ShiftloomBuild\r4-test\t20-ae\sample-copy.aep`, closed with Don't Save. No plug-in or repo file changed.

Limit: the aftereffectsmcp bridge has no arbitrary ExtendScript, only fixed operations.

## (a) `app.project.revision` on effect edits: BLOCKED
Not readable through the bridge; the mouse-edit sequences were not run. Proxy only: `project/get` `dirty` false after open, true after one layer duplicate. Consequence for T7: revision behaviour is UNKNOWN, so T7 takes the stamp/signature route (the branch the plan uses when revision does not change).

## (b) Hand-applied Retimer from the Effect menu: DONE
On a duplicate of layer `T20 Run 10 Base` (Motion Align 2 at index 2), Effect menu apply landed BELOW Motion Align 2 (index 3). Default instance name `Shiftloom RIFE Retimer 2`, matchName `Shiftloom RIFE Retimer`. A second apply landed at index 4, name `Shiftloom RIFE Retimer 3`. Fresh instances: Mode 1, Source frame 0, Interpolator 1.

## (c) Script rename `RIFE Retimer (Shiftloom)` persisting through moveTo / Undo / Redo: NOT PERFORMED
Needs arbitrary ExtendScript. UNVERIFIED; checked in T19 through the built panel.

## (d) Property indices
- Retimer: numProperties 9; indices 1-8 valued (Mode, Speed, Source frame, Source fps, Good frame before, Good frame after, Interpolation %, Interpolator); 9 = Compositing Options group. Matches plan.
- Motion Align 2: numProperties 46. Indices WITHOUT a value: 2 (Analyse), 12 (Shiftloom result), 13 (Retime), 14 (Reset to analysis), 15 (Storage), 20 (Manual matches), 45 (unnamed); 46 = group. All other indices (1, 3-11, 16-19, 21-44) carry values. The plan's D3 list `1,5,6,7,8,9,10,11,16,17,18,19` is NOT the full valued set (3, 4, 21-44 also valued). `propertyValueType` not exposed by the bridge (it reports 6212 for 1-45, 6213 for 46).
- Frame Repair: NOT READ (no instance on the checked layers).

## (e) Build and install scripts
- `D:\ShiftloomBuild\fix89\build.ps1` builds ShiftloomFrameRepairAE, ShiftloomMotionAlign2AE, ShiftloomControls, ShiftloomRetimeAE (Retimer included). Exits 3 if cmake/msbuild/cl/link already run.
- `D:\ShiftloomBuild\aeinst-run.ps1` copies nothing itself; it calls `D:\ShiftloomBuild\ma-ae-src-bc64ee17\scripts\windows\install-ae.ps1`.
- `install-ae.ps1` copies the four .aex to `C:\Program Files\Adobe\Adobe After Effects 2026\Support Files\Plug-ins\Shiftloom`; `after_effects\cep\host\bridge.jsx` and `after_effects\cep\panel.js` to both CEP folders (`C:\Program Files (x86)\Common Files\Adobe\CEP\extensions\com.shiftloom.ae`, `%APPDATA%\Adobe\CEP\extensions\com.shiftloom.ae`); rife_worker.py / vfi_worker.py to tools folders if present. `index.html` and `panel.css` are NOT copied. Line 15 refuses with "AE RUNNING - not installed" (exit 1) while AfterFX runs; aeinst-run.ps1 has no own check.
