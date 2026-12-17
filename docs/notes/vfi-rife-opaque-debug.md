# Debug: AE Analyse still refuses "RIFE needs opaque Source frames" after the alpha tolerance (HEAD 2c58efe)

Static debugging only: code, the Kamino-3 plugin log, and one read-only copy of `D:\ShiftloomBuild\r4-test\t20-ae\sample-copy.aep` (copied to a scratch folder here, `strings` only). Nothing reproduced, built or written on Kamino-3; After Effects not touched. `R:\Shiftloom_PLuginsCache\results` is not visible from the ssh session ("path not found"), so no staged job was read.

## Verdict

**The refusal is real: at least one Source pixel of donor 0 or 1, as After Effects returned it, has alpha below 0.998. It is not rounding, so the 89fd375 tolerance cannot help. Why that frame carries alpha is NOT settleable from code or logs (confidence: low). But it does not need to be settled: RIFE does not use alpha, so the refusal itself is the defect (confidence: high).**

Three things the earlier note (`vfi-ae-check-debug.md`, failure 3) did not have:

1. **The earlier passing AE RIFE run never tested frames 0/1.** `debug-rife-duplicates.md` Q1: in that run 6 repeat rows were *locked* and only two rows used RIFE, `Between` on donors 26/27 (row 29) and 42/43 (row 47). The refusal for row 1 / pair 0/1 only exists now because the later fix unlocked flat runs (`spreadRepeats`, `engine/perf/Dispatch.cpp:121-176`, used at `:1671`), so row 1 became a `Between` of donors 0/1 and the first RIFE request. "It passed on shot 28 before" proves frames 26/27 and 42/43 were opaque in that session, nothing about 0/1 or the current project state.
2. **The log shows the exact order, and the refusal is on the very first request** (`motion-align-ae.log`, run 02:50:39Z):
   - 02:50:39-02:50:48: analysis reads Source 0-44.
   - 02:50:58-02:51:02: staging reads the donors 0,1,2,5,6,...,41 (identity pass).
   - 02:51:02 → 02:51:14.8: 12 s gap = `factory(...)` (`Sampling.cpp:182`) starting the worker. **It succeeded** (that is why GIMM/BiM now get this far).
   - 02:51:14.826 / 02:51:15.054: Source frames **0 and 1 read again** (the first request, `Sampling.cpp:187-205`), 02:51:15.622 `engine return status=2`.
   - So nothing else was ever tested in this run; every other pair is unknown, not "fine". The same message came at 02:31:36 (old strict check) and at 02:51:56 (tolerant check) with identical timing shape.
3. **The identity check passed**: `identity.verify` (`Sampling.cpp:201`) compares frames 0/1 with the pixels staged by the analysis. Those pixels are exactly what the analysis already saw; the alpha is not a second-read glitch.

## Q1. Which pixels feed "Source pair 0/1" (all in `after_effects_ma2/MotionAlign2AE.cpp`)

- Reader: `AeFrameReader::read`, `:1981-2086`. Source role = `AEGP_NewFromUpstreamOfEffect(g_pluginId, effect_)` (`:2011`): the Source layer's own render **after its masks and after every effect above Motion Align 2, before its transform and before any track matte**. Not the comp, no comp padding. Mask role and Target role use `AEGP_NewFromLayer` (`:2007`, `:2009`).
- Time: `AEGP_SetTime(options, qToTime(r.te[i]))` (`:2025`), layer time of native frame `i`; `te` from `captureTime` (`:1470-1473`, clamps up to the layer in-point) in `resolveRole` (`:1585-1620`). Downsample forced 1:1 (`:2028`), region of interest = null = whole layer (`:2031`), world depth = project depth (`:2027`, `:1960-1967`).
- **Out-of-range times cannot return an empty transparent buffer for Source**: `resolveRole` refuses a layer that starts before its source (`:1590`) or extends past it (`:1591`); `k0..kEnd` is built only inside `[inPt, inPt+dur)` (`:1594-1614`). The only synthesized transparent frame in this reader is for the Mask role outside the mask layer's span (`:1991-1999`), not Source.
- **A resize/downsample border or a buffer smaller than the layer is impossible here**: the world must equal the native item size (`:2045-2049`), else a different refusal ("reduced resolution or cropped regions are unsupported") is raised before `opaque()` is ever reached.
- Conversion: `worldToPicture` (`:1701-1740`): `alpha` is set to `Premultiplied` for every checkout (`:1710`); 8 bit `a/255.0f`, 16 bit `a/32768.0f`, 32 bit as is. A plain opaque H.264 layer gives exactly 1.0 in all three depths. Premultiplied RGB means RGB is already "over black".
- **The Source layer is not checked for masks or effects.** `requirePlainTarget` is called only for Target (`:2395`) and Mask (`:2444`); the "no masks/effects" test in `directMovie` (`:1396-1423`) runs only for Follow. So a mask, or an enabled effect above Motion Align 2 on the Source layer, is accepted by Analyse and its alpha reaches `opaque()`. The only allowed other effect is the paired `Shiftloom RIFE Retimer`, which Analyse switches off for the capture (`:2291-2326`, `:2454-2463`).
- Project facts from the saved `sample-copy.aep` (02:35, the project in use): colour profile "BT.709, 32f" so the project is 32 bit float; footage `fixtures\shot28-source-24.mp4` (H.264 "Narrow,YCC,8-bit", no alpha possible); the comp `T20 Run 10 Base` has the Motion Align 2 effect on its first layer, **no `Shiftloom RIFE Retimer` string, no `ADBE Mask` string anywhere** in the file. So the saved state has no retimer and no mask. The live AE session at 02:50 may differ from the 02:35 save: unknown.
- Candidate causes the code cannot separate (all need one measured value):
  1. a mask / enabled effect / retimer on the live Source layer (not in the saved .aep, so only if changed after 02:35);
  2. AE 32 bpc colour-managed render giving alpha a value outside 1.0 on the first frames (not seen on frames 26/27/42/43 in the earlier run);
  3. real partial alpha in the footage interpretation (should be impossible for an mp4).
  A refused frame gives the max alpha error only through a measurement; nothing in the log records it.

## Q2. Does RIFE/VFI need alpha? What is the smallest correct change?

- No. The worker protocol carries RGB only: request `17 + 24*pixels`, reply `9 + 12*pixels` (`framerepair/Rife.cpp:826-840`), and the donor check only looks at RGB finiteness/range (`Rife.cpp:826-832`). `SharedSampler::interpolate` returns RGB; `RifeSampler` documents "Only out.rgba's RGB, width and height are used" (`engine/perf/Sampling.h:40-41`). The ffmpeg draft sampler is the same.
- The check is therefore only a guard for the later line that forces the result alpha to 1 (`Sampling.cpp:242-244`: "Both proved donors are opaque, so the picture between them is too"). The refusal protects that assumption; it does not protect RIFE.
- Nuke comparison: the same engine check (`opaque()`, `Sampling.cpp:76-81`) runs for Nuke, but Nuke maps an RGB read to `Alpha::None` and only RGBA to `Premultiplied` (`nuke/MotionAlignNuke.cpp:880`, `nuke/RepairSource.cpp:70`). `opaque()` returns true at once for `Alpha::None`, so an RGB mp4 Read never reaches the pixel scan; Nuke only refuses if the Source has an alpha channel that is below 1. AE has no "no alpha" notion and always labels `Premultiplied` (`:1710`), so AE always takes the full scan, with no way to say "this layer has no alpha". That asymmetry is why a plain mp4 can hit this in AE and not in Nuke.
- **Smallest correct fix (`engine/perf/Sampling.cpp` only, `stageSamples`):**
  1. Remove the opaque refusal at `:226` for premultiplied/none pictures. Keep the geometry/alpha-kind equality check (`:222-225`). Keep a refusal only for `Alpha::Straight` with alpha below 1 (RIFE would blend un-premultiplied colour), message "RIFE needs premultiplied or opaque Source frames".
  2. Replace the "force alpha to 1" loop (`:243-244`) by a linear blend of the two donors' alpha at the same fraction: `alpha_out = a.alpha*(1-f) + b.alpha*f` per pixel (both donors have identical geometry, checked at `:222`). For opaque donors this is exactly 1.0 as before, so nothing changes for opaque footage; for real partial alpha the result carries a sensible alpha instead of a wrong 1. `opaque()` and the tolerance can then be deleted (or kept only for the Straight guard); correct the comment at `:242`.
  3. Slot digests/keys are computed after the loop (`:246-258`), so they stay consistent.
  Not recommended: "treat as opaque / ignore alpha" (silently turns real transparency into black) and "refuse only when fully empty" (still refuses ordinary partial alpha).
- Optional one-line diagnostic (decides the open question without blocking): in `AeFrameReader::read`, when `traceRead` (`:2029`), log min alpha and the count of pixels below 1.0 for the Source frame after `worldToPicture`, next to the existing "Source checkout end" line (`:2032`). Not needed for the fix.

## Q3. Does the dock show the action-2 error text?

By code, **yes, the text is delivered to the dock status line**; there is no break in the chain, and the tester seeing nothing is NOT explained by a missing path:

1. Native refusal: `dock::dispatch` copies `e.what()` into `job->error` and logs "dock action 2: ..." (`after_effects/PanelHost.inl:100-110`); that log line proves this step ran.
2. `Panel.cpp:129-131` rethrows it (`job.error[0] ? job.error`), `idle` (`Panel.cpp:137-145`) percent-encodes it and calls `$.global.shiftloomDock.finish(decodeURIComponent('...'))` (`Panel.cpp:146-153`); on a failing script call it falls back to `AEGP_ReportInfo` (`:154-158`, an AE message box, not the dock).
3. `bridge.jsx` `finish` (`:244-263`): `throw Error(error)` → `state.error = e.toString()` ("Error: Target row 1, ..."), `job=null`, `state.busy=false`.
4. `panel.js` busy-poll (`:287-300`, every 300 ms) gets `state` without `busy` → `render(data,action)` → `message(data.error||data.notice||data.message||"Ready", !!data.error)` (`:227`) → red status text in the footer (`index.html:46`, wraps via `overflow-wrap:anywhere`, `panel.css:32`).

What can still make it disappear or be missed (unproven, no evidence in the log):
- **Status refresh wipes it.** After the action `panel.js:303` sets `editing=false` because `data.applied` is still true (`bridge.jsx:328` sets it before the queue; `finish` never resets it). The 1.5 s timer (`panel.js:401-408`) then calls `invoke("inspect")` whenever `$.global.shiftloomDock.stamp()` (comp:layer:`app.project.revision`) differs from `state.stamp`; `inspect` runs `call()` which clears `state.error` (`bridge.jsx:303`) and writes "Ready" (`panel.js:227`). Any project-revision bump after `finish` (including something AE does on its own) turns the error into "Ready" within 1.5 s with no log line. Nothing in the failing path is known to bump the revision, so this is a possibility, not a finding.
- The user only looks at the status line after the controls re-enable; the same message stays red only until the next refresh/inspect.
- If instead the `finish` script call itself failed, the text would be in an AE info dialog (`Panel.cpp:157`), not the dock.

Smallest fix, if the tester truly never sees it again after the Q2 change: keep the last error on the status line until the user's next action (in `panel.js:227`, do not replace an error message by the automatic `inspect` refresh: pass a `quiet` flag from the 1.5 s timer and skip `message()` when `state.error` is shown), or log the status text the panel renders. Do this only if a retest still shows no text; the Q2 fix removes this particular refusal.

## Fix summary

| # | Change | File | Confidence |
|---|--------|------|-----------|
| 1 | Drop the RIFE "opaque" refusal for premultiplied/none donors; blend donor alpha at the fraction instead of forcing 1.0; refuse only straight alpha < 1 | `engine/perf/Sampling.cpp:76-81, 222-226, 242-244` | high that the refusal is the defect and the change is correct; the *reason* alpha < 1 exists is low-confidence |
| 2 | Optional: log min alpha / count < 1 for Source frames | `after_effects_ma2/MotionAlign2AE.cpp:~2032` | n/a |
| 3 | Only if still invisible after retest: stop the automatic refresh overwriting an error | `after_effects/cep/panel.js:227, 401-408` | low |

## What stays unknown

- Why frames 0/1 carry alpha < 0.998 in AE (live layer state vs saved project, 32 bpc colour management, or footage interpretation). One logged value (item 2) answers it.
- Whether other pairs also fail now: the run stops at the first request.
- Whether the installed `.aex` truly contains 89fd375 (user report says hashes matched; the log has no build banner to confirm). If it did not, the tolerance would be absent but the refusal still comes from real alpha only if the strict check was also failing at 02:31 for the same reason; it was (identical message at 02:31:36), so the conclusion holds either way.
- Why the tester saw no text (Q3): refresh wipe vs not looking; not decidable from the log.
