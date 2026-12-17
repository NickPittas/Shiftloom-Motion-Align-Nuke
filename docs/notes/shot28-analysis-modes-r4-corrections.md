# Shot 28 analysis modes — R4 binding corrections addendum

Status: **for the user's decision. NOT approved.** This file and R4 make up one plan revision. If the user approves, the approval is recorded against both SHA-256 values below.

- Base plan: `build/council-nuke/shot28-analysis-modes-r4.md`, SHA-256 `758b5092ffcd1d96727ce19c26a2456ce53271b615a618788ffddccbaee8ae8e` (unchanged).
- Single review spent: `build/council-nuke/shot28-analysis-modes-r4-review.md`, SHA-256 `41bb47ef3e8485da4d252adf0fb856c19aa7fa624b56f1a2a7aea59114200e58` (REVISE, 11 findings).
- Authority: the user's latest directive, "Only 1 review is allowed. not 2 hours of planning." It overrides R4 §0 "No review-round cutoff", R4 step 3 "REVISE → R5 + fresh review", and the repeated review gates (T27b, T15-W1…W4, T28). No R5. No further plan review.
- Precedence: if this addendum conflicts with R4, the addendum wins. Every R4 requirement that this addendum does not name stays in force unchanged. That includes §2, U1–U10, §5 commands, §9 verbatim and inline, and L1–L11. No scope is added beyond the review's minimum corrections and the directive's list. Line references "R4:n" are to R4 and "Rv:n" to the review. Source references are as cited in the review and have not been re-read.

## A. Gate changes (directive)

| R4 item | Override |
|---|---|
| §0 "No review-round cutoff" | Removed. There is exactly one code review: **T16**, on the final implementation diff. Its findings are fixed once by the owning implementers and rebuilt (T17/T18b exit 0). There is no re-review. |
| Step 3 / T27r4 | Consumed (REVISE). It is resolved by this addendum, with no further review. |
| T27b | Removed. A prerequisite result is **accepted** only if the deliverable names one predefined branch and gives a file:line for every action. Root checks this as a format check only, not a technical judgement. Otherwise that prerequisite is BLOCKED and root relays it to the user. There is no re-plan loop. |
| T15-W1…W4 (steps 7, 9, 11, 13) | Removed. A wave advances when its tasks are DONE: required build exit 0, with the per-task FAIL conditions not met. T16 covers every wave. |
| T28 | Removed. Operators record evidence per §6. T29 (root, status only) reports every criterion with its raw evidence to the user, who judges. FAIL, BLOCKED and INCOMPLETE stay visible. |
| Native verification | Kept: T26 → T19 → T20, never overlapping, §9 inline verbatim. |
| User approval | Kept. Explicit USER APPROVAL of R4 + this addendum is required before any prerequisite or implementation task starts. Prerequisite outcomes inside predefined branches need no second approval. A stop branch (N3, A3, the T30/T31 stops, FL-B) goes to the user. |

**Revised execution steps (replace R4 §7):**
1. Debug from evidence (gate a). Done.
2. R4 + addendum (planning). Done.
3. **USER APPROVAL** of both hashes, the † limits, and L1–L11 (status gate).
4. Prerequisites, read-only and in parallel (gate a): T22, T23r, T23f (new, D10), T24, T30, T31, T32. Acceptance is per §A.
5. Wave 1 (gate c): T5 → T8.
6. Wave 2 (gate c): T6 → T7 → T7b → T10a → T10b → T11, serial. T9 runs in parallel. One holder of `build/native-sdk` at a time.
7. Wave 3 (gate c): T12.
8. Wave 4 (gate c): T13a→e, then T14a→d (each followed by T18a), then T14e. After step 3: T25, then T17-base/T18-base, then T25b.
9. **T16** single final review (gate d), then one fix round with rebuild.
10. T17 and T18b (gate e).
11. T26 → T19 → T20, which includes the A6 parity computation (gate e).
12. T29 report to the user.

## B. Dispositions of the eleven review findings

### D1 Moving placement (Rv:7; overrides R4 C2 R4:87–112, C5 R4:171–174, C6 R4:198–202, A23 R4:378, T7/T7b R4:426–427)
- **Source analysis space.** Source donor Q, coverage, background and pose detections are produced **once per donor in Source layer-native space**: `analysisQ(native)` as today, so there are no per-tick rereads. For each (row t, candidate j), refine and People costs sample `S'_j` and Source coverage at `inverse(source[t])` of each 160×90 canvas cell (bilinear). Source coverage is derived analytically from `source[t]`, the clip and the donor's data window/alpha. A donor clipped at one tick therefore still supplies its pixels at every other tick. The Source background `B_S` is a per-shot median in layer space. Pose landmarks are detected on the unclipped native donor and mapped to canvas by `source[t]` per row. Usability (`cov ≥ 0.5` at p) is evaluated with that row's coverage.
- `sourceNominal` and `V0` stay **initial-FastSolve proxy only**.
- Scratch is one 160×90 float plane per candidate evaluation, counted under D8.
- The Target is unchanged: canvas per tick.
- **Follow (Face/Lips) with animated Source:** Follow consumes one Source observation per donor (Shots.cpp:134–195, Follow.cpp:20–23). When `source[t]` or its clip differs between rows, Face/Lips is refused before any read: "Face/Lips: animated Source placement is not supported for analysis." Static Source placement is unchanged. Nuke Source placement is identity, so Nuke is never affected.
- **A23 replaced:** for first/middle/last rows, RefineReport prints:
  - Target and chosen-donor support boxes;
  - the Custom Mask edge box (`cov·mask ≥ 0.5`);
  - a 16×9 block-mean fingerprint (144 u8) of the Target canvas plane and of the chosen donor sampled at output placement.

  PASS requires all of these:
  - boxes equal the **constructed expected box** from §5 fixture geometry, ±1 px;
  - every fingerprint value is within ±3† of P0's fingerprint for the same row;
  - P2/P3 wrong crops (reversed surround) therefore fail.

  On extended-tail rows (C3, P0 after Extend), the comparison uses the delivered effect output at that tick, not the solo unretimed Source layer. Nuke boxes are compared on rgb24 fixtures (bbox = support) and on mask fixtures by constructed alpha box. This avoids the Nuke bbox ≠ alpha mismatch (T3d:11–14). T30/T31 remain mapping proofs only.
- DONE: T7/T7b/T10b implement the above; A23 passes on the R4 case list. FAIL: any Source evidence taken from a nominal-tick projection outside the initial FastSolve; Face/Lips analysed with animated Source.

### D2 AE delivery (Rv:9; overrides R4:129–140, 251–256, 320, 337, 374, 431)
- **C3 fixture:** build the comp at 50 frames, run **Extend**, then set comp duration to 49 frames, keeping the Target layer out-point (layer past comp end). The operator records each step. A19 is unchanged.
- **Automatic, identity canvas:** FastSolve warp/blend rows keep their FastSolve recipes and fields, copied at D:548–588. They are **locked**, so refine never moves them, and Reconstruction.cpp:166–197 regenerates them against the same donors. Only Direct rows are refined, with integerOnly, monotonic with locked neighbours. Delivered timing is therefore the locked warp/blend rows plus the refined Direct rows. A changed donor is always a Direct row, which needs no field. The non-identity case is unchanged (L10, all Direct).
- **Prior:** the refine prior per row is FastSolve's resolved timing. When cuts are on and FastSolve timing is inactive (FastSolve.cpp:680, 1708–1720), the prior is `first matched donor of the shot + (t − first row)·r`, clamped to the shot's donors (the same nominal as V0).
- **Acceptance uses actual output timing.** A2, A19 and A20 are judged from the delivered result's exported timing (ExportRetime) plus direct-row RGB32 hashes. Recipe text alone never passes.
- DONE: T11/T14b implement the above; A19/A20 PASS on exported timing. FAIL: a warp/blend recipe whose donor changed; C3 built by Extend at 49 frames.

### D3 Legacy settings (Rv:11; overrides C1 R4:51–76, R4:218, 227, A11L R4:365)
- **Legacy exceptions while `analysisExplicit = false`** hold through load, unrelated edits, Analyse, reuse and resave:
  - (a) Nuke derived Face/Lips with input 2 connected keeps its effective mask exactly as today (`matchMask`, F:318–332). The mask is active, keyed and rechecked.
  - (b) Nuke derived Custom Mask whose mask has no alpha stays **unguided** as today (MN:374–376), with no refusal. The C7 "has no alpha" refusal applies only when `analysisExplicit = true`.
  - Resave keeps `analysis_set`/param 42 false.
  - A v2 record written by Analyse stores the derived mode with `analysisExplicit = false`.
- **Migration boundary:** only a deliberate selector edit (C1 origin 3) ends both exceptions.
- **AE dock:** a deliberate edit means a **value change** of the Analysis select. Same-value re-selection is not an edit, as with the Nuke native knob. The C1 origin 3 text "including re-selecting the displayed value" is removed for AE and kept for the Nuke dock `activated`. Mask-layer and channel writes happen only when the Analysis value is Custom Mask.
- **Retime guard** (B:270–281): compares `analysis` always, and `maskLayer`/`channel` only when the pending Analysis value is Custom Mask.
- **A11L addition:** resave and reopen Nuke legacy saves (b) and (e) **before any selector edit**. Each still shows its derived value with `analysis_set` false, its saved result plays, and its settings revision is unchanged.
- DONE: T13a/T13c/T14a/T14d implement the above; A11L PASS. FAIL: a legacy instance loses its mask or becomes explicit without a deliberate edit.

### D4 Routing and records (Rv:13; overrides C3 R4:128–144, C9 R4:232–235, T13c/T13d R4:435–436, T31 R4:417)
- **T13d owns the outer record:**
  - encode/decode of the per-view `followRecord` for E headers;
  - view policy: one E record per view, as N records;
  - playback dispatch by header: E → `restoreFast`; movie headers → existing paths;
  - movie checks at P:273, 714 and F:167–199 run **only for movie headers**; E uses ViewRecord proofs;
  - declarations in the header that declares `restoreFollow` today (T31 names the file:line).
- **T31 adds** the E Source rate/ordinal/digest contract. Branch **R1**: the N path's existing Source-rate source (P:1035–1210) is reused verbatim. Branch **R2**: only movie metadata exists, so E requires unique movie metadata on the Source chain; otherwise it is refused with the existing N text. The rate is never inferred. F1 (24 fps in a 25 fps script) is resolved by whichever branch applies. Ordinal = evaluated graph frame; digest = existing MN contextual digest.
- **N (Warp/blend), owned by T13c:**
  - per-shot mask absence uses the T11 helper after `ma::fastSolve` returns shots, with identical warning and refusal texts;
  - mask identity is the existing hash plus the post-channel digest;
  - N records keep their existing format and post-solve `vr.pin`, and run no refine.
- **C3 "pins before refine in every cell" and C9 "new records are v2 for every mode" are amended:** both exclude N.
- DONE: T13c/T13d build; A8/A12/A15 PASS on E and N. FAIL: a movie check applied to an E record; an inferred Source rate.

### D5 Reuse (Rv:15; overrides C4 R4:148–165, A10 R4:362, T12 R4:432)
- **Nuke Face/Lips engine switch is an unsupported reuse transition.** It triggers a fresh solve, as today; Nuke reuse exists only for E. AE Face/Lips CUDA↔FFmpeg reuse via the v2 key is unchanged.
- The key includes the **effective legacy mask identity** (D3 a/b).
- `rebuildResolved` for Hold keeps the saved active-row `index` (Timing.h:51–56, Sampling.h:66–72) separate from the held donor `a`, and re-encodes it unchanged.
- **A10** must use a result with **≥ 1 Between row** (F3 General). Evidence:
  - the new engine's backend/RifeIdentity;
  - each Between row's slot reference has `lo/hi` = that row's `a/b`;
  - each slot payload SHA-256 was produced by the new run.

  A direct-only result gives A10 = INCOMPLETE, never PASS (Sampling.h:76–81).
- DONE: T12/T13d/T14c implement the above; A10 PASS. FAIL: Nuke Face/Lips reused; Hold index lost.

### D6 Mask lifecycle (Rv:17; overrides C7 R4:216–220, C8 R4:224–228, A12 R4:366, T14c/T14d R4:440–441)
- **AE queue:** the dock queues `{targetId, maskLayerId, maskStage, channel, analysis}` (B:138–176). PanelAction.inl:16–43 compares them with the current params 40/41 before use. A mismatch is refused with "The composition changed during analysis. Press Analyse again."
- **Before publication** (M:2276–2381): mask content is re-checked out per row, one row at a time. The post-channel digest and present/absent flag must equal `maskRows`. A mismatch gives the same refusal and keeps the active result.
- **A12, AE:** M:1366 always marks the world premultiplied, so `m-luma` + Alpha is a uniform opaque mask. That is General-equivalent: identical timing, no refusal. "m-luma + Alpha refused" applies to **Nuke only**.
- **Mask-absent rows:** FastSolve gets that row's `V0` plane, and constant 255 only when `V0` is full. The R4:218 "constant 255" is replaced.
- **A12 addition:** cancel during mask capture gives Cancelled. The previous result plays and no new result appears (N and A).
- DONE: T14c/T14d/T7 implement the above; A12 PASS. FAIL: a mask replaced after queueing is used undetected.

### D7 People (Rv:19; overrides C6 R4:198–212, A14 R4:368)
- **Row-level fallback:** People cost is used for row t only when the Target row has people **and every** candidate in its band (both endpoints for fractions) has a valid pair. Otherwise the row uses General cost for all candidates, is counted, and joins the warning "People: no person on K frames; General used there." This replaces the neutral `D = V = 0.5` rule. Worker errors still fail the job.
- **Term dropping:** `V` and `M` are dropped when no adjacent native frame exists inside the same shot (cut or endpoint). `E` is dropped when ROI ∩ support has Σw = 0. `D` and `V` are dropped for a shot-role with median scale `s < 1 px`. If every term is dropped, the row uses General cost and is counted.
- **A14 five-person:** the report prints all detected and kept areas for up to three rows having ≥ 5 usable detections. PASS when kept = the four largest detected on each printed row. If no such row exists, A14-five is INCOMPLETE.
- DONE: T10b implements the above; A14 PASS. FAIL: costs compared across candidates with different term sets.

### D8 Timing and resources (Rv:21–23; overrides C5 R4:171–188, A4 R4:356, A13 R4:367)
- **Supported precedence:** a candidate with Σw = 0 is excluded when any candidate of that row has evidence. If none has evidence, the row is absent (advance term only).
- **Normalization:** `cost = Σ w|T'−S'| / (2Σw)` ∈ [0,1].
- **No reverse pass.** It is removed, together with its tie-break. Ties go to fewer Between rows, then smaller Σ|phase − prior|. Confidence uses the margin only.
- **Preserve matched runs:** the prior candidate is kept when its cost ≤ 1.03 × the row minimum. Rows whose chosen candidate has evidence and margin ≥ 0.02 join `locked`, so `spreadRepeats` (D:132–169) and `limitFastStalls` act only on unlocked, low-confidence rows. Kept-prior (step 7) and byte-repeat copying (step 8) are accepted only if they satisfy pins, veto, adjacency and monotonicity. Otherwise refined values stay.
- **`GapScored` is a report label only.** No donor is excluded on that basis (FastSolve.cpp:1542–1543, Analysis.cpp:225–232). Exclusion never empties a row: the prior candidate stays.
- **Pins:** transitions into and out of a pinned row allow any Δ (with λ cost), so bands are never unreachable.
- **Tables:** sized by the counted actual candidates (≤ 36 per row), checked before allocation.
- **Memory additions:** retained Q/masks; native Picture + receipt in flight; the identity `formatFloats` copy (Images.cpp:32–63, M:1656–1662); cached detections (≤ 8×33×16 B per frame-role); D1 scratch.
- **A4:** RefineReport lists every row changed vs prior (row, prior, new, margin). PASS when each changed row has evidence and margin ≥ 0.02. Labels alone never pass.
- **A13:** the operator records budget, reported k and reduction, and checks k = min(128, frames) when no reduction is reported. The changed-row list must be present.
- DONE: T6/T11 implement the above; A4, A5 and A13 PASS. FAIL: a zero-support candidate wins over a supported one; an evidenced matched row is altered by a postpass.

### D9 Setup (Rv:25; overrides C10 R4:239–247, T9 R4:428, A16 R4:370, T26 R4:457)
- **Verified-reuse branch** in `runtime/setup.py`, placed **before** the guards at :35–46 and :348–365. An existing runtime is accepted only if all of these verify: `ready.json` receipt, interpreter and platform, protocol, lock hash and Face model. If accepted, only the pose step runs. If not, the existing guards apply unchanged.
- **Path refusal:** a destination that is a symlink or outside `<runtime>/models/motion-align-pose/e356612/` is refused ("Pose model path is not owned by setup.", nonzero exit).
- **Invalid file:** the invalid file is renamed to the first free `pose_landmarker_full.task.invalid[.N]` (N ≤ 9). An existing file is never replaced.
- **A16:**
  - both staged worker runs (Linux, Windows) use the staged payload whose listing hashes match;
  - "invalid download → retry", with destination untouched, and "corrupt destination → rename + download" are separate clauses.
- DONE: T9 implements the above; A16 PASS in T26. FAIL: an existing file overwritten; an unverified runtime accepted.

### D10 Fixtures and evidence (Rv:27–29; overrides §5 R4:260, §6, T19/T20 R4:458–459, T23r/T24 R4:414–415)
- **F1** (H.264 MP4 stream copy) is the stated exception to "every role is MOV". The U7 events stay verification-only, never solver inputs.
- **A6 parity** is computed in T20 after both hosts have evidence. T19's DONE excludes A6.
- **T24 adds** exact host-local commands for: output RGB32 per-frame SHA-256, timing export, and native P4 donor decode (`s-up.mov` at 3840×2160 via ffmpeg). Any missing command makes the dependent criterion INCOMPLETE.
- **A1** hashes untouched reference copies only. A11 working copies are separate files outside A1.
- **A8 cases:**
  - pin: P0 General RIFE CUDA, Target 30 → unpinned P0 donor(30) + 1 (not an event row); observed row 30 Direct with that donor;
  - cuts: the shot list is identical across G/P/M on P0;
  - hold: hold controls are hidden in G/P/M (FL BLOCKED);
  - key: the first 12 hex digits of `timingKeySha256` are printed in the existing info line.
- **Face evidence first — new T23f.** Owner: Researcher. Scope: read-only, **local text metadata only**: T3b:20–24 and the files it cites under the distribution `build/`, no media. Deliverable `…-T23f-face.md`: whether the recorded successful Nuke Face run on Shot 46 has a per-row result (file:line).
  - **FL-A:** a result exists. After user authorization of the two exact Shot 46 files, A3r/A8FL become: Nuke Face run on Shot 46 completes with detections, and its donor sequence is within ±1† of the recorded run.
  - **FL-B:** no result. FL stays BLOCKED.
  - Lips, AE FL (byte identity unproven), the original plate and other Shot 46 cells stay BLOCKED. Shot 28 FL is never run.
- **T25:** DONE only when every fixture check passes. Any blocked fixture makes T25 INCOMPLETE and keeps its dependent criteria BLOCKED.

### D11 Execution gate (Rv:31; overrides §7/§8 order and T5/T6/T7/T11/T13b–d/T25b)
- **Every build stays coherent:**
  - T5 **adds** the new `collectShots` declaration as an overload and keeps the old one. T7b migrates its callers and removes the old one.
  - T6 adds `refineTiming` alongside `refineMotion`. T11 switches D:627 and removes `refineMotion`.
  - T13b adds `acquireMask(…, MaskChannel = Alpha)` with a default. T13c/T13d pass the channel.
- T13c and T13d own the Nuke header declarations of the functions they change.
- **T11 owns the D:515–530 order:** People/mask guidance is built **before** options and progress are set (D:523–529). T7 leaves that block unchanged.
- **T25b** depends on T25 (`m-alpha.mov`) and on T17-base/T18-base, stated explicitly.
- **Missing commands:** T18a, T17/T18b, T25b and T26 are BLOCKED if T24 lacks their commands. The task stops and root asks the user.
- Any check not performed stays INCOMPLETE through T29.
- DONE: every wave build exits 0 per task. FAIL: any intermediate build broken by a signature change.

## C. Respected user items
These carry over unchanged:
- AE timeline framing (C2).
- Nuke evaluated Target as reference.
- Four largest people.
- Alpha and Luma channels.
- Original matched runs preserved (D8).
- Native-quality donors in output.
- Shot 28 three verification-only event pairs and the slowed copy.
- Shorter Sources via Extend.
- Engine reuse (C4/D5).
- Existing positive Face evidence first (D10).

No scope was added.

## D. Outstanding user decisions / blockers
1. **USER APPROVAL** of R4 + this addendum (both SHA-256 values), including the † limits (now including the ±3 fingerprint) and L1–L11.
2. **Shot 46 access:** authorization to read the two exact files named in T3b. Needed for A6b and FL-A.
3. **Original plate media** for A18. BLOCKED until supplied.
4. **A Lips (and AE Face) detection-positive pair.** BLOCKED until supplied.
5. **Prerequisite stop branches** (N3, A3, T30/T31 stop, T31 R2 refusal, FL-B) go to the user if they occur.
