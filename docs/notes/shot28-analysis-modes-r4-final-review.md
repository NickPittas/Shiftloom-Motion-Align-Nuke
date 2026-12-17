# Shot 28 Analysis Modes — Independent Final Code Review (Round 1)

**VERDICT: REVISE** (13 MUST FIX, 4 SHOULD FIX, 10 ACCEPT — reviewed exact diff `git diff 6722092a..5868256a`, 20 commits, 47 files, against `shot28-analysis-modes-r4.md`, `shot28-analysis-modes-r4-corrections.md`, `shot28-analysis-modes-T30-decision.md`, and `shot28-analysis-modes-r4-impl-status.md`).

Note on Frame Repair: `after_effects/Panel.cpp` preserves the 5-number wire for Frame Repair (`fields == 5`), and when all `.aex` binaries are built together from `5868256a`, Frame Repair behaves unchanged. One binary-ABI layout issue in `after_effects/Panel.h` is flagged below (#14).

---

## Numbered Findings

### 1. [MUST FIX] AE `applyAnalysisVisibility` hides streams that `bridge.jsx` writes via ExtendScript, and AE dock still exposes legacy Follow/Priority controls
- **Location:** `after_effects_ma2/MotionAlign2AE.cpp:863-888` (plus `609`), `after_effects/cep/index.html:18-20`, `after_effects/cep/panel.js:18-27`, `after_effects/cep/host/bridge.jsx:127-160, 325-355`, `after_effects_ma2/PanelAction.inl:43-125`
- **What is wrong:**
  1. `applyAnalysisVisibility()` sets `AEGP_DynStreamFlag_HIDDEN` on params `7` (`Follow`), `8` (`Priority`), `42` (`AnalysisSet`) unconditionally, and on `34/35` (`Hold`) and `40/41` (`Mask layer/channel`) whenever inactive. Param `42` also has `PF_PUI_INVISIBLE`. Yet `bridge.jsx:131-137, 156-157` calls ExtendScript `f(42).setValue(1)`, `f(7).setValue(...)`, `f(8).setValue(...)`, `f(40).setValue(...)`, `f(41).setValue(...)`, `f(34).setValue(...)`, `f(35).setValue(...)`. The deleted comment at base `MotionAlign2AE.cpp:586-587` explicitly warned: *"AE refuses writes to hidden streams until the next Effect Controls redraw."*
  2. `index.html:18-19` still renders the legacy `#follow` checkbox and `#priority` select (contradicting C1 / Nuke dock / AE ECW). `panel.js:19-21` drives Hold's disabled state from `#follow` instead of `#analysis`, and never hides the Hold row in General/People/Custom Mask (violating C1:72 / A8 / D10:147).
  3. `bridge.jsx:155-157` unconditionally writes `f(7)`/`f(8)` on every `apply()` even when Analysis did not change, using `input.follow`/`input.priority` when `edit == null` (Open Item #8).
- **Concrete failure scenario:**
  - Clicking **Apply settings** or **Analyse** in the AE dock fails with an ExtendScript error (`Can not 'set value' with this property, because the property or a parent property is hidden`) whenever `7`, `8`, `42`, `40/41` (switching to Custom Mask), or `34/35` (switching to Face/Lips) are hidden.
  - Selecting **Face** or **Lips** in the dock's **Analysis** dropdown leaves **Hold after** disabled because `#follow` is still unchecked.
  - Checking **Follow performance** in the dock while **Analysis** is **General** writes `follow=1` with `analysis=General`, causing `Dispatch.cpp:1679` to refuse the analysis (`"the analysis mode does not match the Follow settings"`).
- **Exact fix:**
  - `after_effects/cep/index.html:18-20`: hide the `#follow`/`#priority` row; give the Hold row an `id="holdRow"` so it can be hidden when inactive.
  - `after_effects/cep/panel.js:18-27, 109-125, 163-171`: compute effective mode `const eff = mode === 1 ? (state.savedLabel === "Face" ? 4 : state.savedLabel === "Lips" ? 5 : 2) : mode; const faceOrLips = eff === 4 || eff === 5;`. Set `$("holdRow").hidden = tab !== 0 || !faceOrLips;`, enable `#hold` when `faceOrLips`, enable `#at` when `faceOrLips && $("hold").checked`, and stop reading `#follow`/`#priority` from user input.
  - `after_effects/cep/host/bridge.jsx:127-160, 325-355`: stop calling ExtendScript `.setValue()` on hidden/conditional streams (`7, 8, 34, 35, 40, 41, 42`); in `retime`, compare `analysis`, `maskLayer`/`maskChannel` (when Custom Mask), and `hold`/`at` (when effective mode is Face/Lips) without stale `follow`/`priority` checks.
  - `after_effects_ma2/PanelAction.inl` + `after_effects/Panel.{h,cpp}`: perform writes to hidden/conditional streams (`39, 42, 7, 8, 40, 41, 34, 35`) natively via `AEGP_SetStreamValue` (which succeeds on hidden streams) and immediately call `applyAnalysisVisibility()`, writing `39/42/7/8` ONLY when Analysis actually changed relative to the read state (D3) and `40/41` ONLY when Custom Mask is pending and changed (supporting both `apply` and `analyse`).

### 2. [MUST FIX] `refineTiming` writes `DBL_MAX` into `RowChange::margin`, which `Analysis.cpp` (`ioReal`) refuses on parse
- **Location:** `engine/perf/Dispatch.cpp:845-846, 938-939` vs `engine/perf/Analysis.cpp:13, 155-157, 206`
- **What is wrong:** When no alternative candidate ≥ 0.5 frames away has evidence, `Dispatch.cpp:846` sets `margin[r] = +inf`, and line 939 writes `std::numeric_limits<double>::max()` (`~1.8e308`) into `report.changes.back().margin`. `serializeAnalysis` writes it without range check, but `parseAnalysis`/`parseFastAnalysis` runs `ioReal`, which rejects any `|v| > 1e7` (`kMaxReal`) with `"a record value is out of range"`.
- **Concrete failure scenario:** Any v2 analysis where a changed row had `alternative == +inf` (e.g. a narrow/1-donor shot or isolated supported candidate) or finite margin `> 1e7` saves an unparseable record: Nuke `restoreFast` fails immediately at publication (`Plugin.cpp:1810`), and reopening a saved AE/Nuke project fails to load the record.
- **Exact fix:** In `engine/perf/Dispatch.cpp:938-939`, clamp `RowChange::margin` to a finite cap well inside `kMaxReal`, e.g.:
  `constexpr double kMaxReportMargin = 1e6;`
  `const double reportedMargin = std::isfinite(margin[r]) ? std::min(margin[r], kMaxReportMargin) : kMaxReportMargin;`
  and store `reportedMargin` in `report.changes`.

### 3. [MUST FIX] AE Automatic on identity canvas does not lock FastSolve warp/blend rows before `refineTiming` (violates D2)
- **Location:** `engine/perf/Dispatch.cpp:1410-1452, 1477-1500`
- **What is wrong:** Corrections D2 (`shot28-analysis-modes-r4-corrections.md:59`) specifies: *"Automatic, identity canvas: FastSolve warp/blend rows keep their FastSolve recipes and fields, copied at D:548–588. They are **locked**, so refine never moves them... Only Direct rows are refined, with integerOnly, monotonic with locked neighbours... FAIL: a warp/blend recipe whose donor changed."* In `Dispatch.cpp:1437`, `locked` starts all-false, so `refineTiming` modifies warp/blend rows and lines 1491-1497 overwrite them to Direct and zero their `fieldDigest`. Also, per D2:60, when cuts are on and FastSolve timing is inactive (`!tiers`), the prior should be the shot's first matched donor `+ (t - first row) * r` clamped to the shot's donors.
- **Concrete failure scenario:** Running AE Automatic on an identity canvas (P0) produces changed donors on FastSolve warp/blend rows and strips their warp/blend recipes instead of keeping them locked.
- **Exact fix:** In `engine/perf/Dispatch.cpp`, compute `transformed` before calling `refineTiming` (before line 1437). When `!fractional && !request.settings.wholeFrames && !transformed`, set `locked[i] = true` for every row `i` with `out.recipes[i].method != 0`. In the prior loop (lines 1410-1434), when `!tiers && options.detectCuts`, compute the linear prior per D2:60 (`firstDonor + (i - shot.targetBegin) * advance`, clamped to `[shot.sourceBegin, shot.sourceEnd - 1]`) for unlocked rows.

### 4. [MUST FIX] `identityRow()` skips coverage projection for partial data windows (Nuke cropped bbox) and alpha-bearing pictures
- **Location:** `engine/perf/Dispatch.cpp:963-966, 1141-1144, 1163-1167`, `engine/perf/Shots.cpp:103-106, 223, 262`
- **What is wrong:** `identityRow(p, placement, width, height)` only checks `isIdentityPlacement(placement) && tx == 0 && ty == 0 && p.formatWidth == width && p.formatHeight == height`. It never checks whether `p`'s data window fills the format (`p.originX == 0 && p.originY == 0 && p.width == width && p.height == height`) or whether `p.alpha == Alpha::None`.
- **Concrete failure scenario:**
  - On Nuke E route (`MotionAlignNuke.cpp:870-896` crops `Picture` to `bbox ∩ format`, and `Plugin.cpp:1465` leaves `ClipPoly` empty), any Target or Source with a cropped bbox (e.g. Crop without reformat or animated bbox) or RGBA alpha at Target format size hits `identityRow == true`, filling `targetCoverage` / `nominalCoverage` with `255` everywhere and discarding bbox/alpha support.
  - On AE, an identity-placed layer with transparent alpha hits `identityRow == true` and treats transparent pixels as coverage `1.0`.
- **Exact fix:** Tighten `identityRow` in `Dispatch.cpp:963-966` and `Shots.cpp:103-106` (or check separately for full opaque coverage) to require `p.originX == 0 && p.originY == 0 && p.width == width && p.height == height && p.alpha == Alpha::None`. When placement is identity and format matches but data window is partial or `p.alpha != Alpha::None`, `solveFast` may still use `analysisQ(p)` for Q, but MUST compute `coverageQ` from `p`'s actual data window and alpha (not `fill(..., 255)`). Likewise, in `Dispatch.cpp:1138`, only run `project(p, identityPlacement(), ...)` for `sourceCoverage` when `!fullOpaque(p)` (when full-format and `Alpha::None`, `sourceCoverage` is legitimately `255` without allocating a 40×W×H temporary buffer).

### 5. [MUST FIX] `insideConvex()` in `Dispatch.cpp` and `People.cpp` returns `true` for AE's zero-area sentinel clip (`n=3, all zeros`)
- **Location:** `engine/perf/Dispatch.cpp:367-385`, `engine/perf/People.cpp:311-320, 345, 453` (producer: `after_effects_ma2/CompCanvas.inl:218-221`)
- **What is wrong:** `CompCanvas.inl:218-221` marks an off-screen/non-overlapping AE layer by setting `out.clip.n = 3` with zero vertices `(0,0)`. `Canvas.cpp:124` detects `area2 == 0` and zeroes support, but `Dispatch.cpp:367` and `People.cpp:311` (`insideConvex`) compute edge cross products that are all `0`, leaving `positive == false && negative == false` and returning `true` for every canvas pixel.
- **Concrete failure scenario:** When an AE Source layer moves completely outside the composition on some ticks, `refineTiming` and `PeopleCost` treat it as fully unclipped instead of zero support.
- **Exact fix:** Add a `clipHasArea(const ClipPoly& clip)` check (signed shoelace `std::fabs(area2) > 1e-9` and `clip.n >= 3`, matching `Canvas.cpp:117-124`) in both `Dispatch.cpp:384` and `People.cpp:345, 453`. When `clip.n != 0 && !clipHasArea(clip)`, set `usable = false` in `buildTaps` and reject the landmark in `People.cpp::extract`.

### 6. [MUST FIX] Nuke Face/Lips (`_movieCapture`) skips publication mask recheck and reads mask even when explicit Face/Lips
- **Location:** `nuke/Plugin.cpp:1183-1201, 1735-1755`
- **What is wrong:**
  1. Line 1185 sets `_settings.matchMask = vj.maskWired;` unconditionally, even when `_runAnalysis > 0` (explicit Face/Lips). Under C1:68, C8:227, and D3:66-70, only a *legacy* (`_runAnalysis == 0`) Face/Lips instance keeps its connected input-2 mask; an explicit Face/Lips instance must ignore input 2.
  2. `_movieCapture` never sets `vj.maskUsed`, leaving it `false`. Because `stageRecord()` line 1735 changed from `if (vj.maskWired)` to `if (vj.maskUsed)`, publication mask recheck is completely skipped for Follow Face/Lips.
  3. Line 1749 passes `runChannel()` to `fresh.acquireMask(...)`; Follow masks are always Alpha (C7:217 / D3a), so a stale `mask_channel = Luma` knob would cause a false mismatch.
- **Concrete failure scenario:** (a) On legacy save T25b(e) (Follow Face + input 2), editing the mask during analysis is never caught at publication. (b) On a new explicit Face/Lips node with input 2 connected, the mask is wrongly read and applied.
- **Exact fix:** In `nuke/Plugin.cpp:1184-1186`, replace lines 1184-1185 with:
  ```cpp
  vj.maskWired = acq.maskConnected();
  const bool legacyMask = vj.maskWired && _runAnalysis == 0;
  _settings.matchMask = legacyMask;
  vj.maskUsed = legacyMask;
  ```
  And in `stageRecord()` line 1749, pass `_movieCapture ? ma::perf::MaskChannel::Alpha : runChannel()`.

### 7. [MUST FIX] `Reuse.cpp::timingKey()` omits pins (`anchors`) in Fast modes (violates C4)
- **Location:** `engine/perf/Reuse.cpp:91-102`, `store/SERIALIZATION.md:94`
- **What is wrong:** `timingKey()` only serializes `settings.performance.anchors` inside `if (s.followPerformance)`. In General, People, and Custom Mask, `followPerformance` is `false`, yet pins directly steer `solveFast` (`Dispatch.cpp:1344-1365`) and C4 (R4:150) explicitly requires normalized pins in `timingKey` for all modes (only `hold` is Face/Lips-only).
- **Concrete failure scenario:** Changing a manual pin in General/People/Custom Mask produces the identical `timingKeySha256` (violating C4 and A8 key display, and requiring fragile host-side workarounds in `Plugin.cpp:1547-1563` and `MotionAlign2AE.cpp:2539`).
- **Exact fix:** Move the `pins` sort/dedup/`put(t, "pins", p)` block (`Reuse.cpp:92-97`) outside `if (s.followPerformance)` so pins are always hashed into `timingKey`, and update `store/SERIALIZATION.md:94`.

### 8. [MUST FIX] AE `readMaskRows()` / `recheckMask()` ignores `covT` on mask-absent rows, causing false publication refusals
- **Location:** `after_effects_ma2/MotionAlign2AE.cpp:2484-2493, 2886-2901`
- **What is wrong:** `Dispatch.cpp:1197-1203` defines `maskAbsent[i]` by Target-coverage-weighted `μ(t) = Σ(mask * covT) / Σ(covT) < 1/1000`. `readMaskRows()` ignores `covT` and sets `row.present = weighted` using unweighted canvas mean `Σ(mask) / (255 * kQ) >= 1/1000` whenever `ref->present == false`.
- **Concrete failure scenario:** On AE Custom Mask with a partial/cropped Target (e.g. P2/P3/P5), if a mask frame has ≥ 0.1% coverage outside the Target's canvas footprint but < 0.1% inside it, `Dispatch.cpp` marks `saved.maskRows[i].present = false`, then `recheckMask()` computes `rows[i].present = true` and throws `"The composition changed during analysis. Press Analyse again."` on an unchanged comp.
- **Exact fix:** In `MotionAlign2AE.cpp`: during fresh Analyse `recheckMask()`, verify the native mask receipt digests directly against `identity.maskExpected` (already captured for every row) alongside the canvas/binding recheck (which guarantees identical `maskPlaneCanvas` and `μ(t)`). For reuse in `reusableTiming()`, compute Target coverage `covT` on the canvas (or read Target coverage alongside the Target verification loop) and evaluate the exact `Σ(mask * covT) / Σ(covT) >= 1/1000` test in `readMaskRows()`.

### 9. [MUST FIX] Open Item #5 + A8/A13/A23 observability: `RefineReport` boxes/fingerprints unfilled, and neither host prints `RefineReport` lines or 12-hex `timingKeySha256`
- **Location:** `engine/perf/Dispatch.cpp:949-952, 1129-1214`, `nuke/Plugin.cpp:1810-1845`, `after_effects_ma2/MotionAlign2AE.cpp:2979-2988`
- **What is wrong:**
  1. `RefineReport::supportBoxes`, `maskBoxes`, and `fingerprints` are left all-zero (`Dispatch.cpp:949-952`), leaving A23/D1:44-54 unimplemented.
  2. Neither Nuke (`Plugin.cpp`) nor AE (`MotionAlign2AE.cpp`) prints the per-shot `RefineReport` info/log line (required by R4 C5:181, A13, A14-five, A23, D1:44, D7:114, D8:126) or the first 12 hex digits of `timingKeySha256` (required by D10:148 / A8).
- **Concrete failure scenario:** A4 (changed-row list), A8 (12-hex key), A13 (per-shot RefineReport line), A14-five (5-person areas), and A23 (support boxes ±1 px, mask edge boxes, 16×9 fingerprints) have no observable output on either host.
- **Exact fix:**
  1. In `engine/perf/Dispatch.cpp`: during the Reading phase (while full-resolution `CanvasPicture` / `maskPlaneCanvas` / native Source `Picture` are in memory), record per-row full-res Target support box (`cov >= 0.5`), Custom Mask edge box (`covT * mask >= 0.5`), and per-donor Source native support box (`cov >= 0.5`). After `refineTiming` (and postpasses), populate each shot's `reportRow[0..2]` (first, middle, last): `supportBoxes[i][0]` (Target box), `supportBoxes[i][1]` (chosen donor's support box mapped & clipped by `source[row]` at ±1 px canvas precision), `maskBoxes[i]` (Custom Mask edge box), and `fingerprints[i][0..1]` (16×9 block-mean u8 of Target canvas plane and chosen donor sampled at `source[row]`).
  2. Add a shared formatter `std::string formatRefineReports(const Analysis&)` (e.g. in `engine/perf/Analysis.{h,cpp}`) emitting one line per shot with `shot, kT, kS, reduced, gaps, repeats, keptPrior, absent, boxes, maskBoxes, fingerprints, changes, peopleRows, motionShare`.
  3. In `nuke/Plugin.cpp` (`stageRecord`/`emitSummary`): append `key=<first 12 hex>` to `_outcome` and log each formatted `RefineReport` line to `stderr`. In `after_effects_ma2/MotionAlign2AE.cpp` (`analyseNow`/`userChangedParam`): append `key=<first 12 hex>` to `out.message` and log each formatted `RefineReport` line via `diag()`.

### 10. [MUST FIX] Open Item #1 (confirmed): Nuke dock choosing "Use saved settings" on an unset legacy node sets `analysis_set = True`
- **Location:** `nuke/Shiftloom/native.py:315-320`
- **What is wrong:** `choose_analysis(self, index)` only returns early when `index == 0 and self.node["analysis_set"].value()`. When `analysis_set` is `False` (an unset legacy node), clicking `"Use saved settings"` falls through and sets `analysis = 0` and `analysis_set = True`, migrating the legacy node (and leaving `analysis=0, analysis_set=True` until C++ reverts it on next edit). Also, when `analysis_set` is `True`, returning without calling `self.sync_analysis()` leaves the combobox visually stuck on `"Use saved settings"`.
- **Concrete failure scenario:** On a legacy Nuke script (A11L), opening the dock and selecting `"Use saved settings"` silently flips `analysis_set` to `True`, breaking the user rule that legacy nodes stay unset until an explicit mode is chosen.
- **Exact fix:** In `nuke/Shiftloom/native.py:315-320`:
  ```python
  def choose_analysis(self, index):
      if index == 0:
          self.sync_analysis()
          return
      self.node["analysis"].setValue(index)
      self.node["analysis_set"].setValue(True)
  ```

### 11. [MUST FIX] Open Item #2 (confirmed): Reverting to "Use saved settings" collapses `People` / `Custom Mask` to `General` in both hosts
- **Location:** `nuke/Plugin.cpp:521-540, 1852`, `nuke/menu.py:18-24`, `after_effects_ma2/MotionAlign2AE.cpp:670-698, 821-836, 3548-3561`
- **What is wrong:**
  - In AE (`MotionAlign2AE.cpp:824-827`), `applyAnalysisChoice` never remembers the prior explicit mode and falls back to `legacyMode(follow, priority)`, collapsing `People` and `Custom Mask` (both have `follow=false`) to `General`.
  - In Nuke (`Plugin.cpp:525, 1852`), `_lastExplicit` is transient and starts at `0` after script load until `showPanel`/`inputChange` fires `refreshAnalysisControls()`. Reverting `analysis` to `0` from the dock or script before opening the Properties panel collapses `People`/`Custom Mask` to `General`.
- **Concrete failure scenario:** Save a project/script set to `People` or `Custom Mask`, reopen it, and click `"Use saved settings"` in the native dropdown (AE) or before `showPanel` (Nuke): the mode silently changes to `General`.
- **Exact fix:**
  - **Nuke (`nuke/Plugin.cpp`, `nuke/menu.py`):** Add a hidden `Int_knob(f, &_lastExplicit, "analysis_last", "Last explicit analysis")` (`INVISIBLE | NO_ANIMATION | NO_RERENDER`, default `0`). Update it whenever `choice > 0` in `analysisChosen()`, `refreshAnalysisControls()`, and `knobs()` store (`!f.makeKnobs() && _analysisChoice > 0`), and initialize it to `1` (`General`) in `nuke/menu.py`. In `analysisChosen()`, when `choice == 0 && analysis_set`, restore `_lastExplicit` (using `derivedFromLegacy()` only if `_lastExplicit == 0`).
  - **AE (`after_effects_ma2/MotionAlign2AE.cpp`):** Extend the `sequence_data` struct (with handle-size check in `readUi`/`writeUi`/`sequenceResetup` so legacy `sequence_data` handles upgrade cleanly without error) to store `A_long lastExplicitAnalysis` (initialized to `kAnalysisGeneral` in `sequenceSetup`, updated in `updateParamsUi`, `handleEvent(DRAW)`, and `applyAnalysisChoice` whenever `params[kParamAnalysis]->u.pd.value >= kAnalysisGeneral`). In `applyAnalysisChoice`, when `choice == kAnalysisSaved && analysisSet`, restore `lastExplicitAnalysis` (falling back to `legacyMode` only if invalid).

### 12. [MUST FIX] Open Item #4 (C7 missing-frame rule): missing on Nuke (already implemented on AE)
- **Location:** `nuke/MotionAlignNuke.cpp:348-460, 807-835` (AE already handles outside-span ticks in `CompCanvas.inl:317-328` + `MotionAlign2AE.cpp:1842-1850`)
- **What is wrong:** C7 (R4:218) requires that a missing mask frame (AE layer outside its span; Nuke outside input 2's range) be treated as mask-absent (`μ = 0` → General weights + warning `"Custom Mask: empty on K frames; General used there."`, or whole-shot refusal), while genuine read errors fail the job. AE already returns a transparent zero frame outside `[mask.inPoint, mask.outPoint)`. Nuke's `acquireMaskImpl` (`MotionAlignNuke.cpp:355-454`) never checks whether `frame` lies outside the mask op's frame range.
- **Concrete failure scenario:** In Nuke, connecting a mask `Read`/`FrameRange`/`TimeClip` spanning frames `10..40` to a `1..50` Target either fails the entire analysis (when Read `before/after = error`) or silently holds frames 10 and 40 across `1..9` and `41..50` (when `before/after = hold`), instead of marking outside-range frames mask-absent.
- **Exact fix:** In `nuke/MotionAlignNuke.cpp::acquireMaskImpl` (right after `op->validate(true)` at line 364, when `!inspect_`): if the mask op declares a multi-frame range (`iop->first_frame() < iop->last_frame()`, preserving single-frame generators like `Constant`/`Roto`) and `frame < iop->first_frame() || frame > iop->last_frame()`, skip channel presence refusals and pixel reads, zero `buf` (and `plane` if given), compute the deterministic zero `alphaDigest`, and mark the frame absent/transparent (and in `EvaluatedReader::read` for `Role::Mask`, bypass the `"has no alpha"` throw and return an all-zero `scalarMask` picture at the mask format). `Dispatch.cpp` and Nuke N path will then automatically mark those rows `maskAbsent[i] = 1` with matching publication rechecks, while genuine upstream errors inside the range still throw `HostAcquireError`.

### 13. [MUST FIX] Open Item #6 (user rule "no size limits"): hard 4096-frame and 16.7 MP caps kept/introduced in the diff
- **Location:**
  - `after_effects_ma2/CompCanvas.inl:247` (`if (end - first > 4096) refuse(...)`) — and pre-existing sibling at `after_effects_ma2/MotionAlign2AE.cpp:1456`
  - `nuke/MotionAlignNuke.cpp:1129-1134` (`v.targetHash.size()>4096 || v.sourceHash.size()>4096 || v.pins.size()>4096`, `v.followRecord.size() > (6u<<20)`, `total > (6u<<20)-16`) and `1193` (`8u<<20`)
  - `nuke/FollowNuke.cpp:684` (`a.targetWidth <= 16777216 / a.targetHeight && a.sourceWidth <= 16777216 / a.sourceHeight`)
  - `engine/perf/Analysis.cpp:462` (`n > 4096 || m > 4096` in `checkWhole`, pre-existing but touched in diff)
- **What is wrong:** Violates the user's standing "no size limits" rule:
  - `CompCanvas.inl:247` caps AE comp ticks at 4096 frames.
  - `MotionAlignNuke.cpp:1130` applies Follow's 4096-frame and 6/8 MiB caps to ALL Nuke E records (General, People, Custom Mask on CUDA/FFmpeg/Whole), regressing Fast Nuke which previously had no 4096-frame cap.
  - `FollowNuke.cpp:684` caps E records at 16.7 MP (4096×4096), rejecting 6K/8K plates even though `Analysis.cpp` allows `2^28` pixels (268 MP).
  - *(Note: `Analysis.cpp:12,14-15` `kMaxItems = 1<<20`, `kMaxCanvasSide = 65536`, `kMaxCanvasPixels = 1<<28`, `motion_align_pose.py:27` `MAX_PIXELS = 1<<28`, `kMaxPrefilterTaps = 64`, `kMaxPoses = 8`, `kBackgroundCap = 128`, and `kHeaderLimit/kReplyLimit` are R4 C2/C5/C6/C9 protocol/corrupt-file bounds far above real 4K–8K/multi-thousand-frame shots — ACCEPT unless the user wants `2^28` raised too.)*
- **Concrete failure scenario:** Any shot > 4096 frames in AE or Nuke E, or any 6K/8K plate in Nuke E (`restoreFast`), is refused despite ample RAM.
- **Exact fix:**
  - Remove the `> 4096` checks in `after_effects_ma2/CompCanvas.inl:247`, `after_effects_ma2/MotionAlign2AE.cpp:1456`, `engine/perf/Analysis.cpp:462`, and `nuke/MotionAlignNuke.cpp:1130` (rely on checked arithmetic and the existing measured memory budgets).
  - Remove the `16777216` pixel cap in `nuke/FollowNuke.cpp:684` (check `a.targetWidth > 0 && a.targetHeight > 0 && a.sourceWidth > 0 && a.sourceHeight > 0` without overflow).
  - Remove the hard `6 MiB` / `8 MiB` E-record size caps in `nuke/MotionAlignNuke.cpp:1129-1135, 1193` (and `Analysis.cpp:546` for `Parse::FastOnly`) or scale with actual row count rather than capping valid long-shot E records.

### 14. [SHOULD FIX] `ShiftloomAction` inserts 4 fields before `effect`/`error`/`completed`, breaking ABI with older `FrameRepairAE.aex`
- **Location:** `after_effects/Panel.h:7-15`
- **What is wrong:** `maskLayer`, `maskStage`, `maskChannel`, `analysis` were inserted in the middle of `ShiftloomAction` (before `effect`, `error`, `completed`) without changing `magic = 0x534c5031`. Both `.aex` plugins work when deployed together from `5868256a`, but any mismatched `ShiftloomControls.aex` / `ShiftloomFrameRepairAE.aex` pair would silently corrupt memory instead of rejecting.
- **Concrete failure scenario:** Installing `ShiftloomControls.aex` without replacing `ShiftloomFrameRepairAE.aex` crashes Frame Repair on any dock action.
- **Exact fix:** Move `int maskLayer = -1, maskStage = -1, maskChannel = -1, analysis = -1;` to the end of `ShiftloomAction` (after `bool completed = false;`).

### 15. [SHOULD FIX] Open Item #9: `Installer.cs` requires the pose model file but does not load-test it with `PoseLandmarker`
- **Location:** `packaging/windows/Installer.cs:161-166`
- **What is wrong:** `Installer.cs:163` adds `Require` for `pose_landmarker_full.task` and line 302 adds `models/motion-align-pose/e356612` to swap keys (satisfying the literal wording of C10:246), but line 166 only load-tests `FaceLandmarker`, not `PoseLandmarker`.
- **Concrete failure scenario:** A corrupt or truncated `pose_landmarker_full.task` (non-empty) passes Windows installer verification and only fails later when the user runs People mode.
- **Exact fix:** In `packaging/windows/Installer.cs:161-166`, append `; m.tasks.vision.PoseLandmarker.create_from_model_path('models/motion-align-pose/e356612/pose_landmarker_full.task').close(); print('Pose OK')` inside the existing `Run(face, ...)` check and update the `Step` text to `"Loading the Face and Pose models in the bundled environment"`.

### 16. [SHOULD FIX] AE v1 legacy reuse (`reusableTiming`) can mis-select `tickTg` when `tickTg` and `tgNative` share `[k0, k0+n)`
- **Location:** `after_effects_ma2/MotionAlign2AE.cpp:2522-2548`
- **What is wrong:** `reusableTiming()` checks `targetKeysAre(tickTg)` first. If a legacy v1 save has a Target with the same `[k0, k0+n)` as `tickTg` (e.g. `0..49`) but different `te` or `fd`, it picks `tickTg` (`nativeRows = false`), fails `verifyForRender`, and never falls back to `tgNative`, breaking A10L.
- **Concrete failure scenario:** Switching engines on a legacy v1 save whose Target has the same frame count/start as the comp but a sub-frame offset or rate difference refuses action 9 instead of reusing v1 timing.
- **Exact fix:** In `MotionAlign2AE.cpp:2532-2560`, if `targetKeysAre(tickTg)` succeeds on a `v1` manifest (`!sameCapture(tickTg, tgNative)`) and `verifyForRender` or the `analysis.targetFps != rowRate` check fails, retry once with `tg = tgNative; nativeRows = true;`.

### 17. [SHOULD FIX] Open Item #10b: MSVC C4244 `int64_t` → `double` warning in `PanelAction.inl:139`
- **Location:** `after_effects_ma2/PanelAction.inl:139`
- **What is wrong:** `double v = donors[0].ordinal;` implicitly converts `std::int64_t` to `double`. Benign in practice (exact for frame ordinals up to `2^53`), not a correctness bug.
- **Exact fix:** Change line 139 to `double v = static_cast<double>(donors[0].ordinal);` to silence C4244.

---

## Confirmed ACCEPT Rulings (Open Items & Implementer Notes)

18. **[ACCEPT] Open Item #3a (T7-4) — Alpha-less derived masks become mask-absent:** Matches corrections D3(b) (`corrections:67`: Nuke derived Custom Mask without alpha stays unguided, no refusal/warning; AE has no legacy mask per C1:64).
19. **[ACCEPT] Open Item #3b (T7-5) — `μ < 1/1000` rows become unguided (`V0` / 255):** Matches R4 C7:218 + D6:107 + L6:508.
20. **[ACCEPT] Open Item #3c (T7-6) — Explicit General ignores connected mask:** Required by R4 C1:52, C1:68, C8:227, A12:366.
21. **[ACCEPT] Open Item #3d (T13c) — "Keep whole Source frames" + Warp/blend routes E whole:** Matches R4 C3 table (`r4:127`) and existing tooltip (`Plugin.cpp:393`); old saved N records keep playing unchanged (L6).
22. **[ACCEPT] Open Item #7 (T7b-1) — Skip D1 animated-Source refusal for Nuke:** `Shots.cpp:155` skips when `origin == kCanvasOriginNuke`, matching D1 (`corrections:43`: *"Nuke Source placement is identity, so Nuke is never affected"*).
23. **[ACCEPT] Open Item #8 (partial) — `maskStage = -1` from CEP bridge and Saved label from Follow/priority:** ExtendScript cannot read AE layer-param stages and `PanelAction.inl:106` enforces `ALL_EFFECTS` + cycle-safe check; AE has no legacy mask (C1:64), so deriving Saved label from Follow/priority is exact.
24. **[ACCEPT] Open Item #10a — Windows AE CMake compiles and links `engine/perf`:** Confirmed from `cmake/EngineFollowPerformance.cmake:18-35` (lists all 15 `engine/perf/*.cpp` TUs in `shiftloom_ma_perf`) and `cmake/AfterEffectsMotionAlign2.cmake:24-29, 75` (requires and links `shiftloom_ma_perf` into `ShiftloomMotionAlign2AE`). `build.log` had 0 lines matching `engine/perf` because MSBuild prints bare filenames and incremental builds of `5868256a` did not recompile up-to-date `shiftloom_ma_perf` objects.
25. **[ACCEPT] `runtime/setup.py` + `runtime/motion_align_pose.py` + packaging lists (T9, T14e):** Verified-reuse branch before existing guards, owned-path symlink refusal, `.invalid[.N]` quarantine (N ≤ 9), `POSE_ATTEMPTS = 3` retry without touching destination, exact Hugging Face URL/size/SHA-256, and all 7 packaging/staging lists match C6/C10/D9.
26. **[ACCEPT] Remaining engine/host implementer notes (T6-1..7, T7-1, T7b-4..6, T10a, T10b, T13b):** Sound interpretations within the spec (subject to Fixes #2, #3, #4, #5, #9, #12 above).
27. **[IMPLEMENTED / UNVERIFIED] AE placement premises P1–P5 (`CompCanvas.inl`):** Matrix convention (`Artie` row-vector), PAR scaling about anchor, and masked-bounds clipping match `shot28-analysis-modes-T30-decision.md` statically; remain IMPLEMENTED / UNVERIFIED until AE host test T20.

---

## Bounded Implementer Fix Tasks (Ready to Dispatch)

### Fix-1: Engine refinement, canvas support, timing key, A23 reports, and Whole Follow cap
- **Purpose:** Fix all engine-layer correctness, A23 observability, and timing-key defects in `engine/perf/`.
- **Findings covered:** #2, #3, #4, #5, #7, #9 (engine half), #13 (`Analysis.cpp`).
- **Files:** `engine/perf/Dispatch.cpp`, `engine/perf/People.cpp`, `engine/perf/Shots.cpp`, `engine/perf/Reuse.cpp`, `engine/perf/Analysis.h`, `engine/perf/Analysis.cpp`, `store/SERIALIZATION.md`.
- **Changes:**
  1. Lock Automatic identity-canvas warp/blend rows before `refineTiming`, and add `!tiers && detectCuts` nominal prior (D2).
  2. Clamp `RowChange::margin` to `<= 1e6` before storing.
  3. Tighten `identityRow()` in `Dispatch.cpp` and `Shots.cpp` to require full data window (`origin == 0`, `width/height == format`) and `Alpha::None` before assuming constant-255 coverage; avoid unnecessary `project(identity)` allocation on full-format opaque Source frames.
  4. Reject zero-area `ClipPoly` (`|area2| <= 1e-9`) in `Dispatch.cpp::buildTaps` and `People.cpp::extract`/`buildTaps`.
  5. Move `pins` out of `if (s.followPerformance)` in `Reuse.cpp::timingKey()` and update `store/SERIALIZATION.md`.
  6. Populate `RefineReport::supportBoxes`, `maskBoxes`, and `fingerprints` (at ±1 px canvas precision for boxes) in `Dispatch.cpp`, and add `formatRefineReports(const Analysis&)` in `Analysis.{h,cpp}`.
  7. Remove the `n > 4096 || m > 4096` cap in `Analysis.cpp::checkWhole` and lift the 8 MiB `Parse::FastOnly` limit in `Analysis.cpp:546`.

### Fix-2: Nuke host fixes (mode persistence, movie mask recheck, C7 missing mask, size caps, report logging)
- **Purpose:** Fix Nuke C++ plugin correctness, C7 missing-frame handling, arbitrary size caps, and A8/A13/A23 output.
- **Findings covered:** #6, #9 (Nuke half), #11 (Nuke half), #12, #13 (Nuke caps).
- **Files:** `nuke/Plugin.cpp`, `nuke/MotionAlignNuke.cpp`, `nuke/FollowNuke.cpp`, `nuke/menu.py`.
- **Changes:**
  1. Persist `_lastExplicit` via hidden `analysis_last` knob (`Plugin.cpp`, `menu.py`) so reverting to `"Use saved settings"` restores `People`/`Custom Mask`.
  2. In `_movieCapture` (`Plugin.cpp:1184-1186`): enable `matchMask` and `vj.maskUsed` only when `_runAnalysis == 0` (legacy Face/Lips), and pass `MaskChannel::Alpha` in `stageRecord()` line 1749 for `_movieCapture`.
  3. In `MotionAlignNuke.cpp::acquireMaskImpl` and `EvaluatedReader::read`: treat frames outside a multi-frame mask op's `[first_frame, last_frame]` as transparent/mask-absent without refusing.
  4. Remove the 4096-count caps (`targetHash`/`sourceHash`/`pins`) and 6/8 MiB E-record caps in `MotionAlignNuke.cpp:1129-1135, 1193`, and remove the `16777216` pixel cap in `FollowNuke.cpp:684`.
  5. Append the 12-hex `timingKeySha256` prefix to `_outcome` and emit `formatRefineReports()` lines to `stderr`.

### Fix-3: Nuke dock sentinel no-op
- **Purpose:** Prevent selecting `"Use saved settings"` in the Nuke dock from setting `analysis_set` on unset legacy nodes.
- **Findings covered:** #10.
- **Files:** `nuke/Shiftloom/native.py`.
- **Changes:** In `choose_analysis(self, index)`, if `index == 0`, call `self.sync_analysis()` and return without writing `analysis` or `analysis_set`.

### Fix-4: After Effects host fixes (hidden-stream dock writes, mode persistence, mask recheck, v1 reuse, caps, ABI, reports, C4244)
- **Purpose:** Fix AE C++ effect and panel-action bugs so dock applies succeed on hidden streams, explicit modes persist, mask recheck/v1 reuse work, size caps are lifted, and Frame Repair ABI stays safe.
- **Findings covered:** #1 (C++ half), #8, #9 (AE half), #11 (AE half), #13 (AE caps), #14, #16, #17.
- **Files:** `after_effects/Panel.h`, `after_effects/Panel.cpp`, `after_effects_ma2/CompCanvas.inl`, `after_effects_ma2/MotionAlign2AE.cpp`, `after_effects_ma2/PanelAction.inl`.
- **Changes:**
  1. Move `maskLayer, maskStage, maskChannel, analysis` to the end of `ShiftloomAction` in `Panel.h`.
  2. Add native `AEGP_SetStreamValue` writes for hidden/conditional Analysis/mirror/mask/hold streams (`39, 42, 7, 8, 40, 41, 34, 35`) plus `applyAnalysisVisibility()` in `PanelAction.inl` (supporting both dock `apply` and `analyse`/`retime`, honouring D3 no-write on unchanged Analysis).
  3. Persist `lastExplicitAnalysis` in upgradable `sequence_data` (`MotionAlign2AE.cpp`) and restore it in `applyAnalysisChoice`.
  4. Fix `readMaskRows()` / `recheckMask()` (`MotionAlign2AE.cpp`) to match `Dispatch.cpp`'s `covT`-weighted `μ(t)` (and verify native receipts directly on fresh Analyse).
  5. Add `tgNative` retry fallback in `reusableTiming()` for legacy v1 saves whose `[k0, k0+n)` equals `tickTg`.
  6. Remove the `> 4096` caps in `CompCanvas.inl:247` and `MotionAlign2AE.cpp:1456`.
  7. Append the 12-hex `timingKeySha256` prefix to `out.message` and log `formatRefineReports()` via `diag()`.
  8. Cast `static_cast<double>(donors[0].ordinal)` in `PanelAction.inl:139`.

### Fix-5: After Effects CEP dock UI & bridge cleanup
- **Purpose:** Hide legacy Follow/Priority controls, drive Hold visibility from Analysis mode, and stop writing hidden streams from ExtendScript.
- **Findings covered:** #1 (CEP half).
- **Files:** `after_effects/cep/index.html`, `after_effects/cep/panel.js`, `after_effects/cep/host/bridge.jsx`.
- **Changes:**
  1. Hide the `#follow`/`#priority` row in `index.html`; hide `#holdRow` whenever effective Analysis mode (including `savedLabel`) is not Face/Lips in `panel.js`, and drive `#at` enabled state from effective Face/Lips + `#hold`.
  2. Remove ExtendScript `.setValue` calls on hidden streams (`7, 8, 34, 35, 40, 41, 42`) in `bridge.jsx`; send pending Analysis/mask/hold values through the native panel action coordinated with Fix-4; update `retime` guard to check effective Face/Lips hold without stale `#follow`/`#priority`.

### Fix-6: Windows installer pose model load check
- **Purpose:** Verify `PoseLandmarker` loads the bundled pose model during Windows installer verification.
- **Findings covered:** #15.
- **Files:** `packaging/windows/Installer.cs`.
- **Changes:** Add `PoseLandmarker.create_from_model_path('models/motion-align-pose/e356612/pose_landmarker_full.task').close()` next to `FaceLandmarker` at line 166 and update the step label at line 161.
