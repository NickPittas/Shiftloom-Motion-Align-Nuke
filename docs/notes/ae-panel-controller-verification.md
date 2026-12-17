# AE panel controller: T19 in-app verification (Kamino-3, 2026-12-17)

Build/install T18: HEAD 8026a04, build.ps1 exit 0 (12 s, 3 existing C4244 warnings RetimeAE.inl:104-106), aeinst-run.ps1 all match=True incl. index.html and panel.css. Review: r1 FAIL (3) -> fixed 569062d; r2 FAIL (1 text) -> fixed 8026a04, not re-reviewed (review loop closed).

Two desktop-tester rounds (Haiku, windows-mcp + aftereffectsmcp), sample-copy.aep, never saved. Screenshots on Kamino-3 under C:\Users\Nick\AppData\Local\Temp\claude\8188897c9d0f8401\{96ab2a18-...,445cdc1c-...}\scratchpad\.

| Check | Result | Observed |
|---|---|---|
| V1 | PARTIAL | MA2+Retimer layer and MA2-only layer: panel fills in by itself (~5 s). Retimer-only, Frame Repair-only not run |
| V2 | PARTIAL | Read/Apply buttons absent; Detect cuts and Analysis changes reach Effect Controls (~3 s). Target not confirmed in EC (clipped); Custom Mask empty-layer message not exercised. Changing Analysis/Target in the panel starts a ~10 s analysis on its own |
| V4 | PASS | Render timing absent on Retimer and Frame Repair tabs; Analyse, Create Retimer, Reset to analysis, Storage present |
| V5 | PASS | GIMM-VFI Analyse: exactly one "Retimer (Shiftloom)" directly above MA2, enabled; MA2 disabled; Create Retimer and Reset to analysis keep exactly one |
| V6 | PARTIAL | Panel BiM-VFI -> own Retimer Interpolator 3; RIFE CUDA -> 1; FFmpeg unchanged; hand-added Retimer stayed 1 throughout. GIMM-VFI, RIFE CPU, Warp, Automatic and the Effect Controls Engine edit not run (EC popup clipped at screen bottom) |
| V12 | PASS (on MA2+Retimer layer) | Frame Repair and Retimer tabs stay selected and offer Add / Connect |
| V3, V7, V8, V9, V10, V11, V13 | NOT RUN | time box used up; testers lack a drag tool to widen panels |

## Round 3 (T19c)
- V3 PARTIAL PASS: hand-added Retimer alone shows on the Retimer tab, unchanged by reselect; panel Set frame key keyed it (viewer changed, no dialog); panel Interpolator picker set GIMM-VFI on it.
- V7 NOT VERIFIED: tester's typed Enter went to the timeline (undone); eye toggle not tested.
- V9: retimer-ae.log has 5 `host error 517` lines from the new build; diagnosed (docs/notes/ae-retimer-517-debug.md, 7f2a4e4) as PF_Interrupt_CANCEL = AE cancelling a render during edits/scrubbing, no user-visible effect, no dialog seen. Logging of cancels removed in 0c0cdeb (not built yet).
- V10, V11, V13 NOT RUN (time box). aftereffectsmcp did not see the opened sample project in this round.

## Round 4 (T19d, 2026-12-17)

- Setup: AE had restarted after a crash ("Crash Repair Options", Continue). sample-copy.aep opened, unsaved.
- AE main window did not repaint its panels (Timeline and Effect Controls not visible). Tester switched Window > Workspace > Standard; no change. Bridge Auto-run found unchecked, later calls failed with "bridge unavailable (Auto-run is disabled)".
- V7, V11, V13, V10: BLOCKED (no Timeline/Effect Controls).
- V9: retimer-ae.log tail is all `render checkout_layer_pixels failed: param id 1 host error 517`, plus `host error 1` lines at 16:27:18-16:27:36Z (mode=2, frame 1, fps 24), latest 517 at 16:37:10Z. Build is still pre-0c0cdeb. `host error 1` is not a cancel and is not explained yet.
- End state: nothing running, AE open with sample-copy.aep, unsaved.

## Round 5 (T19e, 2026-12-17, user connected remotely so the display draws)

- AE exited (Ctrl+Q) and relaunched; panels drew. sample-copy.aep, never saved.
- V7: PASS. Hand-added Retimer: Source frame 0→12, Interpolator RIFE→GIMM-VFI (2), stopwatch key, eye off/on; MA2 Engine RIFE CUDA↔GIMM-VFI on an MA2 duplicate. Panel followed each within a few seconds, no button.
- V11: PARTIAL PASS. MA2 enabled + hand-added Retimer, Analyse (GIMM-VFI) 0→50→60→62→88→done ("Custom Mask: empty on 13 frames; General used there."). Result: exactly one "Retimer (Shiftloom)" above MA2 (50 keys), MA2 disabled, hand-added "Shiftloom Retimer" kept name, eye, Interpolator (RIFE). Not observed: panel Retimer tab before Analyse, and select-away-and-back.
- V13: PASS. Panel picker set own Retimer to BiM-VFI (3); hand-added stayed RIFE (1).
- V10: PARTIAL. During post-Analyse playback the panel showed "Interpolating frame 32.75 · GIMM-VFI" and "40.50"; a single ruler jump to frame 45 showed only "Ready" in captures 3 s apart (frame likely finished between captures).
- V9: 4 lines `host error 517` this round (cancels, pre-0c0cdeb build); no `host error 1`; no error dialogs.
- Tester notes: Tab did not commit a typed value in Effect Controls, Enter did. MCP Chat panel ended docked in the viewer group, Shiftloom panel floating.
- End: nothing running, status idle, project closed (Don't Save), AE open.
