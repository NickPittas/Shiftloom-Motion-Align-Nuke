# MA2 two-pass timing: plan r3

r3 = r2 plus the three changes the user asked for on 2026-12-18 (Person lines up by itself, several trackers at once, Person tested first); see section 8. r2 replaced r1 (r1 was written for a blue-screen-keyed first pass and was never reviewed). Date 2026-12-18. This document plans; it changes no code.

STATUS: the scope had its one review on r2 (2026-12-18, verdict "not ready"); every finding is answered in section 7 and applied here. The r3 changes are user-directed and were not reviewed separately. USER APPROVED: not yet. Nothing in section 4 starts before the user approves this revision.

TARGET (one sentence): Motion Align 2 finds the AI frame for every plate frame with the tested no-key two-pass method, optionally after an internal body-tracking line-up, and After Effects and Nuke both hand the same sparse, linear, strictly forward keys to the Retimer.

REPO = `/home/npittas/.t3/projects/shiftloom-motion-align`. PROTO = `/home/npittas/.t3/projects/ma2-precision-test` (private, not git). Shot media is read-only and located through `PROTO/ma2lib.py`; client folders and results never enter REPO.

## 0. What the user decided (binding for this plan)

1. The plug-in only gives keys to the Retimer. KEEP = a key. INTERPOLATE = no key; the Retimer fills in. No "interpolate" marker or control.
2. AI time always increases from frame to frame (fractions allowed). Never two frames in a row with the same image, never backwards. "Same image" means the same PICTURE: an AI video can hold one picture in two files, so file numbers are not enough.
3. No colour key. It must work with any background. The person matters most.
4. Solid bad block > 0.20 of the moving tiles = INTERPOLATE, no fallback to another AI frame. 0.20 is fixed and not shown.
5. Body tracking is an OPTION, for shots where size or framing does not match. Off by default in General and Custom Mask. People checks for a mismatch itself and lines up only when there is one. Size and position are for internal use only: nothing but timing is written. No position or scale keys on any layer.
6. No size limits. Full source resolution decides. AE and Nuke behave the same.
7. Face and Lips keep their matching. Only their tracking gets faster, with identical results.
8. People must be at least as good as the tested method on the user's shots, else it uses the tested method.

## 0.1 Verified code facts (carried from r1, read 2026-12-18)

| # | Fact | Evidence |
| F2 | Retimer keys in AE are LINEAR. | after_effects_ma2/ExportRetime.inl, `setInterpolationTypeAtKey(k,linear,linear)` in both the `reuse` branch and the new-Retimer branch |
| F3 | The live MA2 analysis is NOT `FastSolve` alone. AE and Nuke "E route" call `perf::analyse` (engine/perf/Dispatch.cpp:1843). General / People / Custom Mask run `solveFast` (Dispatch.cpp:1202): `fastSolve` on 640x360 proxy planes (:1479) then `refineTiming` on 160x90 planes (:1637) then, for fractional sampling only, `spreadRepeats`/`limitFastStalls` (:1675-1676). Face / Lips run `solvePerformance` (Dispatch.cpp:1782 region, Follow solver). The code map named only FastSolve/Reconstruction; the real seam is Dispatch.cpp. | Dispatch.cpp:1202, 1479, 1637, 1675, 1885 |
| F4 | AE writes one key per Target row today (`times`/`values` loop, ExportRetime.inl:36-60). Value = `donors.front().ordinal*(1-fraction)+donors.back().ordinal*fraction`. Rows come from `perf::Analysis.recipes` at MotionAlign2AE.cpp:3043-3108 (recipe text lines `start=`, `fraction=`, `end=`, `donor=`). `parseRecipe` ignores unknown lines (MotionAlign2AE.cpp:3347-3366), so a new line is backward compatible. | as cited |
| F5 | Nuke places the Retimer from `shiftloomRows` (written by `shiftloomReadMapping`, Plugin.cpp:454-480) through Python `place_retimer` (nuke/Shiftloom/native.py:215-262): one key per frame via `curve.setValueAt`, **no interpolation type is set**. AE is explicitly LINEAR, so Nuke does not currently match AE for sparse keys. `retimer_times` (native.py:198-212) indexes `mapping[...]` for every frame and would raise KeyError on a sparse mapping. | native.py:171-262 |
| F6 | The Nuke "E route" also calls `perf::analyse` (nuke/Plugin.cpp:1438, 1671) and converts the result with `mn::evaluatedFastRecord` (Plugin.cpp:1832). The Nuke record serialises the per-row tier (MotionAlignNuke.cpp:1086-1137), the AE record serialises `perf::Recipe.tier` (engine/perf/Analysis.cpp:127). General / People / Custom Mask with the Nuke engine "Warp / blend" do NOT use it: they call `ma::fastSolve` directly (`_evaluated = !faceLips && (_runWholeFrames \|\| engine != 2)`, Plugin.cpp:644-647; call at :1391). Closed by D9. | cited |
| F7 | `FastTimingTier::Interpolated (4)` is documented as "no usable evidence BETWEEN two supported frames: donor linearly interpolated, flagged"; `OpenEnd (5)` as "no evidence before the first / after the last supported frame: hold". These are exactly the INTERPOLATE / frozen-tail meanings. | engine/FastSolve.h:196-203 |
| F8 | Plug-in analysis pictures are linear Rec.709 float RGBA from the host; `buildAnalysisQ8` makes 640x360 planes. There is NO full-resolution 8-bit path, NO freeze detection, NO Orientation Correlation, NO gradient-difference cost in the plug-in. | engine/perf/Images.h:17; FastSolve.h; grep for freeze/orientation found nothing real |
| F9 | OpenCV 4.12.0 (core, imgproc, video) is the only image dependency; `shiftloom_ma_engine` (CMakeLists.txt:49-57) holds FastSolve/Reconstruction and has no `perf` dependency; `shiftloom_ma_perf` (cmake/EngineFollowPerformance.cmake) holds `engine/perf/*` and links the engine. The CLI target `shiftloom_motion_align` links only `shiftloom_ma_engine` (CMakeLists.txt:67-73), so it cannot call `perf::analyse` today. New code must therefore live in `shiftloom_ma_engine` (OpenCV only) so the CLI, AE and Nuke all link it. | cited |
| F10 | Prototype second pass needs: DIS optical flow (OpenCV `video`, already used by FastSolve with the same API), `cv2.connectedComponents*`, `morphologyEx`, `distanceTransform`, `remap`, `GaussianBlur`, `Sobel`, `warpAffine`: all in the existing OpenCV set. The only non-OpenCV piece is the torch CUDA FFT in `r10gpu.py score()`; its maths (doubled-angle gradient field, masked normalised cross-correlation) is expressible with `cv::matchTemplate(TM_CCORR)` on CPU. | r10gpu.py:30-60 |
| F11 | The plug-in already ships a body tracker: MediaPipe Pose Landmarker (Full), used by the People mode. `PoseSession::detect(role, frame, w, h, rgb, seq)` takes any RGB8 picture, so a crop can be sent without changing the worker. Provisioned by `runtime/setup.py`; opened by `openPoseSession(appPoseProvision(...))`. | engine/perf/People.h (PoseSession), People.cpp:150-212, runtime/motion_align_pose.py |
| F13 | `cmake/OpenCV-4.12.0-linux.cmake:23` and `-windows.cmake:17` build only core, imgproc, video. `estimateAffinePartial2D` lives in calib3d and is NOT available. | as cited |
| F14 | The pose session is opened only for People: Dispatch.cpp:1264, AE MotionAlign2AE.cpp:2606, Nuke Plugin.cpp:1500. | as cited |
| F15 | `timingRevision` is already inside `timingKey` (engine/perf/Reuse.cpp:106). Writers: Dispatch.cpp:1707, Nuke Plugin.cpp:1624, AE MotionAlign2AE.cpp:2885. `shiftloomRows` (Plugin.cpp:454-480) carries neither tier nor revision. | as cited |
| F16 | Existing controls that steer General timing today: Manual matches (`settings.performance.anchors`, Dispatch.cpp:1513), Detect cuts (:1464, :1520, :1600), Keep whole Source frames (:1467). | as cited |
| F17 | AE parameters: last index 45, `kParamCount = 46`, disk ID = `kDiskIdBase + index` (MotionAlign2AE.h:22-52). | as cited |
| F12 | Nuke knobs are added in nuke/Plugin.cpp:357-449; AE parameters through `PF_ADD_PARAM` at MotionAlign2AE.cpp:504 with index constants `ma2::kParam*`. | as cited |

## 0.2 Test evidence this plan is based on

The reference is `PROTO/results-ref` (made 2026-12-18 with `PROTO/ref.sh`; scripts frozen in `results-ref/scripts`). It runs exactly section 1.

| What | Result |
|---|---|
| 7 approved shots (14, 16, 18, 19, 22, 23, 24), no key | 527 of 567 frames equal the approved keyed lists; 10 of the user's 11 verdicts (miss: shot 24 plate 11 kept) |
| No picture twice, time always rises | all 15 shots, checked on picture groups, not file numbers |
| A real repeat found and fixed | shots 16 and 22: AI files 11 and 12 are the same picture and were used on plates 11 and 12. Now plate 11 is filled in (AI time 10.5). Nothing else changed in the 15 shots |
| A wrong duplicate rule found and fixed | shot 25: the second pass took AI files 27-34 (small moving people) for one picture. The keys came out the same |
| Unseen shots without line-up: 20, 36, 44 | the frames viewed look right |
| People, person area in both passes | WORSE: 514 of 567 against 527. Tight shots get a wrong area (14: the neck, 16: a crew member's legs); in shot 19 the block check had too few tiles and dropped good frames |
| People, outline drawn tightly round the body | WORSE: first pass 483 of 520 approved frames against 508 |
| People as in M2b (`PROTO/results-ref/person`), shots 18, 19, 11, 25, 32 | 151 of 163 approved rows on 18 and 19 against 150. Viewed: shot 32 plates 50-52 right (two frames late before), shot 11 plates 41-49 hands now match; 11 plates 60-71 very close either way. Every other shot falls back to the tested method, so the seven approved shots give 528 of 567 |
| Trackers, 1 / 4 / 8 at once, identical results | body, full picture: 18.6 / 5.3 / 3.3 ms per frame; body, 10 pictures: 131 / 35 / 22 ms per frame; face (shot 14): 6.4 / 1.9 / 1.4 ms per frame |
| Shot 39 without line-up | plate 56 kept with a doubled fast hand, share 0.18, just under the accepted 0.20 |
| Shots 11, 25, 32 without line-up | wrong or unjudged: AI 3.6 % smaller (11), AI starts about 26 plate frames in (25), AI person 18 % larger and drifting 66 px sideways (32) |
| The same three with line-up, shipped tracker (IDs 311, 325, 332) | 11: 82 keys / 8 without; 25: 66 / 6; 32: 53 / 19 |
| Known remaining flaws | General with the option, shot 32: doubled foot at plates 29 and 34, plate 50 takes an AI frame about two late (People fixes plate 50) |
| Not covered by any test shot | Detect cuts, Manual matches, Custom Mask weights, rates other than 24 to 25 and 25 to 25 |

Tried and REJECTED; do not reintroduce: colour key of any kind; person boxes as the first-pass region; whole-frame region; summing evidence over neighbours instead of the walk (489 against 506 approved frames); block size scaled to small subjects (rejects visibly perfect frames); moving frames one by one after the walk (creates repeats).

## 1. Method (the reference for every port)

Order: frames -> (option) line-up -> first pass -> (option) joint choice -> check of certain frames -> second pass -> final decision -> keys.

**M1 Frames.** Plate and AI as 8-bit RGB at the comp canvas, full resolution. Source: `ma2lib.py`.
- Frozen plate frame: largest value of a 25x25 box mean of the per-pixel max-channel difference to the PREVIOUS frame is below 6. Only the copy is frozen; the first frame of a freeze is real. Evidence: 15 shots, frozen at most 2.9, real at least 10.7. Source: `frz_all.py`. This replaces the r3lib detector, which dropped one real frame per freeze and called slow small subjects frozen.
- AI duplicates, ONE rule for every step: file f repeats f-1 when r3lib `ai_roots` says so (99th percentile of the 16x16 block means of the luma difference below 2.0) AND the 25x25 box maximum of M1 is below 50. Evidence: true duplicates at most 33, small moving people that the first test alone mistakes at least 86. Files of one run form one PICTURE; pictures are numbered 0, 1, 2 ... in file order. The n1lib detector is not ported.
- Raw-plate AI frames (the AI returned the studio plate): at 96x54, the smallest mean difference to any plate frame is below 0.35 x the shot's median of that value. Such a file is never a candidate in any pass and never an end key. Source: `raw_all.py`. Seen once (shot 16 file 97, 0.01; all others at least 0.69).

**M2 First pass.** `prep_rg.py` with `RG_MODE=motion` and `walk3_rg.py` (method B). Region = pixels where the plate changes between t-1 and t+1: Gaussian sigma 2 of the max-channel difference > 12, dilated by an ellipse of 2*int(0.04*H)+1; under 500 pixels = the whole valid frame. Cost, walk, limits as in Appendix A. Only `B_action == KEEP` is certain; every other label is uncertain.

**M2b People.** Two rules, both fixed:
1. The person area is used when a body is found on at least 90 % of the real plate rows (full body shots had 100 %, all others at most 64 %). Otherwise People runs exactly as General and the status says "Body not visible enough. All movement used."
2. The area (union of the kept plate people's boxes, each grown by 0.5 x its height; max 4 people) limits the FIRST PASS region only: motion AND area, under 500 pixels or a row without a body = the motion region. M3 and M4 always use all movement. Source: `person_area.py` kind `wide`, `prep_rg.py` mode `pw`, `person2.sh`.

**M3 Check of certain frames.** `n10_verify.py` with `P2_VERIFY=1`: every certain frame is tested against its own AI file with the second-pass tiles. Block share > 0.20 makes it uncertain (`p2_stage.py relabel`, `BLOCK_ONLY=1`).

**M4 Second pass.** `n10_verify.py` without `P2_VERIFY` on the uncertain frames: candidates = every different picture from the left certain neighbour's to the right certain neighbour's, both included, with no cap; with only one certain neighbour, 3 pictures counted from it towards the open side; plus the picture of the frame's own first-pass file. Each picture is represented by its first file. Then tiles (Part A/B), silence and lag (Part C), neighbour warp check (Part E). The cluster veto and ghost test (C-bidir and D) are NOT used by the final decision and are not ported.

**M5 Final decision.** `p3_final.py`, exactly: a candidate passes when silence = no, lag = no, E does not fail and block share <= 0.20. The passing candidate with the smallest median lag wins; lags are compared rounded to 0.01 px, ties go to the lower file. A candidate without timing windows has lag 1e9; a candidate without a share fails. `no_oc_on_motion` is ignored. None passing, or no candidate data = INTERPOLATE. Then no-repeat: while two neighbouring keys hold the same or an earlier PICTURE, the one with the higher first-pass edge difference loses its key; the first and the last real frame never lose theirs.

**M6 Keys.** `p3_curve.py`. With `r = sourceRate / targetRate`:
1. Every KEEP row is a key at its whole AI file.
2. Rows between two keys are spaced evenly over PICTURES, then turned back into AI time: picture `i + x` (0 < x < 1) = last file of picture `i`, plus x. Where no duplicated file lies in between this is the plain straight line and needs no key. Where it differs from the straight line by more than 1e-6, that row gets its own fractional key (reference: shot 16 plates 11 and 89, shot 22 plate 11).
3. After the last KEEP row: one end key on the last REAL plate row at `r` pictures per row, limited to the last usable picture. If no usable picture is left, there is no end key, those rows hold the last one, and the analysis reports "No AI frame for plates A-B" (reference: shot 16 plate 100). Before the first KEEP row the same backwards, limited to picture 0.
4. Frozen plate rows never carry a key.
5. The check covers every real row from the first key to the last: the picture position must rise on each row. No key is removed for being on a straight line.

**M6b Existing controls.** Manual match: that row is a key at the user's frame, is never tested and never dropped; a neighbouring automatic key that would repeat or go backwards loses instead; two manual matches that contradict each other are an error naming both plates. Detect cuts (off by default): the existing shot split is kept and M1-M6 run inside each shot, so nothing is filled in across a cut. Keep whole Source frames changes MA2's own picture only, never the keys.

**M7 Line-up.** In General and Custom Mask when the checkbox is on. In People by itself: steps 1-3 always run; steps 4-6 run only when rule 1 of M2b holds, at least 80 % of AI frames are usable, and one of these is true: size differs by more than 2 %, position by more than 1 % of the picture height, start by more than 3 frames. Evidence: matching shots 18 and 19 measured size 0.992-0.997, 3 px, 1 frame; mismatched 11, 25, 32 measured 1.040 with 15 px, 27 frames, 0.831. The limits come from five shots and are constants, not controls.
1. Track: each frame is sent to the shipped pose worker as the full picture plus 9 half-size windows (3x3, 50 % overlap). Use 18 points (shoulders to feet), visibility > 0.5 and inside the picture (a missing `visibility` counts as 0), at least 9 usable points. Merge the same person found twice (mean distance under 0.25 of their height). Keep the 4 largest. Source: `mp_raw.py` (pictures), `mp_track.py`.
2. Start, size, position: for every start offset, one RANSAC similarity over all matched people; best score wins. Source: `mp_line.py`. An offset above 3 frames moves the slot table; smaller ones are left to the walk.
3. Follow: size fixed, position per AI frame from pose shape with position removed, smoothed by a robust local line (sigma 6 frames). Source: `mp_follow.py`. An AI frame is USABLE when a matched person exists and the mean pose-shape error is below 0.06 x the body height. Position follows only if at least 80 % of the AI frames are usable, else one fixed position from step 2.
4. Fine-tune: one global size/shift correction that maximises edge overlap in the moving area. Source: `refine.py`. It brought two different trackers to the same size (0.998 and 0.999) and within 0.5 px on shot 25; without it the shipped tracker was 1.6 % off.
5. The AI is warped with this for ANALYSIS ONLY (cubic, border = replicate; source `mp_apply.py`). The warp is never stored as an output, never shown and never written to a layer, knob or key.
6. Joint choice after the walk, real rows with a first-pass file only. Tracked AI frame of a plate row = inverse of `tb[k] = k/r + offset + slip[k] - trim`, with `tb` made non-decreasing. Candidates run from the lower of (today's pick, tracked - 2) to the higher of (today's pick, tracked + 2); a range wider than 8 keeps today's pick alone. Dynamic programming minimises edge difference (percent over the row's best, capped at 12) + 3.0 x |file step - plate step| between neighbouring rows; a backward step costs 1000. Source: `mp_witness3.py`.
7. If no start offset gives a fit, or under 30 % of AI frames are usable (step 3), the line-up is skipped, the normal analysis runs and the status says "No clear person to line up. Normal analysis used."
The 80 % and 30 % limits come from few shots (tight shots 20 and 44 had 20 % and 53 % usable frames). They are constants in `Limits.h`, not controls.

## 1.1 Binding project rules (copy into every brief)

- ROLES: orchestrator coordinates only. Implementer implements one task. Reviewer reviews/debugs, never the implementer of the same item. Verifier runs the named checks. An agent that finds a new unknown stops and reports; no discovery inside an implementation task.
- BUILDS: one build at a time per machine. Before ANY build run `pgrep -a 'cargo|rustc|zig|build-appimage|build-motion-align'` and stop (report, no waiting loop) if anything builds. Never fail a build: if a build fails, stop, report the exact error; never change build flags, linker settings or scripts to get past it; never restart from scratch. Compile errors in code the task itself wrote may be fixed in source and rebuilt incrementally (that is not a flag change). 15-minute ceiling for any build. Normal (non-release) configuration only; no AppImage, no installer, no `--release` packaging for this feature. Build trees live outside the repo (`~/.cache/shiftloom-ma-build/...`).
- NON-BUILD COMMANDS finish within 60 seconds; background watchers are forbidden; waits are at most 15 seconds. Exception: the verification runs of V1/V2 are bounded by their own stated limits and run in the foreground.
- COMMITS: `GIT_EDITOR=true git commit -m "..." -- <paths>`; one commit per task; DO NOT `git push`. Commit message ends with the attribution line the harness gives. Nothing outside the task's file list is committed.
- DELETIONS: never delete a file or folder without the user approving the exact path list. This plan deletes nothing.
- AE and Nuke PARITY is mandatory; never ask.
- NO TESTS, fixtures, probes, harnesses or sweeps in the repo, and none proposed beyond the verification the user asked for (CLI run vs approved CSVs, V1/V2). Comparison uses plain `diff`/`cut` on the CSVs; no comparison script is written into the repo.
- SEARCH BOUNDARY: search only inside REPO and PROTO. Never `find /`, never the home directory, mounts, NAS or other projects. Skip `third_party/` and `docs/history/`. Do not write to `/mnt/Projects`. Client media and client results never enter the repo.
- REVIEW LIMITS: this plan has had its one review (on r2). Final code gets at most three review rounds (T17).
- UI/TESTING: any agent that touches the app (AE, Nuke) needs the user-approved inline procedures (exit the app, close dialogs, accept/reject dialogs, mouse use) written out in its brief, and must never close the app while any generation/task runs. T18 is BLOCKED until such a brief is approved.
- ACCURACY OVER SPEED: decisions at full source resolution; small proxies only for rough search. Wall-clock speed is reported, never a reason to change a decision.

## 2. Design

**D0 One entry.** `twopass::run(input, cancel, progress)` returns one row per plate frame: `kind` (KEEP, FILL, FROZEN, NO_AI), `aiTime` (always set and inside the AI range), `key` (yes/no), `share`, `reason`. Everything downstream reads only this.

**D1 Where the code lives.** New `engine/twopass/` in `shiftloom_ma_engine` (OpenCV only, no host types, no disk): `Limits.h`, `Frames`, `Oc`, `FirstPass`, `SecondPass`, `Keys`, `LineUp`. `LineUp` takes plain point lists and pictures; it does not open the pose worker. The worker call stays in `engine/perf` (People.cpp already has it). One implementation is linked by CLI, AE and Nuke, so parity is by construction. FastSolve, Reconstruction and refineTiming stay for their other users.

**D2 Correlation on CPU.** `r10gpu.score()` is ported with `cv::matchTemplate(TM_CCORR)`; no new dependency. The two OpenCV/SciPy calls the plug-in does not have are written out in `LineUp.cpp`: a similarity RANSAC (2-point samples, fixed seed, threshold and iterations of Appendix C, least squares on the inliers) instead of `estimateAffinePartial2D`, and a Nelder-Mead simplex instead of `scipy.optimize.minimize`. calib3d is not added. Their numbers may differ in the last digits; T12 states the allowed difference. Full resolution is kept. Rows run in parallel on the engine's existing worker threads. Caches are bounded and sized from the existing memory budget; results never depend on cache size.

**D3 Weights.** An optional canvas weight plane `W_t`. First pass region = motion region AND `W_t >= 0.5` (under 500 pixels: the motion region alone). Custom Mask: the user's mask, also for the second pass (a tile counts only if its centre has `W_t >= 0.5`). People: M2b, first pass only. General has none. The old People cost (`PeopleCost`) is no longer used.

**D4 Result record.** `perf::Recipe` gets two fields: `keyed` (bool) and `keyTime` (double, AI time). The record's existing donors, weight, tier and `samples.rows` stay filled for EVERY row, so old readers and bounds checks hold:
| Row | `keyed` | donors / sample | tier | flagged |
|---|---|---|---|---|
| KEEP, Manual match | yes, whole file | Direct, that file | 2 | no |
| FILL inside, no key | no | fractional engines: Between `floor, floor+1, fraction` of `aiTime`; whole-picture engines: Direct, nearest file | 4 | yes |
| FILL with its own key (M6.2, end key) | yes, `aiTime` | as the row above | 4 | yes |
| FROZEN, NO_AI | no | Direct, the file of the nearest key | 5 | yes |
`keyTime` is stored as donor position, like `donor.ordinal` today; T0.3 fixes the mapping. `timingRevision = 2` marks the new path at all three writers (F15). Rows of revision 0 and 1 and all Face/Lips rows are exported exactly as today. `lineUp` enters the settings and, only when on, the `timingKey` text (old keys stay valid). Switching it makes the analysis stale, as changing the mode does today. No size or position goes into the record.

**D5 Keys.** `Keys::build` makes the list once, inside `twopass::run`. Hosts write exactly the rows with `keyed`, at `keyTime`, linear; they compute nothing. `Keys::build` checks M6.5 before returning; a violation is an analysis error with a message, never a silent write. Nuke `shiftloomRows` gets two more columns (`keyed`, `keyTime`); `native.py` accepts a sparse mapping and sets its keys linear.

**D6 The control.** One checkbox under the Analysis choice, label "Line up by body tracking", default off, for General and Custom Mask; greyed in People (it decides by itself), Face and Lips, tooltip "Use when the AI video has a different size, framing or start than the plate. Changes timing only." AE: a new parameter at index 46 (`kParamCount` 47), existing indices and disk IDs unchanged. That a saved project opens with the added parameter at its default is checked in T18. Nuke: one `Bool_knob` `line_up` beside `analysis`. Disabled in Face and Lips. If the pose model is missing, the existing message "People needs the pose model. Run setup." is reused with "Line up" in place of "People".

**D7 Pixels and rates.** The CLI decodes like `ma2lib.decode` and is the exact reference path. Hosts give linear float; T0.2 fixes the one encode to 8 bit. Rate mapping `file = floor(slot * sourceRate / targetRate + 1e-9)`.

**D9 One timing for every engine.** General, People and Custom Mask take their timing from `twopass::run` with EVERY engine, in AE and Nuke, "Warp / blend" and "Automatic" included, so the keys never depend on the engine. With an engine that only shows whole pictures, MA2's own picture on a FILL row is the nearest AI frame; the Retimer makes the final picture. Face and Lips keep their route.

**D10 Several trackers.** A pool of N equal worker processes for the pose AND the face worker: `N = clamp(logical cores / 4, 1, 8)`, lowered so the pool stays inside the existing memory allowance (a worker counts with its measured size, T10). Frames are handed out in order and the answers are put back in frame order before anything reads them, so every later step sees exactly today's sequence. Picture reading from the host stays on the calling thread and continues while workers run (at most 2N pictures waiting). The worker scripts, models and protocol are unchanged. Cancel or an error stops every worker; the existing "worker exit" guarantee holds for each. Face/Lips matching (`Follow`, `Timing`) is not edited.

**D11 Tracking is kept.** Body and face answers are kept in memory for the open project, keyed by picture digest + model digest + window layout, so changing Face to Lips, the checkbox or a Manual match does not track again. No new files on disk.

**D8 Verification.** CLI command `two-pass` writes `shotNN_first.csv`, `shotNN_keys.csv`, `shotNN_retimer_time.csv` (the column layouts of `results-ref`) and `shotNN_pass2.txt` into `PROTO/results-cli/` only; `--line-up --poses FILE` reads the tracked points in `PROTO/results-ref/lineup/posesNN.json` so the port can be compared without the tracker. Comparison is plain `diff`. Nothing goes into REPO as a test.

## 3. Execution order and gates

1. Debug/investigation gate: T0.1-T0.5 (read-only) and T0.6 (reference check). Solution review gate: done, section 7; user approval of this revision comes before T0.1. 2. Implementation, sequential: T1-T4, T5, T6-T8, T9, T10, T10b. 3. First normal CLI build: T11. 4. Verification: T12 (both modes). 5. Integration: T13, T14, T15, then T16 (control). 6. Independent final review: T17 (at most 3 rounds). 7. Host verification: T18.

## 4. Tasks

Owners follow the project role table. Each implementation brief carries section "Binding project rules", the exact files, the prototype lines and the DONE/FAIL below. Only the named verification owner ticks a box.

### Wave 0: prerequisites

- [ ] **T0.1 Weighting and routing inventory.** Owner: Reviewer. Purpose: fix where a canvas-resolution weight plane for Custom Mask and People comes from and confirm Face/Lips routing. Scope: `engine/perf/Dispatch.cpp` `solveFast` lines 1202-1480 (mask planes, `needGuidance`, `peopleCost`, canvas helpers :970-1150), `engine/perf/People.h/.cpp`, `engine/perf/Canvas.h/.cpp`, `engine/perf/Follow.cpp`, `engine/perf/Face.cpp`; AE side `after_effects_ma2/MotionAlign2AE.cpp` 641 (popup), 822-839, 897-923 (mode mapping). Actions: list, per mode, the function that yields the per-row region input, its resolution and type; state whether a canvas-resolution plane exists or the exact function to re-project the same input; confirm Face/Lips are only reachable through `solvePerformance`; confirm a request without a per-row canvas can be refused or left on the old path. Check: every statement carries file:line. Deliverable: `PROTO/briefs/ma2-two-pass-T0.1.md`. DONE: one table row per mode (General, People, Face, Lips, Custom Mask) with function names and lines, and a yes/no on "canvas plane exists". FAIL/stop: a mode whose input cannot be traced to a function; report to the orchestrator. Next gate: T5, T13.
- [ ] **T0.2 Pixel path.** Owner: Reviewer. Purpose: define the single host-picture-to-8-bit-RGB encode and the placement convention. Scope: `engine/perf/Images.h/.cpp` (`buildAnalysisQ8`), `engine/perf/Canvas.cpp` (`project`, :160), `engine/perf/Mode.h` (`Affine2`, `Placement`), `ma2lib.py:place_matrix` and `place_ai`. Actions: state the transfer function relation between the host's linear float and the file's 8-bit code values (what AE/Nuke linearised with) and the encode that inverts it; prove the `+0.5(s-1)` index form equals Mode.h's centre convention for scale/anchor/position; state how validity (`>=250` of a linear-warped 255 plane) maps; state any case the host path cannot reproduce the prototype 8-bit exactly (Q16 rounding, clipping, alpha) and what is reported. Deliverable: `PROTO/briefs/ma2-two-pass-T0.2.md`. DONE: one named encode function, the matrix conversion in algebra, and a list of at most five deviations. FAIL/stop: transfer function cannot be determined from the code; ask the orchestrator, do not choose. Next gate: T2.
- [ ] **T0.3 Rate, donor and row mapping.** Owner: Reviewer. Purpose: fix `slot p` to donor and Target row to tick for AE and Nuke. Scope: `engine/perf/Dispatch.cpp` (`legacyDonors` ~1113-1127, `targetNative` :1185, `fastInputs` ~1158), `engine/perf/Coverage.h/.cpp`, `engine/perf/Features.h` (`Timeline`, `DonorTable`), `after_effects_ma2/MotionAlign2AE.cpp:3040-3108` (`compTime`, `tg.k0`, `frameIndex`), hold-after handling (`PerformanceOptions.holdAfter`, Timing.h:20). Also: where Manual matches, Detect cuts and Keep whole enter today (F16) and the exact place each rule of M6b is applied. Actions: write the function `slot(row) -> tick` and `file(slot)` for 24->25 and 25->25, which donor-table index equals the AI file index, what `donor ordinal` in `exportRetime` is (AI file frame number vs table position), how Hold After and a user-limited Target range interact with "frozen/real rows". Deliverable `PROTO/briefs/ma2-two-pass-T0.3.md`. DONE: formulas verified on shot 14 (24 fps AI, comp 25 fps) and shot 16 (25->25) numbers from `ma2lib.SHOTS`. FAIL/stop: ordinal vs file index ambiguous. Next gate: T5, T8, T14.
- [ ] **T0.4 Nuke and AE data flow.** Owner: Reviewer. Purpose: the exact edit sites for D4, D5 and D9. Scope: nuke/Plugin.cpp 454-480, 630-660, 1350-1400, 1438-1700, 1815-1840; nuke/MotionAlignNuke.cpp `evaluatedFastRecord`, record read/write :1086-1137, 1330-1450; nuke/Shiftloom/native.py `motion_mapping`, `retimer_times`, `place_retimer`, `auto_retimer`; engine/perf/Analysis.cpp record read/write; AE `ExportRetime.inl`, `PanelAction.inl`, `MotionAlign2AE.cpp` 786-1000, 1637, 2296-2369, 2885, 3040-3108. Actions: list the sites that write or read recipes, `samples.rows`, tier, `flagged` and revision; list what the Nuke "Warp / blend" view needs so D9 holds (its route at :644 and its renderer); name the Nuke Python call that sets curve keys linear, with the file in the Nuke 17.1 docs; state how the Nuke Range choice (Target, Source, User Defined) maps a sparse key list. Verification: every statement has file:line. Deliverable `PROTO/briefs/ma2-two-pass-T0.4.md`. DONE: one list of edit sites each for T13, T14, T15 and T16. FAIL/stop: D4 or D9 cannot be met at a site; report that site and what blocks it. Next gate: T13.
- [ ] **T0.5 Build commands.** Owner: Verifier (no build is run). Purpose: record the exact normal-build commands. Scope: `docs/BUILD.md`, `CMakeLists.txt` options (:4 `SHIFTLOOM_MA_BUILD_CLI`), `cmake/EngineFollowPerformance.cmake`, `scripts/build-nuke-linux.sh`, `docs/notes/kamino-ae-build-recipe.md`. Actions: write (a) a CLI configure+build command into `~/.cache/shiftloom-ma-build/cli` (BUILD_CLI ON, Nuke/AE OFF, OpenCV_DIR as in the Nuke script), (b) the Nuke script line, (c) the Kamino-3 AE recipe summary, each with disk-space and tool checks and the `pgrep` guard; confirm `shiftloom_ma_engine` needs no Rust bridge for the CLI target. Deliverable `PROTO/briefs/ma2-two-pass-T0.5.md`. DONE: three command blocks plus expected artefact names. FAIL/stop: the CLI target needs components not available (report exact missing item). Next gate: T11.
- [ ] **T0.6 Reference check.** Owner: Verifier. Purpose: confirm that `PROTO/results-ref` is a run of exactly section 1. The run exists (section 0.2); nothing is run again. Inputs: `results-ref/`, `results-ref/scripts`. Scope: read PROTO only. Actions: [ ] 15 shots have first, labels, keys and time files; [ ] read `walk_rg.py`, `walk3_rg.py`, `n10_verify.py` (all `REF` branches), `p3_final.py`, `p3_curve.py` against M1-M6 and the `mp_*`/`refine.py` scripts against M7; [ ] every constant in the scripts is in Appendix A-C. Verification owner: Reviewer. Deliverable: `PROTO/briefs/ma2-two-pass-T0.6.md`. DONE: no difference between scripts and section 1. FAIL: a difference; stop, the planner corrects the text (the scripts are the truth). Next gate: T1, T12.

### Wave 1: foundation

- [ ] **T1 Limits.** Owner: Implementer. Files: new `engine/twopass/Limits.h`. Purpose: every constant of section 1 and Appendix A, B and C, each with its source line. Inputs: none. Actions: [ ] one named constant per value, grouped by step; [ ] source file and line beside each; [ ] helpers for `w_small`, `w_large`, `N_oc`, `margin` and the H/1080 scale. Verification: Reviewer compares each value with its source. Deliverable: commit. DONE: every value present once. FAIL: a value missing, changed or invented. Next gate: T2.
- [ ] **T2 Frames.** Owner: Implementer. Files: new `engine/twopass/Frames.h/.cpp`, `CMakeLists.txt`. Purpose: M1. Inputs: T1, T0.2. Actions: [ ] 8-bit plane and cubic placement; [ ] the three luma forms, gradients, `blockP99`; [ ] frozen rows, picture groups, raw-plate files (M1); [ ] bounded cache, cancel check per frame. Verification: Reviewer reads against the cited scripts. Deliverable: commit. DONE: each function names its source line. FAIL: a formula reinterpreted. Next gate: T3.
- [ ] **T3 Oc.** Owner: Implementer. Files: new `engine/twopass/Oc.h/.cpp`, `CMakeLists.txt`. Purpose: `r10gpu.score()` on CPU (D2). Inputs: T1. Actions: [ ] doubled-angle field; [ ] masked normalised correlation with `matchTemplate`; [ ] gates and regulariser; [ ] peak and sub-pixel step; [ ] parallel rows, cancel check. Verification: Reviewer, line by line against r10gpu.py:30-60. Deliverable: commit. DONE: same window sizes, gates, border rule and sub-pixel peak. FAIL: a step with no source line. Next gate: T4.
- [ ] **T4 Keys.** Owner: Implementer. Files: new `engine/twopass/Keys.h/.cpp`, `CMakeLists.txt`. Purpose: M5 no-repeat, M6 and D5. Inputs: T1; picture groups, raw flags, frozen flags and rates as plain arrays; the first-pass edge difference as a callback `edge(row, file)`, so this file does not depend on T5. Actions: [ ] no-repeat; [ ] picture spacing and back to AI time; [ ] start and end key; [ ] manual matches (M6b); [ ] final check. Verification: Reviewer. Deliverable: commit. DONE: no-repeat on pictures, first and last real row rule, start/end keys, FROZEN and NO_AI rows never keyed, M6.5 checked, fractional keys exactly where M6.2 asks. FAIL: any path that can return equal or falling AI time. Next gate: T5.

### Wave 2: first pass

- [ ] **T5 First pass.** Owner: Implementer. Files: new `engine/twopass/FirstPass.h/.cpp`, `CMakeLists.txt`. Purpose: M2 and M2b. Inputs: T2, T0.1, T0.3. Actions: [ ] motion region, D3 and the two People rules; [ ] cost table; [ ] walk3 method B with all branches (KEEP, MOVE, SLIP, FLAG, BACK-NEW, BACK-CUT, NO-AI-FRAME), both walks with a fresh `Level`. The render reference in prep (`RC`, `RW`, colour fit) is not ported. Verification: Reviewer. Deliverable: commit. DONE: labels are complete after the walk, the edge cost per (row, file) is available to T4 and T9. FAIL: a branch merged or dropped. Next gate: T6.

### Wave 3: check and second pass

- [ ] **T6 Tiles.** Owner: Implementer. Files: new `engine/twopass/SecondPass.h/.cpp`, `CMakeLists.txt`. Purpose: Part A and B of `n10_verify.py` (grid, shared area, moving tiles, flow, both correlation directions). Inputs: T3, T5. Actions: [ ] grid and shared area; [ ] moving tiles and flow; [ ] correlation both ways; [ ] the five grids per (row, file). Verification: Reviewer. Deliverable: commit. DONE: per (row, file) the grids `tt, ta, at, vta, vat`. FAIL: a literal not from `Limits.h`. Next gate: T7.
- [ ] **T7 Block rule and check of certain frames.** Owner: Implementer. Files: `SecondPass.h/.cpp`. Purpose: M3 with `p2_apply.thick`. Inputs: T6. Actions: [ ] `thick` on the five grids (Appendix B); [ ] run every certain frame against its own file; [ ] relabel above 0.20. Verification: Reviewer. Deliverable: commit. DONE: every certain frame is tested against its own file; share > 0.20 makes it uncertain. FAIL: a certain frame skipped. Next gate: T8.
- [ ] **T8 Candidates and decision.** Owner: Implementer. Files: `SecondPass.h/.cpp`. Purpose: M4 (silence, lag, Part E) and M5, public `runSecondPass(input, cancel, progress)`. Inputs: T7, T4, T0.3. Actions: [ ] candidate list of M4; [ ] silence; [ ] lag; [ ] Part E both sides; [ ] choice of M5; [ ] call `Keys::build`. Verification: Reviewer. Deliverable: commit. DONE: output is KEEP file or INTERPOLATE per row with reasons. FAIL: the cluster veto or ghost test is present, or a rejected pick falls back outside the passing list. Next gate: T9.

### Wave 4: line-up

- [ ] **T9 Line-up maths.** Owner: Implementer. Files: new `engine/twopass/LineUp.h/.cpp`, `CMakeLists.txt`. Purpose: M7 steps 2-7 from point lists and pictures. Inputs: T2, T5. Actions: [ ] similarity RANSAC (D2); [ ] offset search; [ ] follow; [ ] simplex fine-tune with the start grid, steps, tolerances and cap of Appendix C; [ ] usable share and skip rule; [ ] mismatch test for People; [ ] joint choice. Verification: Reviewer. Deliverable: commit. DONE: returns slot offset, internal warp per AI file, tracked time per plate frame, used/skipped with reason; same input gives the same output. FAIL: the warp is reachable from any output type, or a random result. Next gate: T10.
- [ ] **T10 Tracker pool.** Owner: Implementer. Files: new `engine/perf/TrackerPool.h/.cpp`, `engine/perf/People.h/.cpp`, `engine/perf/Worker.h/.cpp` only if the pool needs it, `cmake/EngineFollowPerformance.cmake`. Purpose: D10 and D11 for the pose worker, and M7 step 1. Inputs: F11. Actions: [ ] pool of `PoseSession`s with in-order results; [ ] worker memory measured and counted; [ ] full picture plus 9 windows; [ ] points back to canvas pixels; [ ] merge and keep 4; [ ] kept answers; [ ] cancel and error stop all workers. Verification: Reviewer. Deliverable: commit. DONE: same answers for 1 and N workers on the same frames; worker failure is an error, "nobody found" is not; no worker left after cancel. FAIL: the Python worker or the model is changed, or an answer depends on N. Next gate: T10b.
- [ ] **T10b Faster Face and Lips tracking.** Owner: Implementer. Files: `engine/perf/Face.h/.cpp`, `engine/perf/Shots.cpp` (`collectShots` loops). Purpose: D10 and D11 for the face worker. Inputs: T10. Actions: [ ] pool of `FaceSession`s; [ ] `follow->push`, cut detection and veto run in frame order on the ordered answers; [ ] reading continues while workers run; [ ] kept answers; [ ] cancel stops all. Verification: Reviewer; in T18 the keys of one Face and one Lips shot before and after are compared. Deliverable: commit. DONE: order of `push` calls and their data unchanged. FAIL: any edit in `Follow.*`, `Timing.*` or `bridge/src/align.rs`, or a key that differs. Next gate: T11.

### Wave 5: CLI and verification

- [ ] **T11 CLI and first build.** Owner: Implementer. Files: `cli/MotionAlignCli.cpp`, `CMakeLists.txt`. Purpose: D8. Inputs: T8, T9, T10, T0.5. One normal incremental build after the process and disk checks. Actions: [ ] process, disk and tool checks; [ ] command `two-pass` with D8 outputs; [ ] `--line-up --poses`; [ ] one incremental build. Verification: Verifier runs `two-pass --help`. Deliverable: commit and build output. DONE: build passes, help prints. FAIL: a build error outside the code this task wrote, or one that needs a flag, linker or script change: stop and report the exact text. Next gate: T12.
- [ ] **T12 Port equals reference.** Owner: Verifier. Purpose: compare the CLI with T0.6. Inputs: T11, T0.6. Actions: [ ] 12 shots without line-up; [ ] 11, 25, 32 with line-up and the exported poses; [ ] People on 18, 19, 11, 25, 32 against `results-ref/person` (the mismatch test must line up 11, 25, 32 and leave 18, 19); [ ] `diff` first, keys and retimer_time files against `results-ref`; [ ] for 11, 25, 32 also compare the line-up: same start offset, size within 0.002, position within 1 px; [ ] record run time per shot. Each shot is its own foreground command with a 60 s limit; a shot that does not finish is reported with its time, not retried. Verification owner: Reviewer. Deliverable: `PROTO/results-cli/diff.txt`. DONE: every `diff` is empty, or each differing frame is listed with the value that tipped it and shown to the user as a picture, and the user has accepted the list. FAIL: crash, refusal, non-rising time, or an unexplained difference. Next gate: T13.

### Wave 6: integration

- [ ] **T13 Dispatch.** Owner: Implementer. Files: `engine/perf/Dispatch.cpp` (`solveFast`), `engine/perf/Dispatch.h` (`Settings.lineUp`), `engine/perf/Analysis.h/.cpp` (D4 fields), `engine/perf/Reuse.cpp` (`timingKey`). Purpose: General, People and Custom Mask use `twopass::run`; D3, D4, M6b. Inputs: T12, T0.1-T0.4. Actions: [ ] replace `fastSolve` + `refineTiming` + `spreadRepeats`/`limitFastStalls` for these modes with `twopass::run`; [ ] fill recipes and samples by the D4 table; [ ] People always, and the other two modes with `lineUp`, track through T10 and call T9; [ ] People rules M2b; [ ] manual matches and the shot split; [ ] notices (M6.3, M7.7); [ ] `timingRevision = 2`. Verification: Reviewer; one normal Nuke build. Deliverable: commit. DONE: build passes; progress and cancel work through every stage; a record of revision 1 still loads; Face/Lips code is untouched. FAIL: a change in Follow code, or size/position in the record. Next gate: T14.
- [ ] **T14 AE keys.** Owner: Implementer. Files: `after_effects_ma2/ExportRetime.inl`, `after_effects_ma2/MotionAlign2AE.cpp` (recipe text line `key=<AI time>`, revision at :2885). Purpose: write exactly the keyed rows. Inputs: T13, T0.4. Actions: [ ] write `key=` for keyed rows of revision 2; [ ] export only those rows at that value; [ ] leave the export of older records as it is. Verification: Reviewer reads the diff. Deliverable: commit. DONE: KEEP rows, M6.2 rows and start/end keys only; LINEAR unchanged. FAIL: a key on any other row. Next gate: T15.
- [ ] **T15 Nuke keys.** Owner: Implementer. Files: `nuke/Plugin.cpp` (`shiftloomReadMapping`, the route at :644, revision at :1624), `nuke/MotionAlignNuke.cpp` only where T0.4 names it, `nuke/Shiftloom/native.py`. Purpose: the same list, linear, and D9. Inputs: T13, T0.4. Actions: [ ] two new columns in `shiftloomRows`; [ ] sparse mapping in `motion_mapping`/`retimer_times` for all three Range choices; [ ] linear keys; [ ] "Warp / blend" takes the evaluated route. Verification: Reviewer. Deliverable: commit. DONE: no per-frame keys for revision 2; every engine gives the same keys. FAIL: default interpolation left on the keys, or an engine that still uses the old timing. Next gate: T16.
- [ ] **T16 The checkbox.** Owner: Implementer. Files: `after_effects_ma2/MotionAlign2AE.cpp/.h`, `nuke/Plugin.cpp`. Purpose: D6 and the status text of M7.7. Inputs: T13, T14, T15. Actions: [ ] AE parameter 46, read in `readOptions`, part of the stale check, disabled in People, Face and Lips (:786-1000, :1637); [ ] Nuke knob, the same; [ ] pass the pose setup when it is on (AE :2606, Nuke :1500). Verification: Reviewer; one normal Nuke build here and one normal AE build on Kamino-3, one after the other. Deliverable: commit and build outputs. DONE: both builds pass; default off; existing parameter IDs unchanged; nothing else in the layout moves. FAIL: an existing ID or order changes, or any other control appears. Next gate: T17.

### Wave 7: review and host check

- [ ] **T17 Independent final review.** Owner: Reviewer who wrote none of it. Purpose: confirm the code does what this plan says. Inputs: the commits of T1-T16, T12's `diff.txt`. Scope: the exact diff against sections 0-2 and each DONE/FAIL. Actions: [ ] read the diff; [ ] check each constant against Appendix A-C; [ ] check that Face/Lips code is unchanged; [ ] list findings with severity. At most three rounds, then remaining findings are fixed once and built once. Verification owner: the same Reviewer. Deliverable: findings with dispositions. DONE: no open blocking finding. FAIL: a blocking finding is still open after that; report it to the user. Next gate: T18.
- [ ] **T18 Host check.** Owner: Verifier. Purpose: see the keys arrive correctly in After Effects and Nuke. BLOCKED until a testing brief with full inline procedures exists (exit the app, close, accept and reject dialogs, mouse use, never close the app while anything runs); AE needs the user connected to Kamino-3. Inputs: T17. Actions: [ ] shot 19 without the option in AE and Nuke; [ ] shot 25 with the option in both; [ ] shot 32 in People in both; [ ] one Face and one Lips shot: keys before and after equal, time before and after written down; [ ] open a project saved before this change and check its settings; [ ] one Manual match in both; [ ] read the Retimer keys back; [ ] screenshot the panel. Verification owner: orchestrator tracks evidence, the user judges the picture. Deliverable: key lists and screenshots. DONE: AE and Nuke lists are identical to each other, keys linear, no layer position or scale changed; differences from the CLI lists are listed with their cause (T0.2). FAIL: AE and Nuke differ, or a repeat or backward step. Next gate: user.

Overall DONE: every box ticked by its verification owner and no FAIL, BLOCKED or INCOMPLETE left. A passing build alone is not DONE.

## 5. Not in this plan

Face and Lips matching; line-up for shots without a visible person; position or scale keys; the doubled foot in shot 32; a release build.

## 6. Questions for the user

None. The user's earlier answers settle r1's Q1 (no key) and Q2 (Face and Lips unchanged).

## Appendix A. Constants (verbatim sources, to be copied into `Limits.h`)

From `results-ref/scripts/limits.json` (copy of `results-pass2v6/limits.json`):
- part_a: `small_tile_frac_H 0.045`, `large_tile_frac_H 0.090`, `tile_stride_px 24`, `shared_oc_sigma 1.2`, `shared_oc_nf 0.020`, `shared_cmin 0.50`, `shared_max_r_px 3.0`, `diff_blur_ksize 5`, `diff_mad_mult 4.0`, `diff_mad_scale 1.0`, `diff_floor_u8 4.0`, `changed_within_windows 2.0`, `dilate_window_sizes 1.0`, `dilate_mode kernel_diameter_equals_1_window`, `timing_min_changed_tile_frac 0.10`, `dis_preset MEDIUM`, `timing_min_flow_px 1.0`.
- part_b: `oc_wf [0.045, 0.090]`, `oc_sigma [1.2, 2.0]`, `oc_nf 0.020`, `cmin_fine 0.50`, `use_coarse false`.
- part_c: `loc_allowance_px_1080p 3.0`, `timing_allowance_frac 0.25`, `abs_ceil_min_px_1080p 6.0`, `abs_ceil_frac 0.50`, `min_usable_frac 0.50`, `frame_lag_max_frac 0.30`, `frame_lag_max_px_1080p 2.0`, `min_independent_windows 6`, `independent_sep_grid_steps 2`, `bidirectional true`, `bidirectional_require_both true`, `bidirectional_overlap_windows 1.0`.
- part_d: `alpha_min 0.2`, `alpha_max 0.8`, `residual_ratio_max 0.35`, `min_neighbor_diff_rms 5.0`, `min_connected_tiles 2`, `clusters_only true`.
- part_e: `max_gap_frames 4`, `fb_base_px 1.5`, `fb_flow_frac 0.05`, `grad_blur_sigma 1.0`, `ref_multiplier 1.5`, `side_mode better_side_separate`, `broken_side_ref_ratio 2.0`, `allow_single_side true`.
- selection: `rank_passing_by median_along_px_then_part_e_ratio`.
Derived (n7:144-152): `w_small = round(0.045*H) | 1`, `w_large = round(0.090*H) | 1`, `N_oc = round(0.020*H)`, `margin = max(w_small//2 + N_oc + 3, w_large//2 + 2)`; pixel limits scale by `H/1080`.

First pass (walk.py:11-20, walk3.py:7-9, prep.py:12-16, r3lib.py:4-6): `kappa 0.10`, `rho 0.85`, `level_n 25`, `level_floor 1.3` (and `2.0*median` while fewer than 8 values, `3*1.4826*MAD`), `eps 0.02`, `MARGIN_MULT 2.0`, `SHIFT_RANGE 10`, `BAND 16`, 500-pixel region minimum (prep.py:36), `FREEZE_THR 2.0`, `BLK 16`, duplicate threshold 2.0 (r3lib.py `ai_roots`, same `FREEZE_THR`), Gaussian sigma 1.0, Sobel ksize 3, gradient divisor 4.0, luma weights 0.2126/0.7152/0.0722. OC (r10gpu.py:6 and `score()`): `EPS 3.0`, `PAD 3`, nrg gate 0.02, mask threshold 0.0625, `0.05*nt` regulariser, peak exclusion radius `rr = max(3, int(0.08*w))`, 5x5 max-pool of the mask.

Also M1/M5: frozen box 25x25 below 6; duplicate box below 50; raw plate 96x54, 0.35 x median; block cut 0.20, opening 5x5; lag compared at 0.01 px.

Not used and not ported: the per-patch tables `PC`, cost walk D, the render reference (`RC`, `RW`, colour fit); `part_d` (all), the bidirectional cluster values of `part_c`, `BAND 16` and `FREEZE_THR 2.0` for the plate (still used for AI duplicates).

## Appendix B. Block rule

bad tile = moving tile AND (fails plate-to-AI OR fails AI-to-plate OR no valid match either way). Open with a 5x5 square, take the largest 8-connected area, divide by the number of moving tiles. Above 0.20 = INTERPOLATE. Source: `p2_apply.py` (`thick`), `p3_final.py`.

## Appendix C. Line-up constants (source in `results-ref/scripts`)

- Tracking (`mp_track.py`): full picture + 3x3 half-size windows at quarter steps; at most 8 people per picture; visibility > 0.5; at least 9 of 18 points; duplicate below 0.25 x height (mean of the 12 body points 5-16); a window result ranks 0.5 point below the full picture; keep the 4 largest. Point map: the `IDX` table; big toe doubles as small toe.
- Start, size, position (`mp_line.py`): offsets from -15 to `max(15, plateFrames - aiFrames/r + 15)`; at least 60 % overlap; at least 30 point pairs; first 2 plate people against all AI people; RANSAC threshold 0.03 x median body height, 3000 iterations, confidence 0.999; score = sum of `max(0, 1 - error/threshold)` per AI frame used.
- Slot table moves only for an offset above 3 plate frames (`mp_apply.py`).
- Follow (`mp_follow.py`): size = step-2 size x {0.96, 0.98, 1, 1.02, 1.04}; time window +-6; person gate 0.5 x height; missing cost 60, capped at 50 for the size choice; slip cost 3 px per frame; usable below 0.06 x height; weights `1/(error+2)^2`; local line sigma 6, 6 rounds, weight `1/(1+(e/4)^2)`, slope damping 1e-3.
- Fine-tune (`refine.py`): 14 AI frames evenly from 3 to last-3; motion region sigma 2, above 12, dilated 25x25, at least 800 px; gradient on luma blurred by 1.5, Sobel 5; best of +-2 AI frames; median over frames; start grid size {-2, 0, 2} %, x and y {-5, 0, 5} px; simplex steps 0.8 % and 2.5 px, tolerance 0.03 and 1e-4, 70 iterations.
- Joint choice (`mp_witness3.py`): +-2, range cap 8, percent cap 12, 3.0 per frame, backward 1000.
- Limits: follow from 80 % usable, skip under 30 %.

## 7. Review dispositions (single review, 2026-12-18)

| # | Finding | Disposition |
|---|---|---|
| 1 | Start key, end key and the rising check undefined; 24/25 hardcoded | Accepted. M6 rewritten, `p3_curve.py` takes the rate from the shot |
| 2 | The same picture can still appear twice | Accepted and confirmed (shots 16 and 22, plates 11-12). Fixed in the scripts by picture groups; dropping the key alone was not enough, so M6.2 spaces by picture. All 15 shots rerun |
| 3 | Removing collinear keys has no source | Accepted. Removed |
| 4 | Tie, rounding and empty-area rules missing | Accepted. M5 |
| 5 | Candidates are not capped at 5 | Accepted. M4 |
| 6 | No script implements the new rules; "usable" undefined | Accepted. Scripts patched and run (`ref.sh`), reference exists; usable defined in M7.3 |
| 7 | calib3d and SciPy missing; M7 constants missing | Accepted. D2 (own code, no new library), Appendix C, M7.6 |
| 8 | What each row type carries; Nuke "Warp / blend" bypass | Accepted. D4 table, D9 |
| 9 | Missing call sites and tasks | Accepted. T13-T16, F14, F15, F17; `edge` callback in T4 |
| 10 | Action checklists missing; T11 FAIL conflict | Accepted |
| 11 | Citations, duplicate statistic, absent `visibility` | Accepted |
| 12 | OC extras and unused items | Accepted. Appendix A |
| - | Found while correcting: Manual matches, Detect cuts and Keep whole steer timing today and were not covered | Added. F16, M6b |

## 8. Changes from r2 to r3 (user, 2026-12-18)

| Asked | Where |
|---|---|
| People lines up by itself when there is a mismatch | M2b, M7, D6, T5, T9, T13 |
| Several trackers at once for People, Face, Lips and the option | D10, D11, T10, T10b |
| Test People on the user's shots first | done, section 0.2; the area now serves the first pass only and only with a visible body |
