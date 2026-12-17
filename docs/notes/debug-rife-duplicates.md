# Debug: why the RIFE render has duplicate frames (Motion Align 2, AE 2026, build bc64ee17)

Static debugging only. No reproduction, no build, no run. Evidence: the copied plugin log, the saved analysis of the newest job, and the source at `D:\ShiftloomBuild\ma-ae-src-bc64ee17\` (paths below are relative to it).

Evidence read:
- `%LOCALAPPDATA%\ShiftloomPlugins\logs\motion-align-ae.log`, 1101 lines, copied read-only.
- `R:\Shiftloom_PLuginsCache\results\73aac834-a55b-47ee-8eef-23650e2331bd\2e5dec4b-a26e-4fac-8131-45f52cd00824\` (R: was visible). It holds `analysis.txt` (35854 bytes), `slot-0.rgba` and `slot-1.rgba` (33177600 bytes each = 1920x1080x16). It is the newest job, written 23:22 to 23:23 local.
- That job has no manifest, no per-job log and no frame list.
- `r4-test\docs\shot28-analysis-modes-r4.md` and `shot28-analysis-modes-r4-corrections.md`, plus `ISSUES.md`.

## Verdict

**Cause (a), by design, with the user-visible side effect confirmed.** It is not a RIFE failure and not a fallback.
- The saved timing has 50 Target rows over 45 Source frames.
- Six rows are deliberately held on the previous row's whole Source frame (`MeasuredRepeat`).
- RIFE did run on the CUDA engine, but only for the two rows the solver left unlocked.
- The repeat rows are locked out of RIFE interpolation by the R4 design, so they render as exact copies of the previous frame.

Confidence:
- High that the duplicates come from the six locked repeat pairs. This is proven from `analysis.txt` and the code.
- High for engine = RIFE CUDA.
- Medium-low on one point: whether the six repeats come from byte-identical Target frames or from the "confident zero-advance" rule. Both lock the same way, so the diagnosis holds either way. See "Unproven" below.

## Q1. What the timing contains

I decoded `analysis.txt` (format `store\SERIALIZATION.md` and `engine\perf\Analysis.cpp:131-144`). Source table = 45 donors (native 0-44). Rows = 50.

The mapping is mostly integer Source frames. Only two rows carry fractional times. The Source time per Target row, `op` 0 = Direct, 1 = Between:

| Target row(s) | Source time | Note |
|---|---|---|
| 0, 1 | 0.0, 0.0 | repeat, Direct |
| 2 | 1.0 | Source 2 and 3 are skipped |
| 3 | 4.0 | GapScored |
| 4, 5 | 5.0, 5.0 | repeat |
| 6, 7, 8 | 6, 7, 8 | |
| 9, 10 | 9.0, 9.0 | repeat |
| 11-18 | 10-17 | |
| 19, 20 | 18.0, 18.0 | repeat |
| 21-28 | 19-26 | |
| **29** | **26.5** | **Between slot 0 (donors 26/27, fraction 0.5), RIFE** |
| 30, 31 | 28.0, 28.0 | 30 is GapScored (27 skipped); 31 is a repeat |
| 32-34 | 29-31 | |
| 35, 36 | 32.0, 32.0 | repeat |
| 37-46 | 33-42 | |
| **47** | **42.5** | **Between slot 1 (donors 42/43, fraction 0.5), RIFE** |
| 48, 49 | 43, 44 | |

Counts:
- 6 repeat pairs, where row N has the same Source time as row N-1: 0/1, 4/5, 9/10, 19/20, 30/31, 35/36. This matches the log's `repeats 6`.
- 2 gaps (skipped Source frames), matching the log's `gaps 2`.
- 2 Between rows. The two `slot-*.rgba` files are exactly these two RIFE syntheses.
- 42 Direct rows. Of those, 6 are exact duplicates of the preceding row.

The 45 source frames cannot fill 50 target rows one-to-one. A monotone whole-frame mapping needs at least 5 repeats. The solver gives 6, minus the 2 interpolated rows.

The protect field confirms the lock. `Protect::MeasuredRepeat` (= 7, `Timing.h:61`) is on exactly the repeat rows and their neighbours (a-1 and b+1):
- rows 0, 1, 2, 4, 5, 6, 9, 10, 11, 19, 20, 21, 30, 31, 32, 35, 36, 37 show protect 7.

## Q2. What RIFE is supposed to do (code that decides each output frame)

Per-row decision, chain of calls:

1. Solver sets the phase per row. `engine\perf\Dispatch.cpp:900-952` ("measured slowdown"):
   - `:901` `copyable`: a Target row whose Q bytes equal the previous row's copies the previous timing.
   - `:914` marks it `SampleReason::MeasuredRepeat`.
   - `:918-920` also marks a confident zero-advance pair (margin >= `kConfidenceMargin` 0.02, `:295`, and `|phase - previousPhase| < 1e-9`) as a repeat.
   - `:931` sets `protect = MeasuredRepeat` on the repeat run and on rows a-1 and b+1.
   - `:951-952` puts every `MeasuredRepeat` row (and every confident row) into `locked[]`.
2. The post-pass that would turn flat sections into in-betweens skips locked rows. `engine\perf\Dispatch.cpp:1671`: `spreadRepeats(inputs, shots, resolved, pinned, false, locked)`.
   - Its helper `between()` has `if (!(f > 0 && f < 1) || lockedAt(k)) return;` at `:160`.
   - `spreadRepeats` (`:121-176`) is the function that writes `SampleOpKind::Between` with `Refined` for a flat run (`:158-166`). Because both repeat rows are locked, it writes nothing for them.
3. Row operation: `engine\perf\Timing.cpp:107-128` `resolveOp` (Follow path). A phase with no fraction becomes Direct on one donor; a fractional phase becomes `Between` with `fraction = phase - floor` (`:125-128`).
4. Staging: `engine\perf\Sampling.cpp:87-` `stageSamples`. `Between` rows build `requests`, so one RIFE call per unique (lo, hi, fraction). The call is `session->interpolate(a, b, fraction, ...)` (about `:252`). `Direct` rows build no request, so RIFE is never asked for them. No fallback exists: `Sampling.h:35-45` says "No fallback: any failure returns false with a named error".
5. Render: `after_effects_ma2\MotionAlign2AE.cpp:2906-2915`. A Direct row reads exactly one donor, a Between row reads both donors plus its own slot payload.

Answer: for a repeat (same Source time as the previous row), the code does not ask RIFE for an in-between. It holds the previous whole Source frame. This is on purpose.

## Q3. Cause

**(a) by design.** Proof:
- The R4 plan states it. `r4-test\docs\shot28-analysis-modes-r4.md`:
  - Step 8 (line 178): a repeat run gets `protect = MeasuredRepeat`.
  - Step 9 (line 179): `Both receive locked = pinned ∪ protect==MeasuredRepeat ∪ hold; spreadRepeats ... additionally skips locked`.
  - Corrections, "Preserve matched runs" (line 121): rows with evidence and margin >= 0.02 join `locked`, so `spreadRepeats` and `limitFastStalls` act only on unlocked, low-confidence rows.
- `ISSUES.md` line 3 records the intent: "Fast Motion Align used fractional times across already matched runs. Shot 28 now uses 45 original Source frames in both hosts. ... 5 gaps over 50 frames". The fix was to stop interpolating across matched runs.
- Before R4, `ISSUES.md` lines 30-31 and 37 show the earlier behaviour: repeated direct matches were spread into in-betweens, with "no adjacent RGB frames identical". R4 reversed that for matched and locked rows.
- (b), a bug, is ruled out:
  - There is no fallback to Whole Frames. The saved sampling value is RIFE CUDA (Q4), and `analysis.txt` carries a ready RIFE identity and 2 slots.
  - There is no silent nearest-frame use. A missing runtime would refuse (`Sampling.cpp:126` "no qualified RIFE profile was given"). RIFE did run: 2 slots were written.
  - No t=0/1 call occurs. `Between` rows have fraction exactly 0.5 and `resolveOp` only makes a Between for a non-integer phase.
- A design side effect the user will see: the R4 lock treats any confident zero-advance as a hold, even when the Target frames differ. RIFE then has nothing to interpolate, and the render shows 6 visible duplicate pairs. For a 25 fps Target over a 24 fps Source with 5 fewer source frames, that is the stutter the user sees.

### Unproven

- Whether each of the six repeats is a byte-identical Target row (`:901`, where holding is arguably correct) or the zero-advance rule (`:918-920`, where holding is a choice).
  - The analysis does not record the rule per row.
  - Needs: a per-row flag, or a log of the copyable decision, in `RefineReport`.
- The render itself. The log has no render lines, so I cannot show which frames AE displayed. The conclusion follows from the saved timing and `renderRow`.

## Q4. Engine actually used

RIFE CUDA, the engine the user selected. It was not a fallback.
- `analysis.txt` header: tokens `... 0 0 0 0 | 0 0 0 | 2 | 0 25 1 24 1 ...`. The values are `followPerformance 0, detectCuts 0, wholeFrames 0, matchMask 0, priority 0, anchors 0, holdAfter none, sampling 2`. `Sampling` is `Whole=0, RifeCpu=1, RifeCuda=2, Ffmpeg=3` (`engine\perf\Timing.h:18`), so 2 = RifeCuda.
- The saved ready identity: protocol `shiftloom-rife-1`, adapter `shiftloom-rife-worker-1`, backend `cuda`, device `cuda`, `NVIDIA GeForce RTX 4090`, Python 3.12.9, Torch `2.11.0+cu128`.
- Two slot payloads exist (`slot-0.rgba`, `slot-1.rgba`), which matches the 2 Between rows.
- The log has no RIFE or engine lines after 21:23:00; the last analysis lines are `analyseNow: publish done` (21:23:00.204) and the `shot 1:` report. Render activity is not logged at all.
- Fast path: `followPerformance` is 0 (`:786`, `:2349`, `:2406` in `MotionAlign2AE.cpp`). So `solveFast` ran, not Follow.

## Q5. Log spam: `Target picker cycle-safe stage limit (dialog pump): -1`

- The line is written at `after_effects_ma2\MotionAlign2AE.cpp:1599`, in `requireCycleSafeAllEffects(...)`, via `diag(...)`.
- It is called from the `readTarget(when)` lambda (`:2263-2280`, call at `:2280`).
- The "dialog pump" instance comes from the store's `callbacks.cancelled` lambda (`:3092`, `readTarget("dialog pump")`; the Mask copy at `:3096`/`:2332`). That lambda runs on every store cancellation check during publication, once per re-verified frame, about every 100 ms.
- The log has 314 `cycle-safe` lines; the pump copies are the bulk. Example: 21:22:50.021, .028, .143, .256, .377, .484, .592 ...
- It was meant as a one-off diagnostic. The surrounding comment (`:1588-1593`) says the limit is re-queried before each use, which is correct and must stay. The *query* must run on every pump, but the *log* is evidence only when something changes. The value is -1 on every call and the log already shows one `panel`, `analysis` and `publication` line.

Minimal fix direction (a different agent implements it):
- File: `after_effects_ma2\MotionAlign2AE.cpp`, function `requireCycleSafeAllEffects`, the `diag(...)` at `:1599`.
- Keep the SDK query on every call. Log only when `limit` differs from the last logged value for that `(role, when)` pair, or log once per `when`.
- Also log on the refuse path: move or keep a diag at `:1601` so a bad limit is always recorded.
- Alternatively, drop the log for `when == "dialog pump"`.

## Smallest fix direction for the duplicates

Decision for the owner first: should confident zero-advance repeats (rule `:918-920`, not the byte-identical rule `:901`) be allowed to interpolate when RIFE is selected? If the user wants no duplicates, yes.

1. File `engine\perf\Dispatch.cpp`, the refine loop `:900-952`, split the two repeat origins. Add a per-row flag, e.g. `copiedRow[r]`, set at `:914` only for byte-identical Target copies (`copyable`).
2. At `:931` and `:951-952`, set `protect = MeasuredRepeat` and `locked[...] = true` only for rows with `copiedRow`. Rows that are only zero-advance (`:918-920`) keep their `repeatRow` for the report (`measuredRepeats`) but stay unlocked.
3. `spreadRepeats` (`:121-176`, call at `:1671`) already turns an unlocked flat run into `Between` rows when `right` or `left` is allowed (adjacent native, no veto). RIFE staging then picks them up with no other change (`Sampling.cpp:87`).
4. Reason and protect remain valid v2 values, so no format change. A Between row would carry `Refined`.
5. Verification gate for that change (owner: verification agent, not this task): a fresh Analyse on Shot 28 should report fewer than 6 equal-phase adjacent pairs, one slot per new Between row, and none of the byte-identical Target pairs affected.

If the repeats are byte-identical Target rows (the other origin), holding is correct and no change is needed. This is the "needs" in Unproven above.

## Items not verifiable here

- Which origin produced each of the six repeats (see Unproven).
- The rendered frames themselves: no frame files, no render log lines.
