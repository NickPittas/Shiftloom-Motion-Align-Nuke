# Debug: Custom Mask failures A and B (Kamino-3, installed build bc64ee17)

Role: debug only, static. Nothing was run, built, edited or driven. AE was not touched.
Paths: S = `D:\ShiftloomBuild\ma-ae-src-bc64ee17\`. Log copy read, not the live log.

## Verdict in four lines

1. **Failure A is not in the code.** No source line, and no string in the installed `.aex`, refuses a mask layer because it starts after frame 1. The code already does the planned thing: ticks outside the layer span count as "mask empty", Analyse warns and runs.
2. **Failure B: no failure is visible in any evidence.** Every Custom Mask Analyse in the window published. Both used the mask. No refusal appears in the log or job folders.
3. **Why the evidence is silent.** A refusal raised on the dock path is never logged. The dock JS refusals are never logged either. So A and B, if they were refusals, were refusals we cannot see. Both are UNPROVEN and need the exact status text or a screenshot.
4. **No shared cause found.** A shared time-offset bug is not supported by the evidence (see Q4).

## Evidence 1: plugin log (copy, window 21:21–21:37Z)

Every Analyse that reached the native action leaves "Target picker ... (panel)" then "analyseNow: entry". Only three exist after 21:20Z:

| Start | Mode (analysis.txt settings) | Ended | Shot line |
|---|---|---|---|
| 21:21:57 (published 21:23:00) | token `1 0 1` (analysis 1, Alpha, explicit); `Mode.h:16` makes 1 People. Mode not in the log | publish done | kT 50 kS 45 gaps 2 repeats 6 maskAbsent 0, mask [0 0 0 0] |
| 21:33:08 (published 21:34:16) | token `4 0 1` = Custom Mask, Alpha, explicit; "Mask picker ... (panel)" logged | publish done | gaps 11 repeats 1 keptPrior 32 **maskAbsent 13**, row 25 mask [811 608 909 705] |
| 21:35:26 (published 21:36:35) | same | publish done | identical to 21:33 run |

- No `analyse: error:`, no "out of memory", no "cancelled", no "engine start" without "engine return" in the window.
- Lines 21:11:14 shows an `entry` that stops after "colour identity done". That run is before the user window, from the earlier test (F2 cancel). Not relevant.
- Refusals are only logged on the native-button path (`MotionAlign2AE.cpp:3657-3659`). The dock path (`PanelHost.inl:100-106`) copies the text into `job->error` and nothing else. That text appears only in the dock status line.

## Evidence 2: job folders (R: visible)

`R:\Shiftloom_PLuginsCache\results\`: `73aac834` (23:23 local), `e19576cc` (23:34), `ab852761` (23:36). Each holds `analysis.txt` and slots. No per-job log, no manifest.

Mask rows parsed from `analysis.txt` (format `Analysis.cpp:211-212, 249-257`; `present` flag + length-prefixed sha):
- binding present, layerId **31**, stage -1 (the "All Effects" sentinel, passed the stage check at `MotionAlign2AE.cpp:2331`).
- 50 mask rows: absent rows 0-7, present rows 8-44, absent rows 45-49 = **13 absent**, matching `maskAbsent 13`.
- The two masked runs have identical row flags and identical row digests (same mask, deterministic).
- The 37 present rows have 37 distinct digests, so the mask content varies per row (it is an animated mask, not one frame repeated).

## Q1. Failure A: "mask must start at the first frame"

**Cause: none found. UNPROVEN, needs the exact message.**

Proof there is no such refusal:
- Source grep for "first frame / start at / must start / begin at / cover" in `after_effects_ma2`, `after_effects/cep`, `engine/perf`, `store`: no refusal about mask start. The only mask-time words are comments saying the opposite.
- Installed `ShiftloomMotionAlign2AE.aex`: string scan of all mask strings, and of "first frame / must start / start at / cover(s) the" strings, finds none. The installed CEP files (`index.html`, `panel.js`, `host\bridge.jsx`) are byte-identical to S (SHA-256 prefixes equal).
- What the code does:
  - `CompCanvas.inl:316-322` computes `mask.visible[i]` per Target tick from the mask layer's comp-time in point and duration (`AEGP_GetLayerInPoint/Duration`, CompTime).
  - `MotionAlign2AE.cpp:1921-1929` returns a fully transparent picture for ticks outside the span. No checkout, no refusal.
  - `Dispatch.cpp:1366-1368` marks such a row `maskAbsent` (weight < 1/1000). `Dispatch.cpp:1371-1372` gives it General weights.
  - `Dispatch.cpp:1825-1836 decideMaskAbsence`: warning "Custom Mask: empty on K frames; General used there."; refusal only if **every row of a shot** is absent: "Custom Mask: the mask is empty in shot N." (`:1832-1833`).
  - Result: status "Analysed: some frames uncertain" (`MotionAlign2AE.cpp:1035, 3117`), notice to the dock (`PanelAction.inl:203-209`, `bridge.jsx:226`, `panel.js:139`).
- The two runs above are exactly this, for a mask that starts at row 8 (or is empty there). Plan behaviour is already met: warn and run.

Does it contradict the plan? No. A mask later than frame 1 behaves like "empty on those frames".

Only text that can read as "mask must start at frame 1": `Dispatch.cpp:1833` "Custom Mask: the mask is empty in shot N." It fires only when the **whole first shot** has no mask. That needs Detect cuts to split the range and the mask to begin after shot 1 ends. In the user's runs there was one shot (`shot 1: kT 50`, no shot 2 line), so it did not fire here. If the user saw this with cuts on, it is by design (plan: "only a mask empty for a whole shot is refused").

Smallest change: **none needed for the span rule**. To make the next report provable, add one line in `PanelHost.inl:103-106` catch blocks: `diag(std::string("dock action refused: ") + e.what());` (diag is defined at `MotionAlign2AE.cpp:265`; PanelHost.inl is included after it, confirm include order when implementing).

Confidence: high that no refusal of that kind exists in this build; low about what the user actually saw.

## Q2. Failure B: "the mask in general"

**Cause: none proven.** Per candidate:

| Candidate | Finding |
|---|---|
| Coverage always zero | No. Rows 8-44 present, row 25 box [811 608 909 705] (98x97 px, about 0.46% of 1920x1080, above the 0.1% absent threshold at `Dispatch.cpp:1368`). The "mask [0 0 0 0]" at rows 0 and 49 is the default for absent rows (`Dispatch.cpp:1650`: boxes are only filled for non-absent rows). |
| Wrong channel | Both masked runs: Alpha (token 0). No Luma Analyse was run in the window, so Luma is untested by the user. Known trap, not proven here: AE marks every mask picture premultiplied, so a movie with no alpha plus Alpha gives a uniform opaque mask, i.e. General-equivalent with no warning (r4 corrections doc, line 106; `Canvas.cpp:85-86` refusal never fires on AE). |
| Wrong time (comp vs layer time) | Code is correct: `te` from `AEGP_ConvertCompToLayerTime` (`CompCanvas.inl:323-326`), applied by `AEGP_SetTime` with layer time (`MotionAlign2AE.cpp:1953`, comment 1951-1952). 37 distinct row digests rule out "stuck on one time". An exact offset error cannot be excluded without the layer's in point / start time (needs AE, not allowed). |
| Wrong resolution or placement | Not supported: size must equal the layer's item size or the read refuses (`:1978-1981`); the box lies inside the canvas. |
| Dock validation | Possible and unlogged. `bridge.jsx:117-121 maskIndex`: "Choose a mask layer in this comp." fires when the picker is on "Choose a mask layer" (0), or the layer is the Source layer. The test agent got exactly this from Apply with no mask (`t20-ae\T20-evidence.md`, row A12). Native twin at `PanelAction.inl:87-89, 186-188`. |
| Other refusals before pixels | `requireFlatLayer` (`CompCanvas.inl:72-103`: 3D, auto-orient, motion blur with comp blur, track matte, 3D/camera parent), "Mask: this layer type is not supported for analysis." (`CompCanvas.inl:302`: shape, text, camera, light have no source item), "Choose a fixed mask layer without animation or expressions." (`MotionAlign2AE.cpp:2319`, only without suite 7). All would show on screen and none leave a log trace in the window (they would leave "analyseNow: entry" if raised in analyseNow; none did). |
| Status wording | After a later-starting mask the effect shows "Analysed: some frames uncertain" and "empty on 13 frames; General used there". A user can read that as a failure. Plausible, not provable. |

Confidence: no failure is evidenced; the remaining candidates are UNPROVEN, need the on-screen dock text.

## Q3. The 21:36:35Z run

- The mask **was used.** Custom Mask, Alpha, layer 31; 37 mask rows present with distinct digests; row 25 mask box; the timing differs from the earlier no-mask run (gaps 2→11, repeats 6→1, keptPrior 13→32, different change list).
- `maskAbsent 13` is **correct for the engine's rule**: rows 0-7 and 45-49 had no usable mask. Whether those 13 rows are "layer span" or "alpha empty" cannot be told from the evidence. Both are legal "mask empty" frames and give the planned warning. 45 present-row end (row 44) equals the Source length (kS 45), which hints that the mask layer is a 45-frame clip trimmed to start at row 8. Needs layer 31 in/out points (AE, not allowed to read) to confirm.
- It is **not a sampling bug** by anything in the evidence. The fixture masks (m-alpha has a static box x700-1100) do not match: [811 608 909 705] is a different, small moving shape, so the user used their own layer, not `m-alpha.mov`.

## Q4. Shared cause

None proven. Time-offset errors would show as identical or implausible digests and boxes; the evidence shows 37 distinct rows with a plausible box. A and B are both unobservable because dock-path refusals are not logged (`PanelHost.inl:103-106`), not because of one shared defect.

## Smallest fix directions (for the implementer)

1. `after_effects\PanelHost.inl` `dispatch`: log the refusal text with `diag(...)` in both catch blocks. This makes the next user report provable. No behaviour change.
2. Nothing in `makeMaskRole`, `AeFrameReader::read` or `decideMaskAbsence` needs to change for "mask starts later".
3. Optional, product decision (not a bug): when the mask is already known empty on a first shot only, the refusal "Custom Mask: the mask is empty in shot N." could name the shot's frame range so it does not read as "must start at frame 1" (`Dispatch.cpp:1833`).

## What would settle A and B (not done, by rule)

- The exact dock status text or a screenshot for each failing attempt.
- Layer 31's in point, out point and start time (read-only AE query by someone allowed).
- Whether Detect cuts was on in the failing attempt.
