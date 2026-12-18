# MA2 Face and Lips: follow the whole picture while the face is still (amendment to r2)

Date 2026-12-18. Amends `docs/notes/ma2-face-lips-two-pass-plan-r2.md` (D2). Status: USER APPROVED in substance 2026-12-18 ("yes add that"). Planner with measurements; no repository code changed. Shot numbers only. Proof copy and harness: PROTO `/home/npittas/.t3/projects/ma2-precision-test/harness-facelips/rule/` (engine/perf/Dispatch.cpp, FaceArea.cpp, FaceArea.h), results in `results-facelips/rule/`, sheets `results-facelips/rule_s16.png` (full) and `rule_s16_crop.png` (face).

## The rule (plain words)

Face and Lips look at the face or the mouth only while it moves. A plate row where the face (Face) or the mouth (Lips) is still follows the whole picture, as General does; when it moves again the row follows the face or mouth again. Still = the landmarks moved less than **0.0105 of the face size** between neighbouring plate frames (median over 5 rows), and a still row also holds the 2 rows next to it. No new setting.

## Why shot 16 drifted

Plate rows 0-27: the man stands still with a closed mouth; many AI frames fit the same still face, so the face area cannot say which one is right, while his body (arm) moves. The whole picture can.

## The exact change (engine only, plan T1b)

1. `engine/perf/FaceArea.h/.cpp` (new, small):
   - `float faceMovement(const std::vector<FaceObservation>& before, const std::vector<FaceObservation>& now, bool lips)`: for the first up to 2 faces in both pictures, the mean over the landmarks (Face: all 478; Lips: the 40 `kLips`) of the distance moved between the two plate frames, divided by the face size `sqrt(w*h)` of the landmark box of `now`; the largest over the faces. The head's own shift stays in (a moving head counts as movement). -1 when either picture has no face.
   - `std::vector<char> stillRows(const std::vector<float>& movement)`: per row the median of `movement` over rows r-2..r+2 (rows with a value only; no value at all = not still); still when `< kStillMovement`; then every still row also marks rows r-2..r+2 still. Constants: `kStillMovement = 0.0105f`, `kStillSpread = 2`, `kStillHold = 2`.
2. `engine/perf/Dispatch.cpp`, `solveFast`, face block after `faceTracker->finish()` and the `faceHulls[i] = faceAreaHulls(...)` loop, before `std::vector<std::shared_ptr<FaceResult>>().swap(faceResults)`:
```cpp
std::vector<float> movement(nT, -1.0f);
for (std::size_t i = 1; i < nT; ++i)
  movement[i] = faceMovement(faceResults[i - 1]->measurement.faces, faceResults[i]->measurement.faces, lips);
const std::vector<char> still = stillRows(movement);
for (std::size_t i = 0; i < nT; ++i)
  if (still[i]) faceHulls[i].clear();   // empty hull = whole picture on this row (areaOf rule)
```
   `firstPassArea` / `tileArea` already return an empty `cv::Mat` for an empty hull, so both passes follow the whole picture on those rows. `kMotionMinPixels` (500 px) and Limits.h stay unchanged. (The proof copy also has an `MA_DUMP` block that writes the per-row values; do not take it over.)
3. Why these values: still faces measured 0.003-0.010, moving 0.012 and above (table below), so 0.0105 sits in that gap; relative to the face size, not pixels. Median of 5 rows removes the jitter spikes and the repeated plate frames (movement 0.000 on a repeat). The hold of 2 rows is needed because the body starts to move before the face: with hold 0 plate row 26 on shot 16 was 2 AI frames off General (Face and Lips), with hold 1 Face still had one row off, with hold 2 none. Cost: no extra picture work (landmarks only), under 1 ms.

## Measured (movement of landmarks per frame, x1000 of the face size, median of 5 rows)

| Shot, rows | Face | Mouth | Meaning |
|---|---|---|---|
| 16, rows 4-24 (still, closed mouth) | 5-8 | 4-8 | still |
| 16, row 25 / rows 26-41 | 13 / 17-47 | 13 / 17-59 | moving, talks |
| 16, rows 62-66 (pause while talking) | 8 | 10-11 | still again |
| 16, rows 67-100 | 14-116 | 12-91 | moving |
| 14, rows 71-99 | 0-2 | 0-3 | still |
| 14, rows 4-70 | 12-280 | 12-300 | moving |
| 12, rows 74-81 | 8-9 | 7-8 | still |
| 12, all other rows | 14-86 | 15-89 | moving |
| 19 | no face | no face | whole picture already |

Gap: still values at most 10, moving values at least 12 (one boundary row at 13).

## Measured (proof copy, Face and Lips vs General, AI frame per plate row)

| Shot, mode | Rows beyond 1 frame, before | worst | after | worst | Rows made still | Seconds before / after |
|---|---|---|---|---|---|---|
| 16 Face | 27 | 5 | 0 | 1 | 34 of 101 | 20.5 / 17.6 |
| 16 Lips | 22 | 9 | 0 | 1 | 33 of 101 | 17.0 / 17.4 |
| 14 Face | 0 | 1 | 0 | 1 | 37 of 100 | 14.1 / 13.6 |
| 14 Lips | 0 | 1 | 0 | 1 | 37 of 100 | 13.1 / 13.8 |
| 12 Face | 0 | 1 | 0 | 1 | 12 of 100 | 17.9 / 18.1 |
| 12 Lips | 0 | 1 | 0 | 1 | 11 of 100 | 17.5 / 17.6 |
| 19 Face | 0 | 0 | 0 | 0 | 0 | 19.3 / 19.8 |
| 19 Lips | 0 | 0 | 0 | 0 | 0 | 19.4 / 20.0 |

Time never goes back in any run. Shot 16 rows 0-27 are within 1 AI frame of General (Face and Lips). Looked at: shot 16 Lips rows 8, 17, 25, 38, 48, 58, 63, 67 (plate | new | old Lips | General): closed mouth in rows 8-48 matches; in the talking rows 58, 63 and 67 the mouth shape (open in 63 and 67) matches the plate as before; no talking row got worse.

## Task T1b (added to the plan, after T1, before T2)

- [ ] **T1b Still-face rule.** Owner: Implementer (small). Files: engine/perf/FaceArea.h, engine/perf/FaceArea.cpp, engine/perf/Dispatch.cpp (the face block only). Purpose: the rule above. Inputs: this note; the proof copy files above (the code is in them, without the `MA_DUMP` block). Actions: [ ] add `faceMovement`, `stillRows`, the three constants; [ ] the 8 lines in `solveFast`; [ ] no setting, no change for General, People, Custom Mask. No tests. DONE: builds (T2); V1 on shots 16, 14, 12, 19 as measured above: shot 16 Face and Lips within 1 AI frame of General on every row, shots 14 and 12 within 1, shot 19 equal to General, time never back, seconds within 1.5 s of the table. FAIL: any General/People/Custom Mask change; a row beyond 1 frame on 14 or 12; a talking row on 16 judged worse than before; the rule reading the pictures again. Verification owner: V1 verifier plus the reviewer's look at the sheet. Next gate: T2.

## What the user sees

In Face and Lips, stretches where the face or mouth stands still (closed mouth, head still, or a pause) are timed on the whole picture, like General, so the body is no longer late there. Where the face moves or talks, nothing changes: the timing still follows the face or the mouth. No new control, no new text. Old saved results are unchanged.
