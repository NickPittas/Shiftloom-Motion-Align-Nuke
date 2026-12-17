# Motion Alignment M1 — execution plan revision 3

**Status:** READY FOR INDEPENDENT REVIEW; NOT SUBMITTED BY THE PLANNER. No plan review approval, plan approval, runtime approval, cross-platform pixel acceptance, or release approval is recorded.  
**Planner:** Kimi 3.1, Planner role only.  
**Scope:** M1 only — the shared deterministic engine, offline CLI, and native Nuke 17.1 Linux/Windows plug-ins. Nuke 17.0, After Effects, and Shiftloom integration remain deferred and have no tasks here.  
**Change control:** T03 independently reviews this exact revision and every bound attachment. T04 obtains explicit user approval of M1 and §3's controls. Any substantive later change to scope, algorithms, tasks, DONE/FAIL conditions, or controls requires an r4 review and explicit approval. Bug repair follows separate diagnosis, implementation, and independent exact-diff review without requiring feature-scope approval.

## 0. Exact review packet

Hashes were verified locally with `sha256sum`. Files are preserved unchanged.

| Attachment | SHA-256 |
|---|---|
| `docs/implementation/motion-alignment-plugins-plan-r1.md` | `4f478e55bbda93b2a0b40ff6d86e82dcf9afe242d6f2cd9c1cb27460eba81bfd` |
| `docs/implementation/motion-alignment-engine-contract-r1.md` | `e27fbd97da665ffef0390f9583559df302bf55599453870f0c964f370ba3e7c8` |
| `docs/research/motion-alignment-reuse-r1.md` | `4e025bfd529c5e9a2df1fa094e3365d3ba2fcfb4ce8f943a5df3bb50e31c27e7` |
| `docs/implementation/motion-alignment-nuke17.1-contract-r1.md` | `e4ff54f613c3bb21f3e26d813a5ff0750f2ff9ddfad919478ae1c4bb05ff0dee` |
| `docs/implementation/motion-alignment-plugins-plan-r2.md` | `df1fce4ecdd0529a347cd93b5d3ab4f2b12216593786eaf8aa7660cfd66f40da` |
| `docs/reviews/motion-alignment-plugins-plan-r2-review.md` | `56c1806a84e199c3d0ed984b8c47c752d69a8d6e77af7ddf3934ed11981ff9b2` |
| `docs/implementation/motion-alignment-host-proxy-contract-r2.md` | `5a6581456f703ba3049380c7ff464711c8552c872da67fccedd8c221fd971f11` |
| `docs/implementation/motion-alignment-memory-contract-r2.md` | `1fac4b0bb654ddb32fc28e9759d1000e20235e977de732356076dce20b3f38b3` |
| `docs/implementation/motion-alignment-blind-protocol-r2.md` | `e8c944d437419449d5255d2275a2eb688d79b2357debda236c2ed35359d776f9` |
| `docs/research/motion-alignment-build-policy-r2.md` | `d49938abefa6d5279c4c3f77652f3fd37276ad9c508319622fc59a98866e8d26` |
| `docs/implementation/motion-alignment-nuke17.1-contract-addendum-r2.md` | `b4128d0c4bd2087ba083d3627840599c22d6c8b7a55fa21a7eff605984572832` |
| `docs/implementation/motion-alignment-parity-protocol-r2.md` | `152cece140a64de5c308383ff5d547e48c45097a5977fd80b49d9ecc8df3b7bd` |

All four formerly missing r2 protocols now exist and are incorporated below, not deferred as future promises. T01/T02 are the only remaining bounded documentation prerequisites, covering the SDK addendum's D-T03-7 and D-T03-9.

### User-approved sequencing item only — D4-P

The user explicitly decided: **“Decide after comparing real renders from Mustafar and Kamino-3. Keep cross-platform pixel acceptance open until then.”**

This approves only the evidence sequence. It is not plan approval, a pixel tolerance, a waiver, or acceptance of any parity option. R3 therefore:

- requires independent, qualified Nuke 17.1v2 real renders on Mustafar/Linux and Kamino-3/Windows from identical canonical inputs and equivalent reviewed settings;
- requires exact donor/repair decisions, byte-deterministic results within each host, and frame-by-frame visual quality on each host before comparison;
- preserves both render sequences, provenance, raw measured differences, and a native frame-steppable comparison for the user;
- leaves **D4-P cross-platform pixel acceptance OPEN** through planning review, plan approval, builds, and evidence collection;
- requires the user's explicit D4-P decision at T26 before final cross-platform acceptance, M1 DONE, or release; and
- treats donor/repair disagreement or either host's independent visual-quality failure as a separate FAIL, never something D4-P can excuse.

No common-libm investigation or prior R-1/R-2/R-3 option is required or adopted.

## 1. Disposition of every r2 review finding

### Finding 1 — missing prerequisites and arithmetic policy

**Addressed.** §0 binds the actual host-proxy, memory, blind, build-policy, SDK-addendum, and parity artifacts with hashes. Build policy DP1–DP8 is frozen before review: OpenCV 4.12.0, core/imgproc/video, SSE2 with empty dispatch, no IPP/OpenCL/ITT/TBB/OpenMP, strict per-platform FP flags, and identical arithmetic policy for dependency and engine translation units. T03 reviews the complete packet; T04 follows it. B6 held-out unavailability remains a final completion blocker.

### Finding 2 — calibration order and preservation controls

**Addressed.** T09 implements the validated direct/one-DIS-warp/two-independent-DIS-donor candidate ladder, generated-only reconstruction, and adjacent-frame residuals **before** T11 derives any residual threshold. The same functions produce T17's final frozen decisions. Calibration sees only the two allowlisted movies and aggregate statistics; no manually influenced output, report membership, per-index flag, or legacy method count is an input.

T11 uses the fixed robust rule in §5 without selecting a quantile after seeing output. T23's custodian-sealed acceptance includes known-good Source-derived preservation controls, negative controls, adjacent-frame visual review, numerical residuals, donor/provenance, and transitions. Manual evidence is exclusively post-freeze. R3 deliberately does not republish sealed frame identities; the custodian binds the previously identified false-confidence, generated-donor, and new-shot facts into the sealed manifest.

The blind protocol's affine/SSIM/LPIPS-free candidate proposals, `direct < 2-warp < 1-warp` tie order, and ×8 cut rule are **not adopted**: they are not the validated algorithm. Engine contract §§1–7 remains authoritative. Its preservation comparison against Target output pixels is also corrected: output preservation compares against sealed **Source-derived** accepted renders; Target pixels are residual references only.

### Finding 3 — memory and per-donor determinism

**Addressed.** §6 corrects the six descriptor arrays to **460,800 B/frame/input** and **14,745,600 B** for two 16-frame caches. It also corrects the research draft's fine-core addition and inconsistent render terms, separates Y8/float/serialized/parsed/host allocations, and imposes a hard two-generation admission rule rather than allowing repeated supersession to grow retained records.

T17–T19 record actual peaks, concurrency, and two distinct warped donors. A nonzero slip that changes donors must produce corresponding per-donor field evidence; return-to-auto must restore both original field hashes and exact automatic output on that host.

### Finding 4 — SDK launch, binding, identity, and races

**Addressed.** §7 adopts the SDK addendum's corrections: `Execute::generateOp(this, opInputIndex, frame, view)` returns the actual input op; rows come from that returned op, never a re-fetched `input0()`; `generateOpGraphForInput` returns a location; the installed `NormaliseExecute.cpp` supplies registration; and nonexistent `generateOpForInput`/`input_frame` calls are prohibited.

T01/T02 bound the two remaining documentation questions without app testing. T13 implements whole-range identity capture, hash-only revalidation at publication, one immutable result, job/lifetime tokens, and no pointer survival past `Execute::reset`. T18/T19 independently trigger and observe every publication, supersession, deletion, save, and input-mutation race with finite stop conditions. Documentation is never relabeled runtime proof.

### Finding 5 — proxy-to-DIS conversion

**Addressed.** §4 fixes DIS input to continuous `CV_8UC1`: presented working-space RGB → Rec.709 float luma ×255 → finite rejection → clamp [0,255] → `cvRound`/`saturate_cast<uchar>`. Descriptors, tiles, residuals, and DIS consume the same Y8 samples. Float donors remain untouched. Negative/overbright values saturate only in analysis buffers; zero-alpha nonzero RGB contributes luma and is preserved in donors; missing alpha is accepted and recorded; non-finite input becomes `unresolved` with cause `non-finite input`.

`BORDER_REFLECT_101` remains binding, confirmed by `repair.py`'s actual `cv.remap(..., borderMode=cv.BORDER_REFLECT_101)`. The host-proxy proposal P-b for `BORDER_CONSTANT` is rejected. Empty DIS input flow/no temporal prior and explicit `INTER_LINEAR` are adopted. Unobservable color metadata is recorded as unavailable, never claimed detected. The host-proxy addendum's proposed Researcher-run T01b app observation is reassigned to post-change Verification Workers; Researchers do not test apps.

### Finding 6 — exact frame-local state

**Addressed.** §3/§7 require `set_animated` before writes, `is_key_at(F)` for exact presence, `get_value_at(F)` for value, `set_key_at`/`set_value_at` for writes, and `remove_key_at(F)` for return-auto/clear-reviewed. Present-zero differs from absent. Reviewed state has one authority: the animated `reviewed` knob; MA1 contains no reviewed flag. A hidden per-frame epoch companion keeps keys from an replaced input identity preserved but inert, while allowing new frame-local edits. T18/T19 verify zero override persistence, Before/After, reviewed clearing, navigation, F±1 cache/pixel preservation, and exact return-auto after reopen.

### Finding 7 — build graph, packaging, gate ownership, and integration

**Addressed.** T08 owns the minimal root CMake/CLI manifest/target before T09's first algorithm build. §8 names actual targets, executable/probe/package/output directories, manifest producers, and clean commands. OpenCV source is an input; build/install prefixes are distinct outputs.

T05–T07 apply the already-selected arithmetic/loader policies instead of asking implementers to invent them. Linux uses private shared OpenCV with `$ORIGIN`; Windows primarily static-links OpenCV with `/MD`; fallback triggers return to review. T13 adapter, T14 Linux package, and T15 Windows package are separate. Package manifests hash every payload file, including OpenCV libraries/static inputs, plug-in, notices/licenses, and any CRT fallback. Runtime loaded paths are recorded, not inferred from imports.

Every task uses literal `- [ ] T<n>:` syntax, action checklists, one verification owner with sole check-off, DONE/FAIL, dependencies, evidence, and next gate. T18/T19 are independent primary v2 host rows; T20 compares only their sealed artifacts. T25 names a non-root Integrator and Integration Reviewer for the exact verified commits.

## 2. Fixed M1 behavior

- **Source** means generated imagery, Nuke user input **1**. **Target** means original/reference imagery, Nuke user input **0**. Output uses Target timing/geometry but only generated Source pixels and alpha. Target pixels never enter reconstruction output.
- Every Target×Source pair receives the initial comparison: **747 × 713 = 532,611** on the authorized calibration pair. Both disjoint spatial samples, independent fine checks, forward/backward interval checks, fractional exposure fitting, DIS MEDIUM, and direct/one-/two-donor reconstruction remain as evidenced in the engine contract. No cadence prefilter, early candidate dropping, hardcoded index, report-derived flag, or method-count target exists.
- Initial analysis uses 640×360 Y8; fine and residual analysis uses 960×540. Stable lowest-index ties and versioned operation order apply everywhere.
- Flow is `calc(TargetY8, SourceDonorY8)` per donor. Each two-donor field is independent. Flow is upscaled with explicit `INTER_LINEAR`, independent X/Y ratios, then `cv::remap(..., INTER_LINEAR, BORDER_REFLECT_101)` on Source RGBA. Blend is `(1-u)*A + u*B`.
- MA1 stores decisions, donors, weights, diagnostics, identities, and counters—not full flow fields. Fields regenerate deterministically from current Target/Source proxies. A different process receives the same persisted record and inputs; there is no farm cache.
- Original media and saved corrections are preserved. Invalid identity never silently reuses analysis. Abort/failure retains the last complete record.
- No Nuke 17.0, AE, Shiftloom, new UI layout, publication, or regression-test work is dispatched by M1.

## 3. Native controls submitted for user approval

| Control/state | Exact behavior |
|---|---|
| **Analyze** | `PyScript_knob` opens the documented render panel for this node and recorded Target range. One job captures immutable whole-range identities. Progress = `(frames acquired + frames solved)/(2 × frame count)` with one current-activity message. A complete MA1 publishes only after final whole-range validation. |
| **Abort** | Cooperative cancel plus `aborted()` checks during rows and computation. No partial result publishes; previous MA1 remains. Abort returns by the end of the current bounded analysis-frame acquisition/compute pass or the check FAILS. |
| **Find next flagged** | Moves strictly forward to the first current-epoch frame where MA1 `needs_review` is true and no active exact `reviewed` key exists. No wrap. If absent, frame stays put and status says `No unreviewed flagged frames`. |
| **Revisit** | Returns to the frame occupied before the latest Find-next navigation; clears only that navigation entry. No analysis/manual/review change. |
| **Before / After** | Before ignores only the current frame's active slip and uses stored automatic donors. After includes active slip. Target comparison uses Nuke's ordinary viewer input; there is no Target-output mode. |
| **Slip** | Exact-frame integer key. Zero is a present override; nonzero offsets both selected donors, clamps within the matched Source shot, preserves `u`, sets `clamped manual` when clamped, and changes only F. |
| **Reviewed** | Exact-frame Boolean key. Clearing removes the key at F and makes a still-flagged frame eligible again. Reviewed is never stored in MA1. |
| **Return to auto** | Removes only F's slip key; restores exact automatic donors/fields/pixels and leaves reviewed unchanged. Neighbor keys and outputs are unchanged. |
| **Reanalysis / changed identity** | Successful reanalysis with the same input identity preserves active slip/review keys. A changed identity increments the current epoch after successful publication. Old keys remain saved with their old epoch but are inert; a new slip/review write at F writes the current epoch at F only. |
| **Save/reopen** | MA1, exact keys, epochs, and review mode round-trip through ordinary Nuke serialization. Mid-job save contains the last complete state. Fresh-process matching identities regenerate fields without reanalysis. |

Observable states include `analysis required`, `identity changed`, `unsupported channel`, `geometry error`, `shot mismatch`, `unresolved`, `non-finite input`, `fine-check rejected`, `mixed`, and `clamped manual`. Unobservable working-space declarations are identified as unavailable in provenance, not exposed as a pretend detector.

## 4. Frozen host-proxy and geometry contract

1. Require R/G/B channels; missing alpha is `alpha=absent`, not an error. Extra channels are ignored. Requested rows are copied into owned contiguous buffers before OpenCV calls.
2. Treat presented RGBA as premultiplied-by-convention; never divide/multiply by alpha or zero RGB when A=0. Rec.709 weights apply to presented working-space values without a display transform. Unknown primaries are an acknowledged estimator approximation, not silently corrected.
3. `Yf = (0.2126R + 0.7152G + 0.0722B) × 255` in written float32 order under §8's strict flags. Any non-finite RGB/Yf rejects that pair as `unresolved / non-finite input` before DIS.
4. Clamp Yf to [0,255], then `saturate_cast<uchar>(cvRound(Yc))`; SSE2 round-half-to-even applies. No other rounding path. Quantization never touches render donors/output.
5. Pixel-center-aligned area resampling maps full-size formats to Q/F. Outside-bbox samples are transparent black. Nonzero format/bbox origins are explicitly translated; flow itself is scaled, not origin-shifted.
6. Source/Target are supported iff reduced `(width × PARx)/(height × PARy)` is exactly equal. PAR is ignored in proxy resampling and preserved in output metadata. Any axis below DIS's documented minimum is `geometry error` before `calc`.
7. Direct render checks out one Source donor only. Single/two-warp render additionally checks out current Target for Y8 flow regeneration and one/two Source donor full bboxes plus one-pixel apron. `_request` declares every consumed input.
8. `reconstruct` receives Source donors, fields, blend, and Target metadata only. It has no Target-pixel argument.

## 5. Blind candidates, residuals, thresholds, and sealed acceptance

### 5.1 Threshold-independent production — T09/T11 order

For every Target frame, before any residual threshold exists:

1. Run engine-contract all-pairs matching, anchor/interval checks, fine rank, shot correspondence, and fractional exposure.
2. Build the same-shot ordered donor list: three stable nearest-exposure donors plus eligible previous donor. Apply the evidenced exposure-range rule and deterministic fallback.
3. For each eligible donor produce a direct candidate and an independent DIS-warp candidate. Where bracketing pre/post donors exist, independently warp both and produce the `u` blend. Apply the evidenced option penalties 1.0/1.01/1.02 and strict `(score, option order)` ordering.
4. Retain the provisional minimum-score option without a B3 gate. Also retain accepted-direct candidates for their mandatory residual recheck. This provisional selection is only a calibration vehicle, not a final accepted result.
5. Produce 960×540 candidate outputs and the exact engine-contract spatial residual. Compute temporal residual from previous/current/next **provisional displayed outputs** against the corresponding Target neighbors, clipped to the Target shot. Never cross a cut. A one-frame shot has empty temporal differences and is recorded as such, not compared across shots.
6. Store per-frame candidate/residual artifacts only inside the sealed calibration workspace. The calibration operator and calibration reviewer receive aggregate statistics, not a per-index report.

The affine candidate definitions in the research blind protocol are replaced by these steps. No new estimator or acceptance count is introduced.

### 5.2 Fixed B3 derivation

T11 computes the following in float64 with stable sorting over all 747 provisional outputs, separately for spatial residual `S` and temporal residual `M`:

```text
median(x)       = middle value, or arithmetic mean of the two middle values
MAD(x)          = median(abs(x - median(x)))
threshold(x)    = median(x) + 3 × 1.4826 × MAD(x)
```

- Non-finite residual input is a calibration FAIL, not silently omitted.
- If MAD is zero, threshold equals median; no epsilon is added.
- Public `calibration-bundle.json` contains only the two medians, MADs, thresholds, frame/comparison counts, algorithm/schema versions, and hashes of the sealed aggregate inputs/environment. It contains no per-frame rows or report information.
- The constants 3 and 1.4826 are a pre-registered robust-outlier rule submitted for review/user approval, not values fitted from observed output. Any different rule requires a new plan revision and a new blind round.
- T12 integrates exactly these two thresholds. Final options are considered in the frozen `(score, option order)` order; the first with both residuals ≤ its threshold is selected. A retained direct must also satisfy structural/fine/shot gates and both residuals. If none passes, the deterministic safe Source fallback remains flagged `unresolved`/`shot mismatch`.
- T17 runs the same production functions and freezes all 747 final decisions before any sealed evidence is opened.

### 5.3 Sealed known-good and reported-frame post-check — T23

A named Custodian, not a calibrator, implementer, calibration reviewer, or acceptance evaluator, receives prior manual material only after T17's freeze. The Custodian records hashes and opaque handles for:

- known-good Source-derived automatic outputs that must be preserved;
- known-bad/negative comparators that must not satisfy the preservation criterion;
- the 44 previously reported cases, including the nine false-confidence cases, without exposing their identities to blind personnel;
- generated-donor/provenance facts and new-shot transition facts already present in the evidence; and
- untouched comparison cases selected by a recorded deterministic sampling rule.

R3 does not expose their frame identities to blind personnel. Sealed acceptance separately records:

1. **Visual:** adjacent-frame playback for every sealed case on each host, with PASS/FAIL/UNRESOLVED and verbatim observation. UNRESOLVED never counts as PASS.
2. **Numerical:** frozen spatial/temporal residuals and measured comparison against sealed Source-derived accepted renders under the same-host exact rules and the open cross-host D4-P boundary. Target is a residual reference only, never preservation output.
3. **Donor/provenance:** exact expected donor/method/shot where the sealed contract establishes it; a custodian-approved alternate must be explicit, not improvised by the evaluator.
4. **Transition:** no cross-shot donor, geometry pop, duplicated/dropped content, or new adjacent-frame flicker; cut and non-cut strata are reported separately.

The control set is valid only if known-good controls PASS and negative controls FAIL the preservation check. A non-discriminating control set makes the round INVALID/UNRESOLVED, not a product pass. Aggregate PASS requires every required case and control to pass with no unresolved item. Any leakage voids the round; no retune is permitted.

### 5.4 Held-out B6

At least two genuinely novel pairs are required: one with a different frame-rate ratio and one with internal cuts. Their identities remain undisclosed to calibration/implementation until after T17. No post-disclosure tuning is allowed. Missing clips/owners remain explicit BLOCKED rows and prevent final M1 DONE unless the user explicitly approves a reduced final scope in a later revision; silence is not acceptance.

## 6. Corrected memory, concurrency, and field verification

### 6.1 Corrected fixed accounting

Let `Q=230,400`, `F=518,400`, `P=full_w×full_h`, `N=N_t+N_s`, `K=node count`, `R=concurrent renders`, `M=serialized MA1 bytes`, and `M'=measured parsed record bytes`. `C_analysis` is measured OpenCV/internal scratch for the active analysis/candidate phase; `C_cv` is measured per active render. `C_analysis`, `C_cv`, `H`, `M`, and `M'` are measured, never inferred from string length.

| Class | Exact bound |
|---|---|
| Initial six float32 descriptor arrays | `460,800 B/frame/input`; two 16-frame caches = **14,745,600 B** |
| Initial contiguous Y8 proxy planes | `2 × 16 × Q = 7,372,800 B` |
| Initial three-field f32 streaming temporaries | `2 × 3 × Q × 4 = 5,529,600 B` |
| 48×27 appearance descriptors | `5,184N B` |
| Fine contiguous Y8 planes, both inputs ±3 | `2 × 7 × F = 7,257,600 B` |
| Fine two-sample band descriptors | `2 × 7 × 2 × 57,600 × 4 = 6,451,200 B` |
| Reusable residual arena | at most twelve F-sized f32 planes = `12 × F × 4 = 24,883,200 B`; includes neighbor conversion/ring, motion, gradient, weights, residual/blur/difference temporaries with documented reuse |
| Correlation | 32×32 tiles plus `O(N_t)` top-five/runner-up summaries; never an `N_t×N_s` resident matrix |
| Parsed records | measured `M'`; hard maximum **2M'**, not `2M` and not an unbounded detached-generation list |
| Serialization | one in-flight buffer ≤ M plus bounded formatting scratch |

The memory research's fine fixed-core sum is arithmetically corrected even on its own float-proxy assumptions: `29,030,400 + 6,451,200 + 24,883,200 = 60,364,800`, not 59,364,800. R3's Y8-only proxy implementation uses the table above instead; it does not allocate both obsolete float proxies and additional Y8 planes.

For the evidenced `N=1,460` example, fixed initial storage before tile/summary/parsed terms is **35,216,640 B**; fixed fine/residual storage before those terms is **46,160,640 B**. These are derived bounds, not runtime measurements.

### 6.2 Exact render-scratch shapes

R3 uses full output buffers for deterministic simplicity and counts OpenCV-internal allocations separately as `C_cv`.

| Case | Engine-owned full/proxy scratch, excluding `C_cv` |
|---|---|
| Direct | one Source RGBAf + output RGBAf = **32P** |
| One warp | Source + warped Source + output RGBAf + one full CV_32FC2 field = **56P**; Target Y8 + Source Y8 + proxy CV_32FC2 = **10Q** |
| Two warps | two Source + two warped Source + output RGBAf + two full CV_32FC2 fields = **96P**; Target Y8 + two Source Y8 + two proxy CV_32FC2 = **19Q** |

Thus worst-case render scratch is `R × (96P + 19Q + C_cv)`. At 1280×720, one two-warp render's engine-owned fixed portion is **92,851,200 B**. Direct/single cases must not allocate unused second donors or fields. Candidate reconstruction is a separate analysis phase and uses the analogous F-sized bound, never simultaneously with a second candidate set.

### 6.3 Admission, races, and nodes

- One active analysis job per node. A newer Analyze supersedes it; no second analysis scratch set is admitted.
- At most two parsed generations exist: current/retained and one publishing/detached generation. If publication would exceed this because renders still retain the detached generation, publication waits or the new job cancels; repeated Analyze cannot grow the count.
- A render holds an immutable generation reference. Analysis and R renders may overlap; total accounting is `K × (2M' + key_state + max(initial, fine, candidate)_active + C_analysis + R × render_scratch + M + bounded_formatting) + H + library_constant`.
- Host row/request/output caches and native knob storage are H-side and separately reported. Unknown host telemetry leaves H INCOMPLETE, not zero.
- Instrumentation records each category, actual peak, R, K, live generations, and residual host/OpenCV remainder. Any unnamed allocation or generation-count breach FAILS.

### 6.4 Required two-donor evidence

For an automatic two-donor frame, preserve per-donor field hashes or equivalent full-field evidence, donor identities, `u`, and output hash. Apply a nonzero slip that actually changes both donors; record both new fields and only-F output/cache change. Return-to-auto must restore the original two field hashes and exact output. Reopen and fresh-process runs repeat the comparison on each OS. Output-only equality without per-donor evidence is insufficient.

## 7. Binding SDK and race contract

1. Registration follows installed `NormaliseExecute.cpp`: static factory plus `const Op::Description ... (CLASS, Factory)`. Runtime creation remains T18/T19 evidence.
2. Analyze inherits `Iop, Executable`; `executable()` returns this; `isExecuteThreadSafe()` returns false. No knob writes occur inside `execute()`. Publication occurs in documented `endExecuting()` only.
3. Node user inputs are Target 0/Source 1; `split_input(0)=1`, `split_input(1)=2`, producing op inputs Target 0, Source donor A 1, Source donor B 2. For each acquisition, use `Execute::generateOp(this, 0, frame, view)` for Target and index 1 or 2 for the selected Source donor. Read `Interest`/`Row::get` from that returned `Iop`; never call `input0()` as a substitute. `generateOpGraphForInput` is never treated as a pixel source. Call `reset()` after each frame and retain no Op/Row/Interest pointer afterward. When no second donor exists, donor B's context equals A but direct/single render never requests or reads it.
4. Capture an ordered identity vector for **every analyzed frame and view** on both inputs: generated-op hash, frame/time, full format/bbox/origin/PAR/proxy/view, channel presence, available working-space declaration, plus range/fps/time-origin/topology. Store no host pointers.
5. At `endExecuting`, a fresh `Execute` performs a hash-only whole-range revalidation and remains alive through publication. Publish only if every identity element and payload length/hash matches. This is a proposed use of documented locking/hashing; actual edit exclusion and publication order remain live gates.
6. A job token carries cancelled/superseded/completed state; a node-lifetime weak token prevents late publication after destruction. The token is not evidence that host deletion during a callback is safe; T18/T19 must observe that case.
7. D-T03-7 and D-T03-9 close at T01/T02 before implementation. No `input_frame` symbol or unnamed interpolation byte may be invented.
8. Exact key presence uses `is_key_at(F)` after `set_animated`; zero override is presence+value zero. `reviewed` is only a knob. MA1 has no reviewed member. Hidden per-frame epoch keys bind slip/review to identity generation and participate in F's hash only when active.
9. Same-identity reanalysis retains active keys. Changed identity increments epoch, retaining old keys inert. No old correction silently applies to new media.
10. Every race has a trigger and finite observation in T18/T19: Abort A; start B during A; delete node during A; save during A; save immediately after B; mutate input content away from current frame; rewire input; change range/fps/geometry/view/proxy; render while Analyze runs. Any hang, stale/partial publish, late access, or neighbor invalidation FAILS and stops the affected gate without closing the app forcibly.

## 8. Build graph, targets, directories, and exact package identity

### 8.1 Owned source/package surface

Only new files below `plugins/motion_alignment/` are implementation scope:

```text
CMakeLists.txt                         # T08: CLI option/target exists before algorithm build
cmake/Dependencies.cmake              # T08
cmake/OpenCV-4.12.0-linux.cmake       # T05
cmake/OpenCV-4.12.0-windows.cmake     # T07
cmake/Nuke.cmake                      # T13 only
engine/Proxy.h                        # T08: shared float→Yf/Y8 conversion
engine/Proxy.cpp                      # T08
engine/MotionAlignment.h              # T09
engine/Analysis.cpp                   # T09
engine/Reconstruction.cpp             # T09, before calibration
engine/Persistence.cpp                # T09
engine/Cache.h                        # T09
engine/CalibratedThresholds.h         # T12 only
cli/MotionAlignCli.cpp                # T08/T09/T12
cli/RawManifest.h                     # T08
cli/RawManifest.cpp                   # T08
cli/raw-manifest.schema.json          # T08
nuke/MotionAlignNuke.cpp              # T13
nuke/Plugin.cpp                       # T13
packaging/dependency-manifest.json    # owning platform task
packaging/package-manifest.json       # owning platform task
packaging/linux/ShiftloomMotionAlignNuke17_1.map
packaging/linux/NOTICE
packaging/linux/LICENSE.opencv
packaging/windows/ShiftloomMotionAlignNuke17_1.def
packaging/windows/NOTICE
packaging/windows/LICENSE.opencv
```

No existing editor, vendored dependency, prior plan, or research file is editable by implementation.

### 8.2 Actual paths and producers

- CLI target: `shiftloom_motion_align`; executables:
  - `build/ma-cli-linux/bin/shiftloom_motion_align`
  - `build/ma-cli-windows/bin/shiftloom_motion_align.exe` (CMake per-config runtime output pinned to this path).
- Linux probe directory/output: `build/ma-ndk-probe-linux/NormaliseExecute.so`.
- Nuke target: `ShiftloomMotionAlignNuke17_1`; build outputs under `build/ma-n171-linux/` and `build/ma-n171-win/`.
- Packages: `build/ma-package-linux/ShiftloomMotionAlign/` and `build/ma-package-windows/ShiftloomMotionAlign/`.
- Calibration: `work/ma-r3/calibration/{input,candidates,residuals}`; final blind output: `work/ma-r3/final`; offline evidence: `work/ma-r3/offline`.
- `shiftloom_motion_align import` is the label-free manifest producer. It records decoder versions, exact commands, input SHA-256, frame counts/timestamps/fps, dimensions, per-frame hashes, and Q/F RGBA32F, Yf32 and Y8 paths. It streams native decoded RGBA through the shared `Proxy.cpp` conversion; a gray-only manifest is insufficient because Yf cannot be recovered from Y8. It reads only the two allowlisted movie paths supplied as arguments and performs no discovery.
- Canonical host-input production is a T17 verification setup task using ordinary Nuke Read/Write nodes to make one frame-numbered 32-bit float EXR package and SHA-256 manifest. Both primary hosts receive the identical package, not each other's rendered outputs. The CLI raw manifest and canonical host EXR manifest are separate artifacts; neither is claimed to be the other.

### 8.3 Frozen arithmetic and loader policy

- Source input: official OpenCV 4.12.0 archive plus user-supplied expected tarball/tag hashes. Outputs: `build/opencv-4.12.0-linux`, `build/opencv-4.12.0-install-linux`, and corresponding Windows directories. `OPENCV_CMAKE_DIR` is discovered only inside the install output after `OpenCVConfig.cmake` exists; source and install prefixes are never interchangeable.
- Both OS: `BUILD_LIST=core,imgproc,video`, `CPU_BASELINE=SSE2`, `CPU_DISPATCH=""`, OpenCL/IPP/ITT/TBB/OpenMP and all codec/UI/test/example/app/Java/Python options OFF per build-policy §2–§5.
- Linux: shared OpenCV, Release, same qualified GCC for dependency/engine, `-fno-fast-math -ffp-contract=off`, new ABI, `$ORIGIN` RUNPATH on plug-in and installed OpenCV libraries.
- Windows: static OpenCV primary, VS2022 vc143 x64 Release, `/fp:strict`, `/MD`, no OpenCV DLL dependency. No global PATH or loader-search mutation. Static-mode defect may trigger only the build policy's reviewed absolute-path delay-load fallback.
- Linux non-private binding or SONAME collision triggers reviewed static fallback. Any OpenCV version/dispatch/arithmetic change requires r4 and a new blind freeze.

### 8.4 Exact package hashing and loaded-path proof

Each `package-manifest.json` contains a path-sorted entry for **every** shipped payload: plug-in, every Linux OpenCV `.so`/symlink target or Windows static-library link-input record, export map/`.def` source identity, NOTICE, LICENSE.opencv, any EffectCraft attribution if text was copied, and any explicitly authorized CRT payload. Each entry records byte size and SHA-256. The manifest and final archive are separately hashed in T16 evidence; no self-hash field is embedded recursively.

The manifest also binds source/tag hashes, effective compiler flags, generated CPU definitions, configure summary, dependency notices, install layout, engine commit, and package commit. T18 fills actual Linux OpenCV absolute paths from `/proc/<nuke_pid>/maps`; T19 fills actual Windows CRT module absolute paths and static-link evidence. Import/export names alone are not loader proof. The exact reviewed manifest hash is a required input to the corresponding host row.

## 9. Numbered execution gates and tasks

Execution follows this order. Independent platform rows may continue after another row's FAIL/BLOCKED to preserve useful evidence, but no blocked task is checked DONE and T27 retains every incomplete item. Any code/threshold change after T17 invalidates its blind freeze and downstream evidence, requiring new exact-diff review and a new T17 freeze; repair verification is a new observation, not reproduction of an evidenced failure.

### Gate A — bounded documentation, independent review, and user approval

- [ ] T01: Close the documented analysis-hash/time-independence question D-T03-7.
  - **Owner:** Researcher; documentation only, no app testing.
  - **Verification owner / sole check-off:** Independent SDK Reviewer.
  - **Exact scope:** Official Nuke 17.1 documentation and installed headers only; produce `docs/implementation/motion-alignment-nuke17.1-time-hash-addendum-r3.md`.
  - **Inputs/dependencies:** Bound SDK addendum §1 item 4 and §7 of this plan.
  - **Actions:**
    - [ ] Locate a documented time-independence hook or establish its documented absence.
    - [ ] State the resulting analysis-op hash discipline without inventing `input_frame`.
    - [ ] Identify any scope/API consequence for whole-range capture/revalidation.
  - **Evidence:** Cited addendum with exact source locations and reviewer verdict.
  - **DONE:** A named documented hook or explicit documented absence supports the frozen §7 design.
  - **FAIL/stop:** No grounded conclusion, a newly required host interaction, or an API change blocks T03 and returns for plan revision.
  - **Next gate:** T02.

- [ ] T02: Close constant-interpolation mechanism D-T03-9 without host testing.
  - **Owner:** Researcher; official documentation only.
  - **Verification owner / sole check-off:** Independent SDK Reviewer.
  - **Exact scope:** Official Nuke 17.1 Python/knob documentation; produce `docs/implementation/motion-alignment-nuke17.1-key-interpolation-addendum-r3.md`.
  - **Inputs/dependencies:** T01 and SDK addendum §3.
  - **Actions:**
    - [ ] Name an exact documented constant-key creation/update call or establish that none is documented.
    - [ ] If absent, specify the documented Python fallback call exactly; do not guess an interp byte.
    - [ ] Define how `is_key_at`, exact zero, removal, and F±1 behavior remain observable later.
  - **Evidence:** Cited addendum and exact code-ready call sequence.
  - **DONE:** The frame-local write helper has a grounded constant-interpolation mechanism for T13.
  - **FAIL/stop:** Unspecified interpolation or required live discovery blocks T03; Researchers may not convert this into app testing.
  - **Next gate:** T03.

- [ ] T03: Independently review exact r3 and the complete evidence packet.
  - **Owner:** Independent Plan Reviewer who authored no attachment.
  - **Verification owner / sole check-off:** Independent Plan Reviewer.
  - **Exact scope:** This file's hash, every §0 attachment, T01/T02 addenda, all seven findings, and all tasks/package surfaces.
  - **Inputs/dependencies:** T01/T02 and the user-approved D4-P sequencing statement only.
  - **Actions:**
    - [ ] Check acyclic dependencies, first-build ownership, executable/manifest paths, and exact commands.
    - [ ] Check threshold-free reconstruction/residuals precede calibration and final decisions reuse the same code.
    - [ ] Check sealed controls, memory arithmetic/concurrency, SDK binding/races, exact keys, payload hashes, and loader policies.
    - [ ] Check D4-P stays open without blocking later evidence collection and no reviewer is assigned app testing.
    - [ ] Write `docs/reviews/motion-alignment-plugins-plan-r3-review.md` with exact hashes and findings.
  - **Evidence:** Independent exact-revision REVIEW verdict; the Planner does not submit or self-approve it.
  - **DONE:** No acceptance-blocking finding remains against this exact revision and protocols.
  - **FAIL/stop:** Any finding returns to Planner for r4; no implementation or inferred approval.
  - **Next gate:** T04.

- [ ] T04: Record explicit user approval of reviewed M1 and its controls.
  - **Owner:** Orchestrator, administrative only.
  - **Verification owner / sole check-off:** Orchestrator for the approval record, not technical verification.
  - **Exact scope:** T03-passed r3, §3 controls, blind calibration resources, Custodian/held-out availability, and host evidence runs.
  - **Inputs/dependencies:** T03 PASS and named media/toolchain resources.
  - **Actions:**
    - [ ] Present the exact revision and controls for explicit approval.
    - [ ] Name the independent Custodian and held-out media owners, or record those rows unavailable.
    - [ ] Record that D4-P remains open and is not approved or waived by plan approval.
  - **Evidence:** Revision-specific user approval record; none is contained in r3 itself.
  - **DONE:** Explicit user approval authorizes M1 implementation and bounded evidence collection.
  - **FAIL/stop:** Silence, general continue, requested changes, or mistaken D4-P consent leaves implementation stopped or returns for r4.
  - **Next gate:** T05.

### Gate B — dependencies, probes, and first build definition

- [ ] T05: Build/install the pinned Linux OpenCV dependency.
  - **Owner:** Linux Dependency Implementer.
  - **Verification owner / sole check-off:** Independent Dependency Reviewer.
  - **Exact scope:** Only Linux OpenCV build/install outputs and `cmake/OpenCV-4.12.0-linux.cmake`/dependency evidence.
  - **Inputs/dependencies:** T04; user-supplied official source archive and expected hashes; qualified `$NUKE_CXX` candidate.
  - **Actions:**
    - [ ] Verify source/tag hashes and keep source read-only.
    - [ ] Run `cmake -S "$OPENCV_4_12_0_SRC" -B build/opencv-4.12.0-linux -DBUILD_LIST=core,imgproc,video -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER="$NUKE_CXX" -DCMAKE_CXX_FLAGS="-fno-fast-math -ffp-contract=off" -DCPU_BASELINE=SSE2 -DCPU_DISPATCH="" -DBUILD_SHARED_LIBS=ON -DCMAKE_INSTALL_RPATH='$ORIGIN' -DWITH_OPENCL=OFF -DWITH_IPP=OFF -DWITH_ITT=OFF -DWITH_TBB=OFF -DWITH_OPENMP=OFF -DWITH_EIGEN=OFF -DWITH_OPENEXR=OFF -DWITH_JPEG=OFF -DWITH_PNG=OFF -DWITH_WEBP=OFF -DWITH_FFMPEG=OFF -DWITH_GSTREAMER=OFF -DWITH_V4L=OFF -DWITH_1394=OFF -DWITH_WIN32UI=OFF -DWITH_GTK=OFF -DBUILD_TESTS=OFF -DBUILD_PERF_TESTS=OFF -DBUILD_EXAMPLES=OFF -DBUILD_APPS=OFF -DBUILD_opencv_apps=OFF -DBUILD_JAVA=OFF -DBUILD_opencv_python3=OFF -DBUILD_opencv_python2=OFF`.
    - [ ] Run `cmake --build build/opencv-4.12.0-linux -j2` and `cmake --install build/opencv-4.12.0-linux --prefix "$PWD/build/opencv-4.12.0-install-linux"`.
    - [ ] Record actual `OPENCV_CMAKE_DIR`, full cache/configure summary, generated CPU definitions, per-target flags, notices, and bundled third-party set.
  - **Evidence:** Build/install logs, install-tree config path, hashes, flags, notices, `readelf -d` for every produced OpenCV library.
  - **DONE:** Reproducible private install matches every Linux arithmetic/loader policy.
  - **FAIL/stop:** Hash mismatch, unexpected dispatch/dependency/flag, missing notice/RUNPATH, or failed build leaves Linux BLOCKED; no silent fallback.
  - **Next gate:** T06.

- [ ] T06: Compile/link the Linux NDK probe without launching Nuke.
  - **Owner:** Linux Dependency Implementer.
  - **Verification owner / sole check-off:** Independent SDK Reviewer.
  - **Exact scope:** Unmodified `/opt/Nuke17.1v1/Documentation/NDKExamples/examples/NormaliseExecute.cpp` and `build/ma-ndk-probe-linux/` only.
  - **Inputs/dependencies:** T05, actual `$NUKE_CXX`, installed v1 NDK.
  - **Actions:**
    - [ ] Run `cmake -E make_directory build/ma-ndk-probe-linux`.
    - [ ] Run `"$NUKE_CXX" -std=c++17 -D_GLIBCXX_USE_CXX11_ABI=1 -fPIC -shared /opt/Nuke17.1v1/Documentation/NDKExamples/examples/NormaliseExecute.cpp -I/opt/Nuke17.1v1/include -L/opt/Nuke17.1v1 -lDDImage -o build/ma-ndk-probe-linux/NormaliseExecute.so`.
    - [ ] Record compiler version and `nm -D --undefined-only build/ma-ndk-probe-linux/NormaliseExecute.so`.
    - [ ] Mark this compile/link only; runtime registration stays T18.
  - **Evidence:** Exact command/log, binary hash, undefined-symbol inspection.
  - **DONE:** Probe compiles/links with C++17/new ABI and expected symbols resolve by static inspection.
  - **FAIL/stop:** Compile/link failure or `abi:cxx11` mismatch leaves Linux BLOCKED pending documented GCC 11.2.1-compatible provisioning; never DONE from a blocked probe.
  - **Next gate:** T07.

- [ ] T07: Build Windows static OpenCV and establish CRT authority.
  - **Owner:** Windows Dependency Implementer on Kamino-3.
  - **Verification owner / sole check-off:** Independent Dependency Reviewer.
  - **Exact scope:** Windows OpenCV build/install, `cmake/OpenCV-4.12.0-windows.cmake`, CRT/toolset evidence; no Nuke launch.
  - **Inputs/dependencies:** T06 ordering; same official source/hashes; `C:\Program Files\Nuke17.1v2`; VS2022/CMake inventory.
  - **Actions:**
    - [ ] In PowerShell run `cmake -S "$env:OPENCV_4_12_0_SRC" -B build/opencv-4.12.0-windows -G "Visual Studio 17 2022" -A x64 -DBUILD_LIST=core,imgproc,video -DCMAKE_CXX_FLAGS="/fp:strict" -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL -DCPU_BASELINE=SSE2 -DCPU_DISPATCH="" -DBUILD_SHARED_LIBS=OFF -DWITH_OPENCL=OFF -DWITH_IPP=OFF -DWITH_ITT=OFF -DWITH_TBB=OFF -DWITH_OPENMP=OFF -DWITH_EIGEN=OFF -DWITH_OPENEXR=OFF -DWITH_JPEG=OFF -DWITH_PNG=OFF -DWITH_WEBP=OFF -DWITH_FFMPEG=OFF -DWITH_GSTREAMER=OFF -DWITH_V4L=OFF -DWITH_1394=OFF -DWITH_WIN32UI=OFF -DWITH_GTK=OFF -DBUILD_TESTS=OFF -DBUILD_PERF_TESTS=OFF -DBUILD_EXAMPLES=OFF -DBUILD_APPS=OFF -DBUILD_opencv_apps=OFF -DBUILD_JAVA=OFF -DBUILD_opencv_python3=OFF -DBUILD_opencv_python2=OFF`, then `cmake --build build/opencv-4.12.0-windows --config Release --parallel 2` and `cmake --install build/opencv-4.12.0-windows --config Release --prefix "$PWD/build/opencv-4.12.0-install-windows"`.
    - [ ] Capture `vswhere` toolset record, full `.vcxproj` effective flags, configure summary, CPU definitions, static library hashes, and notices.
    - [ ] Run `Get-ItemProperty -Path 'HKLM:\SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64' -Name Version` and `& "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -format json`; record CRT/toolset authority and never infer binding from DLL names.
    - [ ] Record actual install `OpenCVConfig.cmake` path and static link-input list for T15.
  - **Evidence:** Kamino build logs, manifest inputs, registry/vswhere output, static libraries and notices.
  - **DONE:** Reproducible Windows static dependency and authoritative CRT/toolset prerequisites exist.
  - **FAIL/stop:** Missing toolset/CRT authority, `/MT`, fast FP, dispatch, or build failure leaves Windows BLOCKED. App-local CRT redistribution requires separate user handling.
  - **Next gate:** T08.

- [ ] T08: Create the minimal buildable CLI, raw manifest, and import producer.
  - **Owner:** Build/CLI Implementer.
  - **Verification owner / sole check-off:** Independent Build Reviewer.
  - **Exact scope:** T08-owned `CMakeLists.txt`, `Dependencies.cmake`, `Proxy.h/.cpp`, `RawManifest.h/.cpp`, schema, initial CLI target; no matching/candidate algorithm or Nuke adapter yet.
  - **Inputs/dependencies:** T05 Linux install and T07 Windows install as separate row inputs.
  - **Actions:**
    - [ ] Define `SHIFTLOOM_MA_BUILD_CLI`, `SHIFTLOOM_MA_BUILD_NUKE=OFF` default, strict engine FP policy, and exact executable output paths from §8.2.
    - [ ] Implement §4's shared streaming float proxy conversion and versioned raw-manifest read/write/hashing.
    - [ ] Implement label-free `import`: FFmpeg decodes native RGBA with `-map 0:v:0 -an -pix_fmt rgba -fps_mode passthrough -f rawvideo`; `Proxy.cpp` converts to float and area-resamples to Q/F, writing RGBA32F, pre-quantization Yf32 and final Y8 planes. Record FFprobe frame timestamps/fps using the explicitly supplied `$FFPROBE_BIN`; no labels or filesystem discovery.
    - [ ] Configure Linux with `cmake -S plugins/motion_alignment -B build/ma-cli-linux -DSHIFTLOOM_MA_BUILD_CLI=ON -DSHIFTLOOM_MA_BUILD_NUKE=OFF -DOpenCV_DIR="$PWD/build/opencv-4.12.0-install-linux/lib/cmake/opencv4" -DCMAKE_CXX_COMPILER="$NUKE_CXX" -DCMAKE_CXX_FLAGS="-fno-fast-math -ffp-contract=off" -DCMAKE_BUILD_TYPE=Release`, then `cmake --build build/ma-cli-linux --target shiftloom_motion_align -j2`.
    - [ ] Configure Windows with `cmake -S plugins/motion_alignment -B build/ma-cli-windows -G "Visual Studio 17 2022" -A x64 -DSHIFTLOOM_MA_BUILD_CLI=ON -DSHIFTLOOM_MA_BUILD_NUKE=OFF -DOpenCV_STATIC=ON -DOpenCV_DIR="$env:OPENCV_CMAKE_DIR" -DCMAKE_CXX_FLAGS="/fp:strict" -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL`, then `cmake --build build/ma-cli-windows --config Release --target shiftloom_motion_align`.
    - [ ] Record each actual install-derived OpenCV_DIR rather than assuming the Linux layout on Windows.
  - **Evidence:** Exact commits/files, clean build logs, executable paths/hashes, schema and sample producer help text.
  - **DONE:** Both available CLI rows compile/link from a clean checkout and the manifest producer has a real target/owner. A failed row remains BLOCKED but the successful row's evidence is retained.
  - **FAIL/stop:** Missing root build ownership, source-tree OpenCV consumption, unresolved target/path, or introduced compile/link error prevents dependent calibration on the affected row.
  - **Next gate:** T09.

### Gate C — threshold-free engine, blind calibration, and threshold integration

- [ ] T09: Implement blind analysis, candidate reconstruction, residuals, persistence, and P-1 producer.
  - **Owner:** Engine Implementer.
  - **Verification owner / sole check-off:** Independent Engine Reviewer at T10.
  - **Exact scope:** T09 engine/CLI files only; no Nuke adapter/package edits and no final residual thresholds.
  - **Inputs/dependencies:** T08 CLI target, bound engine/host/memory/blind protocols, and approved §5.1 formulas.
  - **Actions:**
    - [ ] Implement all-pairs/two-sample analysis, anchors/intervals/fine checks, exposure and shot correspondence.
    - [ ] Implement direct/one-DIS/two-independent-DIS candidate reconstruction and §5.1 provisional ordering before thresholds.
    - [ ] Implement spatial and shot-bounded adjacent temporal residuals using the same functions later used by final decisions.
    - [ ] Implement MA1, two-generation cache/admission, instrumentation, cancellation, and exact discrete/P/provenance section separation from §11.
    - [ ] Add bounded diagnostic-only `dump-proxy` emitting Yf/Y8 at Q/F with shapes/frame identities. Existing rendered outputs/residual CSVs cannot reproduce these buffers and are not substitutes.
    - [ ] Build `shiftloom_motion_align` with T08 commands; write no tests.
  - **Evidence:** Exact commit, clean builds, raw artifact schemas, instrumentation definitions, no-threshold statement.
  - **DONE:** The buildable CLI can produce complete candidates, adjacent residuals, MA1 diagnostics, and P-1 buffers without calibration constants.
  - **FAIL/stop:** Affine substitute, missing candidates/neighbors/cut handling, Target-pixel output, threshold guess, unbounded allocation, or build failure blocks calibration.
  - **Next gate:** T10.

- [ ] T10: Independently review the exact pre-calibration implementation.
  - **Owner:** Independent Engine Reviewer, not the implementer.
  - **Verification owner / sole check-off:** Independent Engine Reviewer.
  - **Exact scope:** Exact T08/T09 commits and package/build definitions used by the CLI.
  - **Inputs/dependencies:** T09 complete build evidence and protocols.
  - **Actions:**
    - [ ] Review every algorithm, candidate, residual, persistence, manifest, and P-1 source line against cited contracts.
    - [ ] Confirm no residual threshold/report/manual/count input exists.
    - [ ] Confirm candidate outputs and final decisions call identical reconstruction/residual functions.
    - [ ] Record `docs/reviews/motion-alignment-precalibration-r3.md` with exact commit hashes.
  - **Evidence:** Source/build review verdict; no media verdict.
  - **DONE:** No calibration-blocking source/build finding remains.
  - **FAIL/stop:** Any finding returns for separate bounded repair and new review before T11.
  - **Next gate:** T11.

- [ ] T11: Produce blind candidates/residuals and freeze the two B3 thresholds.
  - **Owner:** Blind Calibration Worker, not a Researcher or implementer.
  - **Verification owner / sole check-off:** Blind Calibration Reviewer who has no sealed-report exposure.
  - **Exact scope:** Only the blind protocol's Target `/mnt/Dagobah/Projects/Retime/DUREX 01 1-35__G1.mov` and Source `/mnt/Projects/Retime/openart-cgt-20261209233023-m4zub_1796830627691_83ccacac.mp4`; isolated `work/ma-r3/calibration/`.
  - **Inputs/dependencies:** T10-passed binary, §5 formula, full §12 inline prompt rules, recorded `$FFMPEG_BIN` and `$FFPROBE_BIN`; no prior artifacts/reports.
  - **Actions:**
    - [ ] Run `shiftloom_motion_align import --ffmpeg "$FFMPEG_BIN" --target "/mnt/Dagobah/Projects/Retime/DUREX 01 1-35__G1.mov" --source "/mnt/Projects/Retime/openart-cgt-20261209233023-m4zub_1796830627691_83ccacac.mp4" --out work/ma-r3/calibration/input`.
    - [ ] Run `candidates`, `residuals`, and `calibrate` subcommands against only those produced paths.
    - [ ] Reconcile 532,611 initial comparisons and 747 provisional outputs/residuals; hash every artifact on creation.
    - [ ] Apply §5.2 exactly; publish only aggregate calibration bundle and environment/tool provenance.
    - [ ] Repeat calibration determinism check without exposing per-index residuals.
  - **Evidence:** `docs/verification/motion-alignment-b3-r3.md`, aggregate bundle hash, sealed-input manifests and counters.
  - **DONE:** Both thresholds reproduce byte-identically from the same blind aggregate artifacts and match §5.2.
  - **FAIL/stop:** Any report/contact-sheet/manual output/per-index inspection, missing frame/pair, non-finite residual, changed formula, or count target leaves B3 BLOCKED.
  - **Next gate:** T12.

- [ ] T12: Integrate frozen thresholds without changing candidate/residual code.
  - **Owner:** Engine Implementer.
  - **Verification owner / sole check-off:** Independent Engine Reviewer.
  - **Exact scope:** `CalibratedThresholds.h` and minimal CLI final-decision wiring only.
  - **Inputs/dependencies:** T11 frozen bundle and T10-passed implementation.
  - **Actions:**
    - [ ] Copy exactly two numeric thresholds with bundle hash/provenance.
    - [ ] Apply §5.2 final option order and accepted-direct recheck using existing reconstruction/residual functions.
    - [ ] Build both available CLI rows with T08 commands and record binary/source hashes.
    - [ ] Write no tests and make no threshold/algorithm adjustment.
  - **Evidence:** Exact diff, bundle provenance, build logs.
  - **DONE:** Builds succeed and integrated constants/functions match the reviewed blind bundle.
  - **FAIL/stop:** Any changed formula, extra threshold, candidate rewrite, or build error stops integration.
  - **Next gate:** T13.

### Gate D — native adapter and separately bounded packages

- [ ] T13: Implement the Nuke 17.1 adapter and complete frame-local controls.
  - **Owner:** Nuke Adapter Implementer.
  - **Verification owner / sole check-off:** Independent NDK Reviewer before package integration.
  - **Exact scope:** `cmake/Nuke.cmake`, `nuke/MotionAlignNuke.cpp`, `nuke/Plugin.cpp`, and root conditional Nuke target wiring only.
  - **Inputs/dependencies:** T12, T01/T02 SDK mechanisms, §3 approved controls, §7 identity/race contract.
  - **Actions:**
    - [ ] Implement Target 0/Source 1, flattened donors, current-Target warp regeneration, requests, channels, view/proxy/bbox/PAR/origin and partial regions.
    - [ ] Implement documented Analyze/Abort/Executable acquisition, whole-range capture/revalidation, publication tokens, and immutable previous-state preservation.
    - [ ] Implement all §3 controls with exact keys/epochs/single reviewed authority and Target viewer comparison only.
    - [ ] Build Linux with `cmake -S plugins/motion_alignment -B build/ma-n171-linux -DSHIFTLOOM_MA_BUILD_CLI=ON -DSHIFTLOOM_MA_BUILD_NUKE=ON -DNuke_DIR=/opt/Nuke17.1v1/cmake -DOpenCV_DIR="$PWD/build/opencv-4.12.0-install-linux/lib/cmake/opencv4" -DCMAKE_CXX_COMPILER="$NUKE_CXX" -DCMAKE_CXX_FLAGS="-fno-fast-math -ffp-contract=off" -DCMAKE_BUILD_TYPE=Release && cmake --build build/ma-n171-linux --target ShiftloomMotionAlignNuke17_1 shiftloom_motion_align -j2`.
    - [ ] Build Windows in PowerShell with `cmake -S plugins/motion_alignment -B build/ma-n171-win -G "Visual Studio 17 2022" -A x64 -DSHIFTLOOM_MA_BUILD_CLI=ON -DSHIFTLOOM_MA_BUILD_NUKE=ON -DNuke_DIR="C:/Program Files/Nuke17.1v2/cmake" -DOpenCV_STATIC=ON -DOpenCV_DIR="$env:OPENCV_CMAKE_DIR" -DCMAKE_CXX_FLAGS="/fp:strict" -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL && cmake --build build/ma-n171-win --config Release --target ShiftloomMotionAlignNuke17_1 shiftloom_motion_align`.
    - [ ] Record actual full configure/build commands and target paths; do not launch hosts or write tests.
  - **Evidence:** Exact commit, both build logs or named row blocker, NDK source review.
  - **DONE:** Both available adapter builds compile/link and every control has a real reviewed handler; an unavailable row stays INCOMPLETE without erasing the other row.
  - **FAIL/stop:** Speculative API, stub control, wrong upstream op, Target output, missing whole-range validation, or introduced build error blocks packaging for that row.
  - **Next gate:** T14.

- [ ] T14: Build and hash the complete Linux Nuke package.
  - **Owner:** Linux Package Implementer.
  - **Verification owner / sole check-off:** Independent Package Reviewer at T16.
  - **Exact scope:** Linux target, export map, private libraries, notices, dependency/package manifests, and `build/ma-package-linux/ShiftloomMotionAlign/` only.
  - **Inputs/dependencies:** T13 Linux build, T05/T06 evidence.
  - **Actions:**
    - [ ] Clean-build `ShiftloomMotionAlignNuke17_1` and install plug-in/private OpenCV/notices into the exact package directory.
    - [ ] Audit `nm -D --defined-only`, `nm -D --undefined-only`, `readelf -d`, and `ldd`; record RUNPATH and all static observations.
    - [ ] Hash every payload per §8.4 and bind exact source/build/notice identities.
    - [ ] Leave loaded absolute-path evidence explicitly pending T18.
  - **Evidence:** Package tree/archive hashes, manifests, export/dependency logs and build output.
  - **DONE:** Complete Linux package builds and passes static package inspection with no missing payload hash/notice.
  - **FAIL/stop:** Missing RUNPATH/private payload/hash/notice or unexpected export blocks Linux host promotion; static `ldd` is not called runtime proof.
  - **Next gate:** T15.

- [ ] T15: Build and hash the complete Windows Nuke package.
  - **Owner:** Windows Package Implementer on Kamino-3.
  - **Verification owner / sole check-off:** Independent Package Reviewer at T16.
  - **Exact scope:** Windows target, `.def`, static OpenCV link inputs, notices, dependency/package manifests, and `build/ma-package-windows/ShiftloomMotionAlign/` only.
  - **Inputs/dependencies:** T13 Windows build and T07 evidence; independent of Linux runtime results.
  - **Actions:**
    - [ ] Clean-build/install the plug-in and notices with static OpenCV and `/MD`.
    - [ ] Record `dumpbin /exports`, `dumpbin /dependents`, exact static link inputs, and CRT prerequisites.
    - [ ] Hash every payload per §8.4; include no OpenCV DLL and no unapproved CRT installer/global mutation.
    - [ ] Leave actual loaded CRT paths pending T19.
  - **Evidence:** Package/archive hashes, manifests, export/dependency/build logs.
  - **DONE:** Complete Windows package builds and passes static package inspection with authoritative CRT prerequisites.
  - **FAIL/stop:** OpenCV DLL dependency, `/MT`, missing CRT authority/payload hash/notice, or unexpected export blocks Windows promotion.
  - **Next gate:** T16.

- [ ] T16: Independently review the exact complete M1 diff and both packages.
  - **Owner:** Independent Final Diff Reviewer, never an M1 implementer.
  - **Verification owner / sole check-off:** Independent Final Diff Reviewer.
  - **Exact scope:** Every T05–T15 source/build/package file and exact commits, including manifests, notices, export maps, `.def`, schemas, and P-1 producer.
  - **Inputs/dependencies:** T14/T15 exact package hashes and all prior review findings.
  - **Actions:**
    - [ ] Review the full diff and effective compiler/dependency flags against build policy.
    - [ ] Reconcile every package payload hash, notice, export and dependency observation.
    - [ ] Recheck all seven findings, memory arithmetic, SDK binding, blind isolation, controls, and open D4-P handling.
    - [ ] Write `docs/reviews/motion-alignment-m1-r3-final-diff-review.md` with exact commit/package hashes.
  - **Evidence:** Exact-diff REVIEW verdict, separate from runtime verification.
  - **DONE:** No source/package/build acceptance-blocking finding remains in the exact reviewed artifacts.
  - **FAIL/stop:** Any omitted file, unreviewed edit, unresolved build/package finding, or invented runtime claim blocks verification promotion.
  - **Next gate:** T17.

### Gate E — offline freeze and independent real-host verification

- [ ] T17: Verify offline behavior, prepare canonical host inputs, and freeze final blind decisions.
  - **Owner:** Offline/Canonical-Input Verification Worker.
  - **Verification owner / sole check-off:** Independent Offline Verification Reviewer.
  - **Exact scope:** T16-passed CLI, calibration media, real RGBA fixtures, canonical input package, `work/ma-r3/{final,offline}`; no sealed report access.
  - **Inputs/dependencies:** T16, T11 thresholds, §5/§6/§11, and full §12 rules in the delegated prompt.
  - **Actions:**
    - [ ] Run final analyze/render/audit twice and in separate processes; freeze all 747 decisions and 532,611 comparisons before any sealed evidence.
    - [ ] Verify exact MA1E/output determinism, cancellation/old-state retention, Source-only sentinels, transparent/negative/HDR/nonzero-origin fixtures, memory instrumentation, two-donor fields, slip and return-auto.
    - [ ] On Mustafar Nuke 17.1v2, without loading the new plug-in, use ordinary Read/Write setup only to produce the canonical 32-bit float EXR Target/Source sequences and per-frame SHA-256 manifest from byte-identical allowlisted movies; record frame counts, fps, geometry and working-space settings.
    - [ ] Hash and seal final MA1, exact projection, residual diagnostics, outputs, memory observations, and canonical input manifest.
  - **Evidence:** `docs/verification/motion-alignment-offline-r3.md`, frozen artifact hashes and canonical input package.
  - **DONE:** Every offline criterion passes and the blind/canonical-input freeze predates all sealed evidence and primary host renders.
  - **FAIL/stop:** Missing coverage, Target output, nondeterminism, memory breach, input-package mismatch, or report leakage blocks host promotion and triggers separate evidence-based debugging.
  - **Next gate:** T18.

- [ ] T18: Independently verify Nuke 17.1v2 on Mustafar Linux.
  - **Owner:** Mustafar Verification Worker.
  - **Verification owner / sole check-off:** Independent Linux Host Reviewer.
  - **Exact scope:** Mustafar `/opt/Nuke17.1v2`, exact T14 package/T17 canonical inputs; no Windows result access.
  - **Inputs/dependencies:** T17 PASS, reviewed package/input hashes, full §12 rules inline.
  - **Actions:**
    - [ ] Create a fresh real node and run §7's complete launch/abort/publication/race/deletion/save/input-mutation matrix with finite observations.
    - [ ] Run all §3 controls, exact zero/nonzero slip, reviewed clearing/navigation, Before/After, F±1 cache/pixel, save/reopen/fresh process and two-donor field checks.
    - [ ] Exercise full/partial/out-of-order/concurrent renders, views/proxy/bbox/PAR/origins/channels/hash invalidation and generated-only/HDR/alpha fixtures.
    - [ ] Record actual OpenCV absolute paths from `/proc/<nuke_pid>/maps` and append them to the bound manifest evidence.
    - [ ] Render every Target frame using identical canonical inputs/settings; independently inspect every frame with adjacent-frame playback and record PASS/FAIL/UNRESOLVED.
    - [ ] Seal Linux MA1E/MA1P, environment provenance, per-donor evidence, float EXR/raw outputs, visual observations and measured hashes without sending results to Kamino.
  - **Evidence:** `docs/verification/motion-alignment-mustafar-17.1v2-r3.md` and sealed Linux render/provenance bundle.
  - **DONE:** Every Linux runtime, deterministic, package-binding and per-frame visual-quality gate passes; all required artifacts are sealed.
  - **FAIL/stop:** Any load/render/race/determinism/geometry/visual failure remains a separate FAIL/BLOCKED row; T19 may still gather independent Windows evidence.
  - **Next gate:** T19.

- [ ] T19: Independently verify Nuke 17.1v2 on Kamino-3 Windows.
  - **Owner:** Kamino Verification Worker.
  - **Verification owner / sole check-off:** Independent Windows Host Reviewer.
  - **Exact scope:** Kamino-3 `C:\Program Files\Nuke17.1v2`, exact T15 package/T17 canonical inputs; Linux results remain sealed.
  - **Inputs/dependencies:** T17 PASS, reviewed package/input hashes, full §12 rules inline; no Linux render/MA1 artifacts.
  - **Actions:**
    - [ ] Independently execute T18's complete fresh-node/runtime/control/race/visual matrix on Windows.
    - [ ] Record actual loaded `vcruntime140.dll`/`msvcp140.dll` absolute paths and static-link/no-OpenCV-DLL evidence.
    - [ ] Render every Target frame with the same canonical inputs and reviewed equivalent settings; preserve deterministic repeat/reopen evidence.
    - [ ] Independently inspect every frame with adjacent-frame playback and record per-host quality before seeing Linux output.
    - [ ] Seal Windows MA1E/MA1P, provenance, fields, outputs, visual observations and hashes.
  - **Evidence:** `docs/verification/motion-alignment-kamino-17.1v2-r3.md` and sealed Windows bundle.
  - **DONE:** Every Windows runtime, CRT/static-package, deterministic and per-frame visual-quality gate passes independently.
  - **FAIL/stop:** Any Windows failure remains separate; D4-P cannot waive donor/repair disagreement or poor visual quality.
  - **Next gate:** T20.

- [ ] T20: Compare sealed v2 artifacts and present real renders for the user's later D4-P decision.
  - **Owner:** Cross-Platform Evidence Integrator.
  - **Verification owner / sole check-off:** Independent Parity Reviewer.
  - **Exact scope:** Only sealed T17–T19 artifacts and the bound parity protocol as amended by §11; no regeneration or retuning.
  - **Inputs/dependencies:** Both primary bundles, matching input/package provenance, and each host's recorded outcome; a per-host visual/runtime FAIL is preserved and does not erase the renders needed for comparison.
  - **Actions:**
    - [ ] Verify identical canonical input/settings/config manifests and same-platform exact determinism first.
    - [ ] Compare all MA1E fields exactly; classify any donor/repair/decision mismatch as FAIL independent of pixels.
    - [ ] Record MA1P residual differences and per-frame raw float pixel/alpha observations without choosing a tolerance.
    - [ ] Compare P-1 Yf/Y8 diagnostics as localization only; do not claim they prove actual Nuke Row conversion by themselves.
    - [ ] Preserve both full render sequences, provenance and measured differences in one comparison bundle.
    - [ ] Provide a native Nuke comparison script with two Read nodes using bundle-relative Linux/Windows EXR paths, ordinary viewer input switching and frame stepping over the full range; no new UI or common-libm work.
    - [ ] Record `docs/verification/motion-alignment-17.1v2-cross-platform-r3.md`; mark D4-P OPEN, not PASS/FAIL by magnitude.
  - **Evidence:** Sealed comparison report, difference tables, both renders and frame-steppable native comparison bundle.
  - **DONE:** The comparison bundle and presentation are complete, including any separately recorded host/product failures; D4-P explicitly remains open for T26. This evidence-task DONE never overrides a failed host or product gate.
  - **FAIL/stop:** Decision/determinism/structural/custody failure is recorded separately; missing continuous acceptance criterion does not block later evidence collection but blocks final M1 acceptance.
  - **Next gate:** T21.

- [ ] T21: Verify Nuke 17.1v1 Linux as a separate compatibility row.
  - **Owner:** Linux Minor-Version Verification Worker.
  - **Verification owner / sole check-off:** Independent Compatibility Reviewer.
  - **Exact scope:** Real available local/Mustafar 17.1v1 and the exact reviewed package/canonical inputs.
  - **Inputs/dependencies:** T17 and full §12 rules; v2 evidence does not substitute.
  - **Actions:**
    - [ ] Run fresh registration, Analyze/Abort/publication/save/reopen, controls/races and generated-only rendering.
    - [ ] Check donor/view/proxy/bbox/PAR/origin/channel/hash/partial/concurrent/out-of-order behavior.
    - [ ] Check exact within-host repeat/reopen/two-donor/slip/neighbor/return-auto results and frame-by-frame visual quality.
  - **Evidence:** `docs/verification/motion-alignment-nuke-17.1v1-r3.md` with actual host release and artifacts.
  - **DONE:** Every v1 compatibility and visual criterion has observed PASS.
  - **FAIL/stop:** Unavailable host or any failure leaves v1 BLOCKED/INCOMPLETE; never inferred from ABI/v2.
  - **Next gate:** T22.

- [ ] T22: Verify Nuke 17.1v3 Linux as a separate compatibility row.
  - **Owner:** Linux Minor-Version Verification Worker.
  - **Verification owner / sole check-off:** Independent Compatibility Reviewer.
  - **Exact scope:** Mustafar `/opt/Nuke17.1v3`, exact reviewed package/canonical inputs.
  - **Inputs/dependencies:** T17 and full §12 rules; primary/v1 results do not substitute.
  - **Actions:**
    - [ ] Execute T21's complete matrix in fresh real v3.
    - [ ] Preserve actual v3 outputs, provenance, determinism and visual observations.
  - **Evidence:** `docs/verification/motion-alignment-nuke-17.1v3-r3.md`.
  - **DONE:** Every v3 compatibility and visual criterion has observed PASS.
  - **FAIL/stop:** Unavailable host or any failure leaves v3 BLOCKED/INCOMPLETE.
  - **Next gate:** T23.

### Gate F — sealed acceptance, held-out evidence, integration, and final decision

- [ ] T23: Conduct guarded sealed acceptance and known-good preservation checks.
  - **Owner:** Acceptance Evaluation Worker, distinct from Custodian/calibrators/implementers.
  - **Verification owner / sole check-off:** Independent Acceptance Reviewer with no prior calibration role.
  - **Exact scope:** T17-frozen outputs plus Custodian-bound sealed material and per-host renders; no algorithm changes.
  - **Inputs/dependencies:** T20 comparison, T21/T22 rows, §5.3 and full §12 rules for every media-review delegate.
  - **Actions:**
    - [ ] Custodian seals identities/handles, known-good and negative controls, reported/false-confidence cases, donor facts and transitions after the freeze.
    - [ ] Evaluator records separate adjacent-frame visual, numerical, donor/provenance and transition verdicts for every case on each OS.
    - [ ] Verify known-good Source-derived controls pass and negative controls fail; otherwise mark the control round INVALID/UNRESOLVED.
    - [ ] Report every UNRESOLVED explicitly and make no per-index correction or threshold change.
  - **Evidence:** `docs/verification/motion-alignment-sealed-acceptance-r3.md`, sealed-set hash, control discrimination and per-case observations.
  - **DONE:** Control set discriminates, all required preservation/post-check criteria pass, and no unresolved case remains.
  - **FAIL/stop:** Leakage, non-discriminating controls, any preservation/visual/donor/transition failure or unresolved item blocks final acceptance and triggers separate review.
  - **Next gate:** T24 for independent held-out evidence even if T23 has a finding.

- [ ] T24: Evaluate frozen generalization on genuinely held-out media.
  - **Owner:** Held-Out Verification Worker.
  - **Verification owner / sole check-off:** Independent Held-Out Reviewer.
  - **Exact scope:** At least two novel pairs named by T04 owners, one different frame-rate ratio and one with internal cuts.
  - **Inputs/dependencies:** T17-frozen algorithm/thresholds, undisclosed held-out inputs and full §12 rules.
  - **Actions:**
    - [ ] Hash inputs and prove their identities were unavailable to calibration/implementation before freeze.
    - [ ] Run all-frame decisions/reconstruction/residuals and per-host visual review with no tuning.
    - [ ] Record each unavailable media/owner row BLOCKED rather than substituting calibration media.
  - **Evidence:** `docs/verification/motion-alignment-heldout-r3.md` or explicit unavailable-media blockers.
  - **DONE:** Every pre-registered B6 row passes with the frozen algorithm and no unresolved row remains.
  - **FAIL/stop:** Unavailable media, failed generalization, leakage or post-freeze tuning leaves B6 BLOCKED/FAIL and prevents M1 DONE.
  - **Next gate:** T25.

- [ ] T25: Integrate only the exact reviewed and verified M1 commits.
  - **Owner:** Integrator in `/home/npittas/.t3/projects/shiftloom`, shared checkout, no worktree requirement imposed by this plan.
  - **Verification owner / sole check-off:** Integration Reviewer, not root and not an implementer.
  - **Exact scope:** Exact T16-reviewed source/packages plus verification evidence, with unrelated editor files excluded.
  - **Inputs/dependencies:** T16 PASS, applicable T17–T24 evidence and no unreviewed source changes.
  - **Actions:**
    - [ ] Confirm every staged path belongs to the reviewed commit/package/evidence set.
    - [ ] Integrate/commit only owned `plugins/motion_alignment/**` and named `docs/{reviews,verification}/motion-alignment-*-r3*` evidence paths.
    - [ ] Reconfirm integrated file hashes and record remaining FAIL/BLOCKED rows; do not push or publish.
  - **Evidence:** Integration commit ID, exact path/hash list and Integration Reviewer verdict.
  - **DONE:** Integrated checkout matches the exact reviewed implementation and evidence without unrelated changes.
  - **FAIL/stop:** Hash/path mismatch, unrelated change, unreviewed repair or missing verification blocks integration; no DONE from build alone.
  - **Next gate:** T26; D4-P may remain open without preventing this integration evidence step.

- [ ] T26: Obtain the user's explicit cross-platform pixel-acceptance decision from real evidence.
  - **Owner:** Orchestrator, administrative only.
  - **Verification owner / sole check-off:** Orchestrator for recording the explicit decision, not technical acceptance.
  - **Exact scope:** T20 preserved Mustafar/Kamino renders, measured differences, exact decision/quality outcomes and native frame-steppable comparison.
  - **Inputs/dependencies:** T20 presented comparison and T25 integration status; no assumed option or tolerance.
  - **Actions:**
    - [ ] Present both real render sequences and all donor/repair/visual-quality failures separately.
    - [ ] Ask the user to define or reject cross-platform pixel acceptance after inspecting evidence.
    - [ ] Record the exact decision and scope; no silence/default/observed-max tolerance is permitted.
  - **Evidence:** Explicit user D4-P decision tied to T20 artifact hashes.
  - **DONE:** User explicitly records a cross-platform pixel criterion or explicitly rejects it and defines the resulting acceptance scope in a reviewed revision.
  - **FAIL/stop:** No reply, ambiguous response, or requested algorithm/host scope change leaves D4-P OPEN and final M1 acceptance/release blocked; return for r4 if criteria change.
  - **Next gate:** T27.

- [ ] T27: Issue the final technical M1 verification verdict.
  - **Owner:** Independent M1 Evidence Reviewer who did not implement M1.
  - **Verification owner / sole check-off:** Independent M1 Evidence Reviewer; root has no technical check-off.
  - **Exact scope:** Exact integrated commit, T16 review, T17–T24 evidence, T25 integration and T26 decision.
  - **Inputs/dependencies:** All M1 rows and open-item register.
  - **Actions:**
    - [ ] Produce `docs/verification/motion-alignment-m1-r3-verdict.md` listing every task, host minor, B/D/D-T03 gate and user decision separately.
    - [ ] Distinguish source review, runtime verification, per-host visual quality, sealed/held-out evidence, cross-platform pixel acceptance and release authorization.
    - [ ] Preserve every FAIL/BLOCKED/UNVERIFIED/OPEN item by name.
  - **Evidence:** Final DONE or INCOMPLETE verdict tied to exact integrated hash.
  - **DONE:** Every required M1 task/gate passes, known-good/held-out evidence passes, D4-P has an explicit satisfied user decision, and no M1 blocker remains.
  - **FAIL/stop:** Any missing host, failed visual/donor/repair result, blocked qualification, unavailable B6, unresolved sealed case, or open D4-P yields M1 INCOMPLETE. No deferred-host or release claim.
  - **Next gate:** None under r3. Later regression tests, deferred hosts, Shiftloom integration and publishing require separate reviewed/authorized scope.

## 10. Gap and unresolved-qualification register

| Item | Current r3 disposition / owner |
|---|---|
| B1 | Host-proxy contract bound; §4 adopts Y8 quantization and resolves non-finite/missing-alpha behavior. Actual host behavior remains T17–T19. |
| B2/B5 | Closed by engine/prototype evidence; explicit `INTER_LINEAR` and actual `BORDER_REFLECT_101` checked at T10/T16. |
| B3 | T09 candidate/residual production → T10 review → T11 fixed robust calibration → T12 integration → T17 final blind freeze. |
| B4 | Real RGBA/alpha/HDR/nonzero-origin/proxy behavior remains T17–T19 and per-host visual gates. |
| B6 | T24; missing held-out media/owners blocks final DONE. T04 must name owners or preserve the blocker. |
| D1 / D-T03-1 | T06 is compile/link only; T18 is real v2 load/runtime. Blocked probe never counts DONE. |
| D2/D6/D7 | Build policy freezes SSE2/no dispatch/OpenCV 4.12.0; T05/T07 record actual generated flags/third-party set/notices. No upgrade. |
| D3/D5 | Windows static OpenCV + `/MD`; CRT registry/toolset at T07 and actual process modules at T19. App-local CRT fallback requires user terms handling. |
| D4 exact/S | MA1E/donor/repair decisions exact cross-platform; within-host MA1/output/fields deterministic at T17–T20. |
| D4-P pixels | OPEN by explicit user sequencing decision; T20 measures/presents, T26 decides. No default tolerance or release waiver. |
| D-T03-2 | Registration source corrected; real instantiation remains T18/T19/T21/T22. |
| D-T03-3/8 | Abort/publication/thread behavior remain independent T18/T19 runtime gates. |
| D-T03-4 | Exact F-only cache/pixel preservation remains T18/T19. |
| D-T03-5/6 | Deletion and save/publication ordering remain T18/T19 with finite stops. |
| D-T03-7/9 | Bounded documentation-only T01/T02 before review/implementation; Researchers do not app-test. |
| D-T03-10 | Exact key/epoch/zero/Before-After serialization in fresh processes at T18/T19. |
| P-1 | Existing outputs cannot supply Yf/Y8. T09 adds bounded CLI `dump-proxy`; diagnostic/localization only, not host-runtime proof and not an acceptance threshold. |

## 11. Exact MA1 comparison projection versus diagnostics/provenance

Whole-file MA1 byte comparison is not used for cross-platform acceptance because residual diagnostics are continuous Layer P observations. The T09 schema divides data as follows:

- **MA1E — exact comparable projection:** schema/algorithm versions; input identities; range/fps/time origin; full geometry/PAR/view/proxy/channel presence; counters; ordered cut/shot/candidate integer tables; every Target's method/state/donor A/B/shot/fine rank; final persisted blend weight `u` as locale-independent round-trip text; and manual-epoch identity where applicable. MA1E has canonical field order and no residual or OS fields. C7/C8 compare this projection byte-for-byte and parse/re-derive every field.
- **MA1P — continuous observations:** spatial/temporal residuals, raw candidate scores/margins, fractional exposure diagnostics, and per-donor field hashes/measurements. These are hashed and compared numerically as observations; they are excluded from MA1E. Final donor/method/`u` remain exact even if diagnostics differ.
- **OS/runtime provenance:** OS/host release, compiler/CRT, package/install paths, process IDs, environment and wall-clock run metadata live in environment/package manifests, not MA1E. They are compared for qualification and preserved, never allowed to cause an editorial-decision mismatch.
- **Within-host:** complete MA1 bytes, including MA1P canonical values, and outputs must be byte-identical across repeat/reopen/separate-process runs of the same build/inputs. Cross-host: MA1E exact; MA1P/pixels observed under open D4-P.

Any donor/repair/MA1E disagreement is a separate FAIL. Negative clamping, alpha/geometry/generated-only/metadata violations are structural FAILs on either host regardless of D4-P.

## 12. Mandatory inline rules for every future evidence/testing agent

No testing or calibration agent is launched by this planning task. **Every** future delegated agent that executes a candidate/calibration/final-decision program, processes or reviews media, evaluates rendered output, performs offline verification, or launches/uses a native application must receive all rules below **verbatim in its own prompt**, regardless of task number or whether it is called calibration, review, research, evidence collection, or verification. A document link does not comply. If anything is missing, all testing stops and the agent reports the omission instead of starting. Researchers remain documentation-only and are never assigned app testing.

1. **Mouse and fresh observation.** Use Agent Desktop and its bundled computer-use skills, never Orca or Paseo. Keep `agent-desktop-accessibility.service` active on Linux. Take a fresh screenshot/accessibility observation before each action. Prefer stable accessible names/roles, keyboard navigation and numeric fields. For anything uncontrollable another way, move to the freshly observed control center, click once, and re-observe the value/state. Never reuse stale coordinates, double-click blindly, or treat a click receipt as success. Record unsupported gestures and use accessible keyboard/numeric alternatives.
2. **Never close active or stalled work.** NEVER close, quit, kill or crash Nuke or Shiftloom while any analysis/render/task is running or any generation has been sent to ComfyUI. The app's job list showing nothing is not proof that ComfyUI finished. All tasks must have finished or stalled. Even for a stalled task, stop and ask the Orchestrator; the Orchestrator asks the user, and the app closes only after the user answers. Cancel only the verification job started by the agent, observe cancellation, and re-observe idle state. Never use `pkill`, Task Manager, process kill or forced window destruction.
3. **Close/reject dialogs.** For ordinary properties/file/render dialogs use **Cancel** or Escape unless the exact step requires **OK**. For a file chooser choose **Cancel** unless the prompt supplied the exact disposable file. For an error dialog record its text, click **OK** once, and stop that check. Never accept licenses, SDK terms, firewall prompts or other agreements; stop and ask the Orchestrator.
4. **Accept only the exact fixture action.** Choose **Save/Yes/OK** only when the exact step requires saving the supplied disposable Nuke script or accepting the expected render/analysis operation. Choose **No/Don't Save** only for an explicitly authorized disposable fixture. Choose **Cancel** whenever unsure. For a render/execute panel, cancel only the agent's own job and observe it stopped.
5. **Exit Nuke normally.** Only after rule 2 is satisfied, use **File → Exit** or Ctrl+Q. Answer save prompts using rules 3–4 and observe normal closure. If Exit is unavailable or Nuke is hung, stop and report; never force-close.
6. **Unexpected state/crash.** Capture existing dialog/log/crash data and stop. Do not reproduce an already-evidenced crash/failure. Later repair verification is a new observation of changed behavior with its own evidence.
7. **Waits and scope.** No sleep/timeout/wait/poll may exceed 15 seconds except during actual live testing. Do not launch/test Nuke 17.0, After Effects or Shiftloom under M1. Do not close any application while its work is active or stalled without rule 2's safeguard.
8. **Blind custody.** Calibration/final-freeze agents receive only the explicit label-free inputs and output directories in their prompt. They may not read prior plans containing identities, reports, audits, accepted outputs, contact sheets or thread history. Media-review agents receive sealed handles only when their post-freeze task begins. Any accidental exposure is recorded and voids the affected blind round.
9. **Bounded paths and evidence.** Use only literal paths supplied in the prompt; no system/home/drive/mount discovery, symlink traversal or broad search. Hash every produced artifact. Record actual commands, tool versions and fresh observations. Never substitute a summary, imported dependency name or copied expected value for measured evidence.

## 13. Planner completion status

R3 incorporates all seven review findings and all supplied research, including the final parity protocol and the user's narrow D4-P sequencing decision. It is ready for the independent T03 review but has not been submitted by the Planner and is not review-approved or user-approved. Remaining real user decisions are: explicit M1/control approval at T04, identification of Custodian/held-out resources or acceptance of their blocked status, any CRT redistribution terms if fallback is needed, and the evidence-based D4-P decision at T26. No runtime, calibration, compiler, package, visual-quality, held-out, or cross-platform pixel qualification is claimed complete.
