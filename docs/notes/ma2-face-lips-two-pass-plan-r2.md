# MA2 Face and Lips on the two-pass timing: plan r2

Date 2026-12-18. This document plans; it changes no code. Planner: Sonnet. Status: reviewed, USER APPROVED 2026-12-18 ("yes, start on both, Face and Lips first"). r2 applies the one review of r1 (dispositions at the end); no further review round. REPO = `/home/npittas/.t3/projects/shiftloom-motion-align`; PROTO = the private test folder `/home/npittas/.t3/projects/ma2-precision-test` (not git). Method and code reused: `docs/notes/ma2-two-pass-plan-r4.md` ("r4"). All file:line below were read on 2026-12-18 in this repo.

User decision (After Effects and Nuke): Face and Lips use the same two-pass method as General, limited to the face (Face) or the mouth area (Lips); live difference picture; same clean keys; whole picture on frames without a face. General, People and Custom Mask stay byte-identical. Old saved Face/Lips projects keep opening and exporting their keys.

## What the user will see (plain words)

- Face and Lips find the AI frame with the same method as General, but only look at the face (Face) or the mouth (Lips). Where no face is found on a plate frame, the whole picture is used on that frame.
- The old Face/Lips timing (up to 7 frames ahead, creeping on shot 14) is gone for new Analyses. Accepted test result: the same method with a landmark area stays within 1 frame of General on shots 14 and 12.
- Keys are the same clean keys as General: first and last frame of each matching run, linear, handed to the Retimer. The live difference picture and the percentage bar also show for Face and Lips, in the After Effects panel and the Nuke dock.
- Analyse no longer makes filled-in frames for Face and Lips. The Engine choice only sets the Retimer's interpolation, as for General.
- Not changing: layout, buttons, the Face/Lips choice, Manual matches, Detect cuts, Keep whole Source frames, the line-up checkbox (still unavailable in Face and Lips). Old projects open with their saved keys; only a new Analyse gives the new timing.

## 1. Findings (file:line, read 2026-12-18)

1. **Route today.** `perf::analyse` sends Face/Lips to `solvePerformance` (engine/perf/Dispatch.cpp:776) and the rest to `solveFast` (:308); split at :906-909, guarded by a refusal at :899-905 (`follows != followPerformance`). `solvePerformance` is in the anonymous namespace (:33-851).
2. **Why the old route creeps.** `collectShots` (engine/perf/Shots.cpp:135-340) tracks faces on every Target and Source frame, then `Follow` solves on landmark shape; nothing sees the movement of the picture. Accepted cause.
3. **Pattern to copy: Custom Mask.** `tp::RunInput` has two optional per-row callbacks `firstPassArea` and `tileArea` (engine/twopass/Run.h:33-34); Custom Mask sets both from the per-row mask (Dispatch.cpp:670-673); an empty `cv::Mat` means "no limit on this row" (`areaOf`, Dispatch.cpp:628-635). The area is on the plate only. First pass = motion AND area (below `kMotionMinPixels` 500 px, engine/twopass/Limits.h:66: motion alone, r4 D3); tiles of the check and second pass count only inside the area. People limits only the first pass (r4 M2b); tests showed both passes with a landmark area match General within 1 frame.
4. **Face worker.** Full pictures, up to 2 faces, centre-crop retry inside the worker (runtime/motion_align_face.py:170-197); 478 landmarks in the pixels of the picture it was sent (engine/perf/Face.h:42). `FaceTracker` (Face.h:79-96) runs several workers and keeps answers by picture digest + model digest (Face.cpp:193-234, `kModelSha` Face.cpp:19). `FaceTracker::submit` takes a float `Picture` (Face.cpp:270-276) and every `FaceResult` keeps the whole `Measurement` (rgb + valid + faces, Face.h:60-66, :76-79) after the answer. `solveFast` has the placed 8-bit canvas picture (Dispatch.cpp:434-449), so one new entry that takes it directly is needed, and it must not keep the picture.
5. **Tested masks** (PROTO `results-face14/masks.py`, read): Face = convex hull of all 478 landmarks of the first face, points moved away from the mean of the hull points by 1.15; Lips = convex hull of the 40 lip landmarks, same centre rule, 2.2. The lip list is in appendix B (read from the installed MediaPipe, 40 values).
6. **Flag readers.** `followPerformance` is read at: Analysis.cpp:126 (saved as data), :311 and :345 (validators), :374, :380, :386, :398, :420, :487 (`checkWhole`, old route only), :533 (`deriveAnalysis`, non-explicit settings only), :587 (`parseFastAnalysis` refuses it); Dispatch.cpp:902/906; Reuse.cpp:99 (`timingKey`, Hold/priority/Rust block). In hosts: AE and Nuke lines in appendix A; Nuke FollowNuke.cpp:568 (movie restore only), :632, :699 (evaluated record readers, refuse flag true). A record carrying `followPerformance = true` cannot be saved or reloaded on the evaluated route, so new Face/Lips records must carry it false (D1).
7. **Export and old results.** Keys are written from record version 3 rows with `keyed` (AE ExportRetime.inl:29-47; Nuke FollowNuke.cpp:758-778, Plugin.cpp:503-506). Older records (version 2, `timingRevision` 0) export as before, decided by the record. Nuke reopen decides by header: `isEvaluatedFastRecord` -> `restoreFast`, else `restoreFollow` (MotionAlignNuke.cpp:1294-1297). So old Face/Lips records keep their old readers.
8. **timingKey** (Reuse.cpp:52-108) hashes mode, explicit flag, rates, digests, pins, `timingRevision`; the Hold/priority/Rust block (:99-105) runs only when `s.followPerformance`. With the record flag false it is skipped without any revision condition. Mode (Face vs Lips) is already hashed.
9. **Live picture.** Engine side is mode-free (Dispatch.cpp:386-404, 685-689). AE writes it only when `!opt.followPerformance && dock::active` (MotionAlign2AE.cpp:2758). The panel and the Nuke dock already read it for every mode (panel.js:345-347; native.py:22, 306-332; Plugin.cpp:1579-1590).

## 2. Design

**D1 Route and flag (finding 1 of the review).** `analyse` runs `solveFast` for all five modes. Rule for Face/Lips:
- Request: hosts keep sending the Face/Lips choice as they do now (`followPerformance` true and the matching priority, or non-explicit legacy settings that derive Face/Lips). The refusal at Dispatch.cpp:899-905 becomes: explicit Face/Lips: the priority must match (the flag may be either); explicit other mode with the flag true: refused as before. No host change is needed for this.
- Record: `solveFast` writes, for Face/Lips, `out.settings.followPerformance = false`, `analysisExplicit = true`, `analysis = mode`, `performance.priority = Face|Lips` by mode, `performance.holdAfter` empty, `sampling = Whole` (beside Dispatch.cpp:739-740). A non-explicit legacy request therefore becomes an explicit record.
- `validateV2` (Analysis.cpp:310-315): for `recordVersion >= 3` and Face/Lips: explicit true, flag false, priority matches; for `recordVersion >= 3` and other modes: flag false (already enforced by :345); for `recordVersion == 2`: unchanged (old Face/Lips: flag true, priority matches). `validateV3` :345, `parseFastAnalysis` :587 and FollowNuke.cpp :632/:699 stay as they are and now accept new Face/Lips records.
- Other readers checked: `deriveAnalysis` (:533) is not reached for an explicit record, so a reopened new Face result still derives Face; the host keeps its own "Use saved settings" derivation from its saved parameters (AE legacyMode MotionAlign2AE.cpp:831-838, Nuke derivedFromLegacy Plugin.cpp:533-540), which are unchanged data, so such an instance stays Face and re-analyses as Face; `timingKey` skips its flag block (finding 8); nothing else reads the record flag (finding 6).
`solvePerformance` stays in the file, unused (an unused-function warning is expected, not an error; no build flag is changed).

**D2 Area.** In `solveFast`, mode Face or Lips: the placed Target pictures (same 8-bit canvas picture as Dispatch.cpp:434-449, the picture the worker sees) go to a `FaceTracker`; AI pictures are not tracked. For plate row r the area is: for each of the first up to 2 faces, the convex hull of its landmarks (Face: all 478; Lips: the 40 lip points of appendix B), moved from the mean of its hull points by 1.15 (Face) or 2.2 (Lips) and filled; the two faces are united (deliberate: the test used the first face only; V1 reports the rows with two faces). No face: empty `cv::Mat` = no limit = whole picture on that row (as Custom Mask for an absent mask row). Stored per row: only the grown hull points; the plane is drawn on demand inside the callback at canvas size. Set as `firstPassArea` and `tileArea`, plate only (Dispatch.cpp:670-673 pattern).

**D3 Memory and ordering in the engine (findings 3 and 4 of the review).**
- The new `FaceTracker` entry (`submitPlaced`) takes the 8-bit placed picture, runs the worker/kept-answer lookup, then clears `rgb` and `valid` of the `Measurement` on the pool thread before setting `ready`, so each kept answer is only the faces (a few KB per frame).
- Hulls are extracted right after `faceTracker->finish()` (next to the people finish, Dispatch.cpp:574-580) and before `in.firstPassArea` is set (:671); the answers are released after extraction.
- Budget and progress: `tracking` (:319) stays "People or line-up" and keeps driving the pose tracker (:409-411), `in.lineUp` (:680, stays Off for Face/Lips). A new `faceMode` joins it only for `trackBytes`/`cacheBytes`/`shares` (:362-364): `tracked = tracking || faceMode`. Worker count: `trackerCount(trackBytes)` as for People.
- `verifyFaceProvision(request.face)` is called before any frame is read, so a missing worker is refused as before.
- Error path (:709-730): the same pattern as the people tracker: on any exception set `trackerStop`, call `faceTracker->finish()` in a try, rethrow `WorkerExitUnconfirmed` if the exit is unconfirmed, else rethrow the original error.

**D4 Keys, revision, reuse.** Exactly General: `solveFast` already writes version 3, `timingRevision` 2, `keyed`/`keyTime` and the clean keys (Dispatch.cpp:743; r4 D4-D5). No extra field and no face model digest in `timingKey` (review finding 7: no one asked for it; People's digest rides a pose-named record field, which a face digest would misuse; the face model is pinned by `kModelSha`). `timingKey` needs no change: the record flag is false (finding 8). Face/Lips no longer reuse timing: `engineOnly` returns false and `request.sampleFast` is false, as for General. Old saved Face/Lips results keep revision 0 and export as today.

**D5 Other controls (what General, People and Custom Mask do today, in both hosts):**
| Control | Today in General / People / Custom Mask | Face / Lips after |
|---|---|---|
| Manual matches | `checkedPins` -> `in.manual` (Dispatch.cpp:210-232, 673-677): a key at the user's frame, never dropped; crossing a detected cut refused (:610-613) | the same code |
| Hold after frame | hidden, ignored | hidden in every mode and not read; the two parameters stay hidden in files (not an open question) |
| Fractional sampling in Analyse | none; Whole forced; Engine popup only sets the Retimer interpolator | the same |
| Keep whole Source frames, Detect cuts | as General | as General |
| Line-up checkbox | General and Custom Mask only | unchanged: unavailable |
| Match mask input (legacy Nuke Face/Lips instance) | read only by Custom Mask | no longer read in Face/Lips (Plugin.cpp:1485, appendix A) |

**D6 Live picture.** AE: the gate at :2758 becomes `dock::active` for all modes. Nuke: only the route move. Picture rules of r4 D12 apply (<= 480 px, "Plate N · AI M", gone when the check is done). Texts: appendix A.

**D7 Later removal (not here):** `solvePerformance` and its call; `collectShots`, `Follow.cpp/.h`, `Timing.cpp`, `Features.cpp`, `Sampling.cpp`, `Reconstruction.cpp`, `RifeBinding.cpp`, `Coverage.cpp` where only they use them; `FaceSession` parts the tracker does not use; Reuse.cpp `canReuseTiming/rebuildResolved`; AE `engineOnly`, staging, `storage::capture` flag; Nuke movie branches and FollowNuke capture; the Hold parameters. NOT removable while old projects open: validators and readers of record version 2 (Analysis.cpp `checkWhole`, `validateV2` old branch), the old export branches. Frame Repair is a separate product.

## 3. Execution order (gates)

1. T0.3 baseline (verification, foreground, side by side with nothing else building).
2. The one independent review of r1 is done; this r2 is its result. User reviews r2 and approves it explicitly - gate: USER APPROVED. Nothing below starts before.
3. T1 engine - gate: implementation. Then T2 build (this machine) - gate: build.
4. V1 numeric check - gate: verification. In parallel with 5.
5. T3 AE host, T4 Nuke host, T5 AE panel - gate: implementation, disjoint file sets, side by side, from the appendix A table and the T1 commit. Then T6 builds, one per machine, one at a time per machine: this machine (engine + Nuke), Kamino-3 (After Effects).
6. T7 independent final review of the exact diff (at most three rounds, then fix once, build once, report what is open) - gate: independent final review.
7. V2 hand checks, one per host, one at a time - gate: verification. T8 (later removal) is not part of this plan's DONE.

## 4. Tasks

- [ ] **T0.3 Baseline before any change.** Owner: Verifier. Purpose: byte reference for General, People, Custom Mask and old Face/Lips, with seconds. Scope: the unchanged HEAD libraries; the scratch harness (`h.cpp`, `h3.cpp`, `link.sh`, `cc.sh`) copied from `/tmp/claude-1000/-home-npittas--t3-projects-shiftloom/f80efdcd-d15c-4995-b6fc-6d683a96f43e/scratchpad/face14/` to `PROTO/harness-facelips/` (never in the repo). Inputs: shots 14 and 12 (Custom Mask with the PROTO landmark masks), shots 19 and 16 with their newest AI clips; media read-only through `ma2lib.py`. Actions: [ ] copy the four harness files; [ ] run General, People, Custom Mask (shots 14, 12), Face, Lips; [ ] write recipes CSV, key list and seconds per step to `PROTO/results-facelips/baseline/`. Verification owner: Reviewer checks the files exist for every run. DONE: every listed run has its files. FAIL: a run fails or exceeds 15 minutes in all; report the exact error, do not repeat. One build/run at a time (process check first). Next gate: V1.
- [ ] **T1 Engine.** Owner: Implementer (hard). Files: engine/perf/Dispatch.cpp (`analyse` :899-909, `solveFast`), engine/perf/Analysis.cpp (`validateV2` :310-315 only), engine/perf/Face.h/.cpp (`FaceTracker::submitPlaced`; answer reduced to faces), new engine/perf/FaceArea.h/.cpp (hull, growth, union, fill; lip list of appendix B), cmake/EngineFollowPerformance.cmake (add FaceArea.cpp). Purpose: D1-D4. Inputs: appendix B, r4 code. Actions: [ ] `faceMode` beside `customMask`/`people`, `tracked = tracking || faceMode` for :362-364 only; [ ] face tracker separate from the pose tracker, `verifyFaceProvision` first, Target pictures only, error path as D3; [ ] hulls after `finish()`, before :671; [ ] `firstPassArea`/`tileArea` from the hulls, empty where no face; `shotRecipes` called with `customMask` false; [ ] `analyse` always `solveFast`; the check at :899-905 as D1; [ ] record flag/explicit/priority/hold normalised as D1; [ ] `validateV2` as D1; [ ] General, People, Custom Mask paths untouched in behaviour. No tests. Verification: T2 build, then V1; T7. Deliverable: one commit (`GIT_EDITOR=true git commit -m ... -- <paths>`, no push). DONE: builds; a Face and a Lips run write a v3 record with flag false, explicit true, priority Face/Lips that passes `validateV2`/`validateV3` and round-trips through save and `parseFastAnalysis`; a v2 Face record from before still loads. FAIL: any change in a General/People/Custom Mask record; the AI clip sent to the face worker; a kept answer holding the picture. Next gate: T2.
- [ ] **T2 Build (this machine).** Owner: Implementer (small). Purpose: normal build of the engine and the Nuke plug-in of the T1 commit. Actions: [ ] `pgrep -a 'cargo|rustc|zig|build-appimage|build-motion-align'` shows nothing (else stop); [ ] the project's build recipe (tree under `~/.cache/shiftloom-ma-build`), 15 minutes at most, no flag change. DONE: build passes. FAIL: any error: stop, report verbatim, no restart. Next gate: V1; T3-T5 may start (source edits).
- [ ] **V1 Numeric check outside the hosts.** Owner: Verifier (not the T1 implementer). Inputs: T0.3, T2. Actions: [ ] same runs as T0.3 on the new build; [ ] General, People, Custom Mask: `cmp` recipes CSV and keys against baseline; [ ] Face and Lips against General per plate frame (table like `results-face14/SUMMARY.md`) on 14, 12, 19, 16; [ ] seconds per step old vs new, worker start-up; [ ] rows with no face; rows with two faces; [ ] peak memory of one Face run. Verification owner: Reviewer reads the tables and, for every row on 19 or 16 more than 1 AI frame from General, views the plate frame next to both candidate frames. DONE: General/People/Custom Mask byte-identical; Face and Lips within 1 AI frame of General on every row of 14 and 12; no repeat picture, time never goes back; rows on 19/16 beyond 1 frame listed with the viewed verdict; seconds reported against the 30-second target. FAIL: any byte difference, a row beyond 1 frame on 14 or 12, a repeat or backward step: stop, report with the table. Rows beyond 1 frame on 19/16 go to the user, not a FAIL by themselves. Next gate: T7.
- [ ] **T3 AE host.** Owner: Implementer (small). File: after_effects_ma2/MotionAlign2AE.cpp only. Purpose: D4-D6 in After Effects. Inputs: T1, appendix A (AE rows). Actions: [ ] every AE row marked CHANGE, exactly as written; [ ] rows marked STAY untouched. Parameter indices and disk IDs unchanged (`kParamCount` stays). Verification: T6 build, T7, V2. Deliverable: commit. DONE: builds; a saved Face result still opens with its keys; Face/Lips Analyse takes the General path in every AE gate. FAIL: any parameter index change; any General/People/Custom Mask behaviour change. Next gate: T6.
- [ ] **T4 Nuke host.** Owner: Implementer (small). Files: nuke/Plugin.cpp, nuke/FollowNuke.cpp and .h (add `faceProvision`), nuke/Shiftloom/native.py. Purpose: Face/Lips on the evaluated route. Inputs: T1, appendix A (Nuke rows). Actions: [ ] every Nuke row marked CHANGE, exactly as written (including `_settings` for the evaluated branch and the legacy non-explicit instance); [ ] STAY rows untouched. DONE: builds; an old Face script still produces its mapping from its saved record; a new Face/Lips Analyse writes an `evaluated-fast` record. FAIL: any change for a General/People/Custom Mask script. Next gate: T6.
- [ ] **T5 AE panel.** Owner: Implementer (small). File: after_effects/cep/panel.js (and index.html only if appendix A says so; it does not). Purpose: Hold row hidden in every mode. DONE: the panel shows no Hold row and nothing else moves. FAIL: any other visible change. Next gate: T6.
- [ ] **T6 Builds.** Owner: Implementer (small), one per machine, one at a time per machine, 15 minutes at most, the project build recipes (Kamino-3 for After Effects, `docs/notes/kamino-ae-build-recipe.md`). DONE/FAIL as T2. Next gate: T7.
- [ ] **T7 Independent final review.** Owner: Reviewer who wrote none of it. Inputs: commits of T1, T3-T5, V1 tables. Actions: [ ] diff against sections 1-2 and appendix A line by line; [ ] no change reaches General/People/Custom Mask; [ ] old results still read. Deliverable: findings with dispositions. DONE: no open blocking finding after at most three rounds. FAIL: a blocking finding still open: report to the user. Next gate: V2.
- [ ] **V2 Hand check per host.** Owner: Verifier on a low-cost model, one at a time (shared screen and graphics card). The prompt carries the project's full safety block written out inline, never by link: how to exit the application, how to close dialog boxes, how to accept or reject them, how to click with the mouse where nothing else works, and the rule NEVER to close, quit, kill or crash the app while any Analyse or task runs (a stalled task: stop, ask the orchestrator, who asks the user). The orchestrator writes the exact steps from the host at dispatch; a prompt without them means the check does not start. Actions per host: [ ] Analyse in Face on a short clip; [ ] the difference picture and the bar show; [ ] keys appear on the Retimer; [ ] same in Lips; [ ] reopen the saved result: keys unchanged and still Face; [ ] open a project saved before: old keys unchanged. DONE: each item observed with a screenshot. FAIL/BLOCKED: report the missing item; no pass without evidence. Next gate: report to the user.
- [ ] **T8 Removal of the old route (later, own task, NOT in this plan's DONE).** D7 list; caller check by a Researcher first, then a separate plan the user reviews.

## 5. Visible changes for the user

1. Face and Lips timing follows the picture's movement inside the face/mouth area; on shot 14 the creep and the 7-frame lead are gone.
2. Fewer keys (first and last of each run, linear), same as General.
3. The difference picture and bar appear for Face and Lips in the AE panel and the Nuke dock.
4. Analyse makes no filled-in frames for Face and Lips; changing Engine afterwards only changes the Retimer interpolation.
5. Hold after is hidden everywhere (it does nothing in any mode).
6. Nuke: Face and Lips work on any input like General (no direct movie Read or single view needed; no "Choose RIFE CUDA ... for Follow" message). The Analyze button starts at the Target's first frame as for General (it no longer jumps to the Read's first frame).
7. A legacy Nuke Face/Lips instance with a wired Match mask no longer reads it.
8. AE Face/Lips use General's memory allowance (half the free memory, not the 2 GB cap) and General's colour read.
9. Tooltips and texts that say "Follow performance" or "Following facial performance" change.
10. A very small face or mouth (area with motion under 500 px) uses all movement on that frame, like Custom Mask.
11. Two faces in a frame: both count in the area (the earlier test counted the first only).

## 6. Open questions for the user

None.

## 7. Not settled here

Worker start-up time and Face/Lips total seconds, peak memory, and whether the area gives the same 1-frame result on 19 and 16 are measured in V1 (no threshold exists from earlier evidence).

---

## Appendix A. Host gate table (every old-route hit; implementers change only CHANGE rows)

"Flag" = the host's saved Face/Lips data (AE `kParamFollow` hidden row, Nuke `follow_performance` hidden knob). It stays as data: it names Face/Lips for "Use saved settings" instances, feeds `settingsOf`, and is what the host sends as `request.settings.followPerformance`. Everything that used the flag to mean "old route" moves to the General behaviour.

### A1. after_effects_ma2/MotionAlign2AE.cpp

| Line | Hit | Verdict | New behaviour |
|---|---|---|---|
| 590 | checkbox "Follow Performance" (hidden data row) | STAY | |
| 593 | checkbox "Hold after frame" | STAY | hidden in effect controls through the row below |
| 790, 807 | `Options.followPerformance`, `readOptions` | STAY | data |
| 831-838 | `legacyMode`, `effectiveMode` | STAY | "Use saved settings" still derives Face/Lips |
| 858 | `applyAnalysisMode` | STAY | |
| 934 | `setBoolValue(kParamFollow, Face or Lips)` | STAY | |
| 940 | `settingsOf` "follow" | STAY | keeps old saved results current |
| 969-975 | `applyAnalysisVisibility` rows `{kParamHoldEnable, !faceOrLips}`, `{kParamHoldFrame, !faceOrLips}` | CHANGE | both `hidden = true`; remove the now unused `faceOrLips` and fix the comment at 960-962 |
| 1013-1031 | `engineOnly` | CHANGE | body becomes `return false;` (kept, removed in T8) |
| 1409, 1440, 1443, 1563, 1614, 2094 | "Follow RIFE ..." / "Follow Performance frame ..." refusals | STAY | in the old reader path, never reached by the new route; text left |
| 2411 | `storage::capture(in, opt.followPerformance)` | STAY | keeps the project's scratch folder, which the face worker uses |
| 2535 | `direct = opt.followPerformance && ...` | CHANGE | `const bool direct = false;` |
| 2580 | `request.settings.followPerformance = opt.followPerformance` | STAY | accepted by D1 |
| 2585 | `followBudgetBytes` | STAY | unused |
| 2587 | `fastBudgetBytes = opt.followPerformance ? min(avail/4, 2 GB) : avail/2` | CHANGE | `request.fastBudgetBytes = available.ullAvailPhys / 2;` |
| 2592-2606 | `if (!opt.followPerformance) { linearLight ... request.linearInput }` | CHANGE | unconditional (drop the `if`, keep the block) |
| 2610 | `request.sampleFast = opt.followPerformance && ...` | CHANGE | `request.sampleFast = false;` |
| 2615-2617 | refuse "Choose Face or Lips ...", priority from `opt.priority` | STAY | |
| 2627-2631 | Hold -> `holdAfter` | CHANGE | delete the block (the request never carries Hold) |
| 2639 | `if (!opt.followPerformance) sampling = Whole` | CHANGE | unconditional `request.settings.performance.sampling = perf::Sampling::Whole;` |
| 2649-2650 | `if (opt.followPerformance && !tools.empty()) request.face = ...` | CHANGE | condition `(analysisMode == perf::AnalysisMode::Face \|\| analysisMode == perf::AnalysisMode::Lips) && !tools.empty()` |
| 2657 | `solved = opt.followPerformance ? 7500 : 9900` | CHANGE | `9900` |
| 2661 | `if (opt.followPerformance) reader.followLimit = ...` | CHANGE | delete the line |
| 2758 | live picture `!opt.followPerformance && dock::active` | CHANGE | `dock::active` |
| 2783 | colour text `opt.followPerformance ? "" : ";linear=.."` | CHANGE | always the `;linear=1\|0` text |
| 2880, 2956 | reuse path, `timingRevision ? 0 : 2` | STAY | unreachable once :2610 is false |
| 3110, 3326, 3357 | `settingsOf` snapshots | STAY | |
| 3291 | `recheckMask` early return on the flag | STAY | returns at `!customMask` for Face/Lips |
| 3329 | `callbacks.inputsHeld = !opt.followPerformance` | CHANGE | `callbacks.inputsHeld = true;` |

### A2. after_effects_ma2/ExportRetime.inl, PanelAction.inl
| Line | Hit | Verdict | New behaviour |
|---|---|---|---|
| ExportRetime.inl:29-47 | key export | STAY | keys by record; old records take the old branch |
| PanelAction.inl:77, :109 | dock writes Follow / Hold | STAY | |

### A3. after_effects/cep (panel and bridge)
| File:line | Hit | Verdict | New behaviour |
|---|---|---|---|
| panel.js:109-113 | Hold row shown/enabled for Face/Lips | CHANGE | `$("holdRow").hidden = true;` always; delete the `faceLips` constant and the two `disabled` lines |
| panel.js:217, 310-311, 382 | Hold value read and applied | STAY | the engine ignores it |
| panel.js:345-347, index.html:49 | live picture for every mode | STAY | |
| index.html:19-21 | hidden follow row, Hold row | STAY | markup unchanged (row hidden by script) |
| bridge.jsx:147-155, 185-202, 281-282 | reads follow/priority for the saved label; writes Hold | STAY | |

### A4. nuke/Plugin.cpp
| Line | Hit | Verdict | New behaviour |
|---|---|---|---|
| 383-390 | Analyze script: `if node['follow_performance'].value() or (...)` / `if node['follow_performance'].value():` start frame = Read's first frame | CHANGE | REPAIR_RESULTS variant: condition becomes `node['engine'].value() != 'Warp / blend' and not node['whole_frames'].value()`; other variant: delete the `if node['follow_performance'].value():` block (4 lines) so `start = target.firstFrame()` is used, as for General |
| 416 | Analysis tooltip | CHANGE | "Use saved settings keeps an older script's analysis as it was. Choose General, People, Face, Lips or Custom Mask for this instance. Face follows the face, Lips the mouth; Custom Mask uses the Match mask input. Analyze again to apply." |
| 431-433 | Follow Performance knob and tooltip | CHANGE (text) | tooltip: "Kept for older scripts; it only records that Face or Lips is chosen. Choose Face or Lips in Analysis." |
| 437 | Priority tooltip | CHANGE (text) | "Kept for older scripts. Choose Face or Lips in Analysis." |
| 440, 443 | Hold tooltips | CHANGE (text) | "Not used. Kept for older scripts." |
| 536-548 | `derivedFromLegacy`, `mirrorLegacy` | STAY | data |
| 587-588 | Hold knobs `visible(faceOrLips)` | CHANGE | `visible(false)` for both; remove the unused `faceOrLips` |
| 595-600 | `applyAnalysisMode` | STAY | |
| 656-676 | `follow`, `legacy`, `mode`, `faceLips` | STAY | |
| 677-678 | `_movieCapture = faceLips; _evaluated = !faceLips;` | CHANGE | `_movieCapture = false; _evaluated = true;` |
| 681-693 | movie branch | STAY | unreachable (T8) |
| 694-696 | `else if (_evaluated) { _settings.wholeFrames = _runWholeFrames; }` | CHANGE | keep that line and add, inside the same block: `if (faceLips) { _settings.followPerformance = true; _settings.performance.priority = _runAnalysis > 0 ? (mode == ma::perf::AnalysisMode::Lips ? ma::perf::Priority::Lips : ma::perf::Priority::Face) : static_cast<ma::perf::Priority>(priority); }`. `_settings` is what `solveEvaluated` copies (:1484), so `applyAnalysisMode` (:1486) derives Face/Lips for a legacy non-explicit instance (flag + priority, as :671 did) and uses `_runAnalysis` for an explicit one. `_settings.performance.holdAfter` stays empty |
| 727, 730-731, 740 | Follow publication texts | STAY | movie only |
| 805 | `!_movieCapture && !ensureFastPolicy(why)` | STAY | now also runs for Face/Lips, as General |
| 809 | single view for movie analysis | STAY | movie only |
| 1129-1262 | movie capture, probes, "Following facial performance" (:1250) | STAY | unreachable (T8); Face/Lips show General's messages |
| 1485 | `settings.matchMask = vj.maskWired;` | CHANGE | `settings.matchMask = vj.maskWired && !settings.followPerformance;` (a wired mask is not read in Face/Lips) |
| 1548-1549 | `req.pose` only for People/line-up | CHANGE | add after it: `if (settings.analysis == ma::perf::AnalysisMode::Face \|\| settings.analysis == ma::perf::AnalysisMode::Lips) req.face = mn::faceProvision(mn::storageFolder(owner(), false));` |
| 1579-1590 | live-picture hook | STAY | already in the evaluated route |
| 1648-1649, 1713-1716, 1739-1744, 1773, 1803 | movie restore / publish | STAY | unreachable (T8) |
| 1758-1778, 1798 | evaluated pins check, `restoreFast`, `describeRecord` | STAY | Face/Lips use them as General |

### A5. nuke/FollowNuke.cpp / .h
| Line | Hit | Verdict | New behaviour |
|---|---|---|---|
| 403-448 | movie request build (`req.face`, `req.pose`, Hold, sampling) | STAY | unreachable (T8) |
| 498-503 (.h:43) | `poseProvision` | STAY | |
| after 503 (.h after :43) | new | CHANGE (add) | `perf::FaceProvision faceProvision(const std::string &scratch)`: same body as `poseProvision` with `perf::appFaceProvision(...)`, same "Cannot locate the face worker." message |
| 568 | `v.performance = a.settings.followPerformance` | STAY | movie restore only |
| 632, 699 | evaluated record checks refuse flag true | STAY | new records carry false |
| 758-778 | key export | STAY | |

### A6. nuke/MotionAlignNuke.cpp
| Line | Hit | Verdict | New behaviour |
|---|---|---|---|
| 206-655 | `layout_ == Layout::Follow` branches | STAY | `Layout::Follow` is chosen only for the movie route (Plugin.cpp:1102), no longer used |
| 1144-1188, 1209-1301 | record save/load; header decides `restoreFast` / `restoreFollow` (:1294-1297) | STAY | |
| 1454, 1459 | `describeRecord` ("Follow"/"Fast") | STAY | a new Face/Lips record prints as "Fast ..." like General (flag false) |

### A7. nuke/Shiftloom/native.py
| Line | Hit | Verdict | New behaviour |
|---|---|---|---|
| 543-545 | Hold widgets placed in the analysis form | STAY | |
| 547-556 | `else` branch for a node without an `analysis` knob (follow/priority/hold) | STAY | not used by the current node |
| 569-571 | Create Retimer / Reset shown when the `follow_performance` knob exists | STAY | existence test, not the value; the Retimer keys come from the record |
| 731-733 | Hold `setVisible(mode in (3, 4))`, `setEnabled` | CHANGE | `setVisible(False)` for both; delete the `setEnabled` line |
| 846-850 | follow/priority/hold visibility in the no-`analysis` branch | STAY | |
| 22, 306-332 | live picture | STAY | already for every motion dock |

## Appendix B. The 40 lip landmark indices

Read on 2026-12-18 from the installed MediaPipe of the face runtime (`FaceLandmarksConnections.FACE_LANDMARKS_LIPS`, every start and end index, sorted, unique; count 40): `0, 13, 14, 17, 37, 39, 40, 61, 78, 80, 81, 82, 84, 87, 88, 91, 95, 146, 178, 181, 185, 191, 267, 269, 270, 291, 308, 310, 311, 312, 314, 317, 318, 321, 324, 375, 402, 405, 409, 415`. Centre for growing: the mean of the convex hull points (both masks, as in `masks.py`). Growth: 1.15 (Face), 2.2 (Lips).

## Review dispositions (review of r1)

| # | Finding | Disposition | Reason | Changed in |
|---|---|---|---|---|
| 1 | A v3 record with the flag true cannot be saved or reloaded | Accepted (rule adjusted) | Verified: Analysis.cpp:345, :587, FollowNuke.cpp:632/:699 refuse it. The record is written with flag false, explicit true, priority by mode; the request may still carry the flag (no host change); `validateV2` and :899-905 adjusted; `timingKey` needs nothing; other readers checked | D1, finding 6, T1 files (+Analysis.cpp) |
| 2 | Nuke evaluated route never sets Follow settings | Accepted | Verified Plugin.cpp:686-693 is movie-only and :1486 takes `_settings`; exact lines for explicit and legacy instances written | Appendix A4 (:694-696, :1485) |
| 3 | Kept answers hold the full picture | Accepted | Face.cpp:270-276, Face.h:60-66 | D3, T1 |
| 4 | Hull timing, budget shares, error path | Accepted | Dispatch.cpp:574-580, :362-364, :680, :709-730 | D3, T1 |
| 5 | Host gates not exact | Accepted, one correction | All rows written. native.py :547, :569-571, :846 do not read the flag's value for the current node (a branch for nodes without an `analysis` knob, and a knob-existence test), so they STAY; the real Hold change is :731-733 | Appendix A |
| 6 | Run.h citation | Accepted | engine/twopass/Run.h:33-34 | finding 3 |
| 7 | Face model digest in `timingKey` | Accepted | dropped; no field added | D4 |
| 8 | Union of two faces vs test's first face | Accepted | stated as deliberate; V1 counts two-face rows | D2, section 5 item 11 |
| 9 | Start frame as for General | Accepted | the Analyze trigger script (Plugin.cpp:383-390), not Create Retimer, took the Read's first frame | Appendix A4, section 5 item 6 |
| – | T0.1, T0.2 as tasks | Done in this plan | lip list read (appendix B); gate table written (appendix A) | tasks removed |
