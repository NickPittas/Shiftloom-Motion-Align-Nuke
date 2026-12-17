# Motion Alignment M1 — final implementation plan, revision 6

**Dispatch authority.** The user directed “revisions are rejected by me. Send the plan to ASTRA high. SINGLE REVISION. THEN IMPLEMENTATION”. This is that single Astra High planning pass. The orchestrator records the delivered R6 hash and dispatches the bounded M1 implementation. No return to Kimi, further T03 review, or additional implementation-start vote is scheduled. The independent R5 verdict remains REVISE on R5. There is no independent verdict on this exact R6 text.

**Scope.** Five delivery surfaces in order of scope: (1) shared deterministic C++17 engine, offline CLI and native Nuke 17.1 Linux/Windows hosts first, (2) Nuke 17.0 Linux/Windows later, (3) After Effects 26.5 Windows native SmartFX later, (4) Shiftloom standalone workspace later, (5) Shiftloom compositor node later. Only (1) is dispatched here. No new UI layout, editor changes, external publication or release. The evidence gates and user's separate pixel decision apply in full.

## 0. Exact review packet

R5 and the independent review are bound below. The independent R5 reviewer verified the inherited attachment hashes and ordered SDK signoff.

| Attachment | SHA-256 |
|---|---|
| `docs/implementation/motion-alignment-plugins-plan-r5.md` | `ff64978050de98862db76ed36fb35642c0d4ce4385e15fb77c677d1063e4f22d` |
| `docs/reviews/motion-alignment-plugins-plan-r5-review.md` | `eaf89268bf864eb2963298a67b880c157e33d6cc3f3eb34ecd8802d2da865d72` |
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
| `docs/implementation/motion-alignment-plugins-plan-r3.md` | `9c2e1faed4746614d3da8629a0acc1dde83805c00dea2c9f6dd56eb3e64df72c` |
| `docs/implementation/motion-alignment-plugins-plan-r4.md` | `bcc33d89be5439d467dcef301aa6f728d067970792d9f4024224d78e277669c4` |
| `docs/reviews/motion-alignment-plugins-plan-r4-review.md` | `684d5fe8124a91d3ee9f82ee8bef3d28b19fdf703f96bd42027e99ba1777f4cf` |
| `docs/reviews/motion-alignment-plugins-plan-r3-review.md` | `ca618bf02a2a98f94d4fe92a5a32ca2585165b0472514c6f5bc754ee81aade95` |
| `docs/implementation/motion-alignment-nuke17.1-time-hash-addendum-r3.md` | `4cf5041117235ea358c7ba5e40b5411cc04cfd55f3417da774642eaff49f48b6` |
| `docs/implementation/motion-alignment-nuke17.1-key-interpolation-addendum-r3.md` | `4664b477ba4f82feb6215b4155648edfc0600651708b657c03679bdcd84e8493` |
| `docs/reviews/motion-alignment-nuke17.1-sdk-r3-final-recheck.md` | `a1ddc8ca4ab6a96d29a8b01af0bf34f405b29ad8d3fb21f00af95b7e2302784b` |

All formerly missing protocols and both ordered SDK addenda exist and are incorporated below, not deferred as future promises. The independent final SDK recheck passed T01 then T02; those check-offs are carried forward unchanged and are not new execution prerequisites. T03 carries the existing independent review and this final correction handoff. T04 records the dispatch directive.

### Carried completed records

| Record | Result | SHA-256 |
|---|---|---|
| `docs/implementation/motion-alignment-nuke17.1-time-hash-addendum-r3.md` | T01 content accepted | `4cf5041117235ea358c7ba5e40b5411cc04cfd55f3417da774642eaff49f48b6` |
| `docs/implementation/motion-alignment-nuke17.1-key-interpolation-addendum-r3.md` | T02 content accepted | `4664b477ba4f82feb6215b4155648edfc0600651708b657c03679bdcd84e8493` |
| `docs/reviews/motion-alignment-nuke17.1-sdk-r3-final-recheck.md` | T01 then T02 PASS, Independent SDK Reviewer | `a1ddc8ca4ab6a96d29a8b01af0bf34f405b29ad8d3fb21f00af95b7e2302784b` |

R4 changes only the operative epoch-ownership rule: independent slip/review epochs replace the annexes' shared-epoch example. Their documented key creation/update/read/removal, constant interpolation, exact membership, view consistency, and live interop gates remain binding and signed off. Where any historical annex conflicts with this revision, §§3–11 and the corresponding tasks below govern; no SDK re-research or repeated signoff is required for unchanged key operations.

### User-approved sequencing item only — D4-P

The user explicitly decided: **“Decide after comparing real renders from Mustafar and Kamino-3. Keep cross-platform pixel acceptance open until then.”**

This approves only the evidence sequence. It is not plan approval, a pixel tolerance, a waiver, or acceptance of any parity option. R6 therefore:

- requires independent, qualified Nuke 17.1v2 real renders on Mustafar/Linux and Kamino-3/Windows from identical canonical inputs and equivalent reviewed settings;
- requires exact donor/repair decisions, byte-deterministic results within each host, and frame-by-frame visual quality on each host before comparison;
- preserves both render sequences, provenance, raw measured differences, and a native frame-steppable comparison for the user;
- leaves **D4-P cross-platform pixel acceptance OPEN** through implementation, builds, and evidence collection;
- requires the user's explicit D4-P decision at T26 before final cross-platform acceptance, M1 DONE, or release; and
- treats donor/repair disagreement or either host's independent visual-quality failure as a separate FAIL, never something D4-P can excuse.

No common-libm investigation or prior R-1/R-2/R-3 option is required or adopted.

## 1. Disposition of the independent findings

The first two R4 findings were closed by independent R5 review. Its three remaining findings are resolved in the execution contracts below. Previously closed scope, dependency, geometry, memory, epoch, SDK/publication, packaging and platform-independence decisions remain intact. T01/T02's ordered SDK signoff is unchanged. D4-P still awaits independent real Mustafar/Kamino-3 v2 renders and measured frame-step comparison.

### Finding 1 — per-option temporal residual

**Resolved in §5.1–§5.3 and T09/T10/T12/T17.** T09 evaluates every direct/single/two-donor option at the Target center while holding both provisional neighbor outputs frozen. Interior frames use both edges; shot-edge frames use only their within-shot edge; one-frame shots are `not_applicable`. The calibration population remains the provisional winner's one spatial/temporal observation per eligible Target frame, not all options. Final selection consumes the chosen option's own residual, then the immutable final displayed-sequence check runs once without changing selection.

### Finding 2 — composable fallback and displayed-check state

**Resolved in §5.3–§5.4, §11 and T12/T17/T20/T23.** `candidate_method`, `fallback_reason`, `needs_review` and `display_check` are independent persisted/projected fields. `display_check=pass`, `fail` or `not_applicable` cannot clear a fallback reason or promote an unresolved/shot-mismatch fallback. A failed display check only adds review; a passing or inapplicable check cannot erase unresolved, shot-mismatch, non-finite or other reasons. No single `final_status` field can overwrite them.

### Finding 3 — calculator and shared finalization ownership

**Resolved in §8.1/§8.5 and T09–T13.** T09 owns `engine/Calibration.cpp` and the aggregate-only `calibrate` command before T10 inspection/T11 execution. T09 also owns `engine/Decision.h`; T12 implements `engine/Decision.cpp::finalizeSequence` as the single shared final-selection/display-check operation and wires CLI analyze/render/audit. T13's Nuke Analyze and render paths call those same engine entry points, not a CLI reimplementation.

### Finding 4 — native offline rendering and geometry/peak proof

**Resolved in §4.4, §8.1/§8.6 and T08–T13/T17–T19.** Import stores hashed native RGBA32F frames as well as proxies; `NativeInput` retrieves native donor regions for CLI rendering. Independent target/source dimensions, frames and origins are supported. A bounded 4K-Source/1080p-Target fixture has exact producer commands, controlled donors/fields, full/partial render commands, known-feature observations and direct/single/two-warp peak reports. Injected-field geometry evidence is labeled separately from real DIS regeneration. T08 verifies persisted native inputs through its bounded reader. T12 first wires the production CLI render caller and T17 measures that path. The six donor/footprint values in §8.6 discriminate field selection at the measured pixel. No interim renderer or implementation-time test suite is needed.

### Finding 5 — canonical identity from ordinary host inputs

**Resolved in §7.4–§7.10, §11 and T08/T09/T13/T17–T20.** Ordinary node capture computes SHA-256 content digests over actual host-presented canonical RGBAf pixels plus timing/geometry/view/channel metadata while streaming rows. No external manifest is required for normal use. Offline manifests use the same `ContentIdentity` operation over native storage, with format conversion differences reconciled by presented-pixel digests rather than file type/path. Pixel edits, identical-content rename/move, cross-host graphs and same-host local races have distinct outcomes. T17 produces the independent EXR reference via §8.7. T18/T19 independently recompute it before checking ordinary host capture. The signed fresh MA1L publication gate and exact editorial/weight comparisons remain binding.

## 2. Fixed M1 behavior

- **Source** means generated imagery, Nuke user input **1**. **Target** means original/reference imagery, Nuke user input **0**. Output uses Target timing/geometry but only generated Source pixels and alpha. Target pixels never enter reconstruction output.
- Every Target×Source pair receives the initial comparison: **747 × 713 = 532,611** on the authorized calibration pair. Both disjoint spatial samples, independent fine checks, forward/backward interval checks, fractional exposure fitting, DIS MEDIUM, and direct/one-/two-donor reconstruction remain as evidenced in the engine contract. No cadence prefilter, early candidate dropping, hardcoded index, report-derived flag, or method-count target exists.
- Initial analysis uses 640×360 Y8; fine and residual analysis uses 960×540. Stable lowest-index ties and versioned operation order apply everywhere.
- Flow is `calc(TargetY8, SourceDonorY8)` per donor. Each two-donor field is independent. Flow is upscaled with explicit `INTER_LINEAR`, independent X/Y ratios, then `cv::remap(..., INTER_LINEAR, BORDER_REFLECT_101)` on Source RGBA. Blend is `(1-u)*A + u*B`.
- MA1 stores decisions, donors, weights, diagnostics, identities, and counters—not full flow fields. Fields regenerate deterministically from current Target/Source proxies. A different process receives the same persisted record and inputs; there is no farm cache.
- Original media and saved corrections are preserved. Invalid identity never silently reuses analysis. Abort/failure retains the last complete record.
- No Nuke 17.0, AE, Shiftloom, new UI layout, publication, or regression-test work is dispatched by M1.

## 3. Native controls in the authorized implementation scope

| Control/state | Exact behavior |
|---|---|
| **Analyze** | `PyScript_knob` opens the documented render panel for this node and recorded Target range. One job captures immutable whole-range identities. Progress = `(frames acquired + frames solved + frames final-rechecked + frames identity-validated)/(4 × frame count)` with one current-activity message. A complete MA1 publishes only after final whole-range validation. |
| **Abort** | Cooperative cancel plus `aborted()` checks during rows and computation. No partial result publishes; previous MA1 remains. Abort returns by the end of the current bounded analysis-frame acquisition/compute pass or the check FAILS. |
| **Find next flagged** | Moves strictly forward to the first current-epoch frame where MA1 `needs_review` is true and no active exact `reviewed` key exists. No wrap. If absent, frame stays put and status says `No unreviewed flagged frames`. |
| **Revisit** | Returns to the frame occupied before the latest Find-next navigation; clears only that navigation entry. No analysis/manual/review change. |
| **Before / After** | Before ignores only the current frame's active slip and uses stored automatic donors. After includes active slip. Target comparison uses Nuke's ordinary viewer input; there is no Target-output mode. |
| **Slip** | Exact-frame integer key. Zero is a present override; nonzero offsets both selected donors, clamps within the matched Source shot, preserves `u`, sets `clamped manual` when clamped, and changes only F. |
| **Reviewed** | Exact-frame Boolean key. Clearing removes the key at F and makes a still-flagged frame eligible again. Reviewed is never stored in MA1. |
| **Return to auto** | Removes only F's slip key; restores exact automatic donors/fields/pixels and leaves reviewed unchanged. Neighbor keys and outputs are unchanged. |
| **Reanalysis / changed identity** | Successful reanalysis with the same portable identity preserves active slip/review keys. A changed identity increments the current epoch after successful publication. `slip_epoch` and `reviewed_epoch` are independent exact-key companions: old keys remain saved with their own old epoch and stay inert. Writing slip at F updates only slip+`slip_epoch`; writing reviewed updates only reviewed+`reviewed_epoch`. Neither write reactivates a stale sibling. Removing either control removes only its own epoch companion. |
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

### 4.2 Full-resolution Target → common grid → native Source mapping

Let Target full format have origin `O_T=(tx,ty)` and size `(T_w,T_h)`, and Source full format origin `O_S=(sx,sy)` and size `(S_w,S_h)`. Their reduced display aspects are equal under §4 item 6. Integer host coordinates denote pixel centers; the formulas below use continuous area coordinates only internally.

For a Target output pixel center `(x,y)`:

```text
g = (x - tx + 0.5, y - ty + 0.5)                 # Target-format area coordinates
q = (g.x × 640/T_w - 0.5, g.y × 360/T_h - 0.5)   # bilinear DIS proxy-field coordinates
(fx,fy) = bilinear_sample(DIS_proxy_field, q)     # zero for direct output
g' = (g.x + fx × T_w/640, g.y + fy × 360/T_h)    # displacement in common Target pixels
d = (sx + g'.x × S_w/T_w - 0.5,
     sy + g'.y × S_h/T_h - 0.5)                  # native Source center coordinates
```

- Direct output uses `g'=g`; it is not an integer-array copy unless dimensions and origins make the mapping exactly integral. Direct and warped output both sample native Source at `d` with `INTER_LINEAR` and `BORDER_REFLECT_101`. The same-grid identity case is mathematically exact and may be optimized only when it is bit-equivalent.
- Flow is sampled at the Target output pixel's proxy coordinate, added in common Target-pixel units, and only then mapped into the donor. This supersedes the historical annex formula `X=u+fx·Sx` that mixed proxy and full-resolution coordinates.
- The full format defines border coverage. Outside the donor's data bbox but inside its full format is transparent black before sampling; reflection occurs at the full-format boundary, never by silently cropping to a nonzero-origin bbox. RGB and alpha use identical geometry.
- Partial output regions evaluate the same formulas from absolute Target `(x,y)`; they never rebase q, g, flow or donor coordinates to the region origin. PAR does not distort the common grid after the exact display-aspect check and remains Target metadata.

### 4.3 Worked offset-origin unequal-size feature

Use Target 1920×1080 at `O_T=(100,50)` and Source 3840×2160 at `O_S=(-200,100)`; `S_w/T_w=S_h/T_h=2`.

- Target `(100,50)` gives `g=(0.5,0.5)` and zero-flow `d=(-199.5,100.5)`. A constant 2×2 Source feature centered at `(-200,100)`, `(-199,100)`, `(-200,101)`, `(-199,101)` therefore appears with the identical value at Target `(100,50)`.
- Target `(1100,590)` gives `g=(1000.5,540.5)` and zero-flow `d=(1800.5,1180.5)`. A corresponding constant 2×2 feature at Source x=1800/1801, y=1180/1181 must appear at that exact Target coordinate in both full and partial renders.
- At Target `(1100,590)`, proxy displacement `(fx,fy)=(1,0.5)` gives common displacement `(3,1.5)` and donor `d=(1806.5,1183.5)`. This nonzero case must use the displaced 2×2 feature, not the zero-flow feature.

These are deterministic coordinate expectations, not visual tolerances. T09/T13 implement them; T17–T19 check full/partial, direct/one-/two-warp, transparent/negative/overbright RGBA and exact return-to-auto on this or an equivalent fully recorded fixture.

### 4.4 Native-buffer and conversion boundary

Source reconstruction buffers remain native `S_w×S_h`; warped donors, flow maps and output are Target-grid `T_w×T_h`. Target pixels for flow regeneration are streamed into a native Target-luma f32 plane, never into a reconstruction RGBA buffer. Source native RGBAf is retained for sampling while its native luma f32 conversion transient is built. These transients are included in §6 and released before idle.

## 5. Blind candidates, residuals, thresholds, and sealed acceptance

### 5.1 Threshold-independent production — T09/T11 order

For every Target frame, before any residual threshold exists:

1. Run engine-contract all-pairs matching, anchor/interval checks, fine rank, shot correspondence, and fractional exposure.
2. Build the same-shot ordered donor list: three stable nearest-exposure donors plus eligible previous donor. Apply the evidenced exposure-range rule and deterministic fallback.
3. For each eligible donor produce a direct candidate and an independent DIS-warp candidate. Where bracketing pre/post donors exist, independently warp both and produce the `u` blend. Apply the evidenced option penalties 1.0/1.01/1.02 and strict `(score, option order)` ordering.
4. Retain the provisional minimum-ladder-score option without a B3 gate and freeze its previous/current/next outputs as the provisional neighbor triplet for frame i. Also retain accepted-direct candidates for their mandatory residual recheck. This provisional winner is only a calibration vehicle, not a final accepted result.
5. Produce every option's 960×540 output and exact spatial residual. For **each** direct/single/two-donor option `o`, compute `M_option[i,o]` by replacing only the center of the frozen provisional triplet with option o's output. Keep provisional previous and next outputs unchanged. Interior frames evaluate both `previous→option` and `option→next`; a shot's first frame evaluates only `option→next`, and its last only `previous→option`, using the frame's validated Target motion/gradient weights and `[1::2,1::2]` sampling. Never cross a cut. A one-frame shot records `not_applicable` and uses no temporal threshold.
6. Store every option's residual and the provisional winner separately inside the sealed calibration workspace. Only the provisional winner contributes its one spatial observation and, when applicable, one temporal observation to the B3 population; alternate options never enlarge or reshape that distribution. The calibration operator/reviewer receives aggregates, not per-index reports.

The affine candidate definitions in the research blind protocol are replaced by these steps. No new estimator or acceptance count is introduced.

### 5.2 Fixed B3 derivation

T11 computes the following in float64 with stable sorting over all 747 provisional outputs, separately for spatial residual `S` and temporal residual `M`:

```text
median(x)       = middle value, or arithmetic mean of the two middle values
MAD(x)          = median(abs(x - median(x)))
threshold(x)    = median(x) + 3 × 1.4826 × MAD(x)
```

- Non-finite residual input is a calibration FAIL, not silently omitted. A one-frame shot's explicit `not_applicable` is not non-finite: spatial calibration still includes all 747 frames, while temporal calibration uses every frame with a within-shot neighbor and records the exact applicable/not_applicable counts. No zero is imputed and no frame loses its final decision. If the temporal-applicable population is empty, B3 is BLOCKED because no M_threshold exists; no default is supplied.
- If MAD is zero, threshold equals median; no epsilon is added.
- Public `calibration-bundle.json` contains only the two medians, MADs, thresholds, frame/comparison counts, algorithm/schema versions, and hashes of the sealed aggregate inputs/environment. It contains no per-frame rows or report information.
- The constants 3 and 1.4826 are a pre-registered robust-outlier rule carried from R5, not values fitted from observed output. Any different rule requires a new plan revision and a new blind round.
- T12 integrates exactly these two thresholds. Final options are considered in the frozen `(score, option order)` order; the first whose **own** spatial residual ≤ S_threshold and whose own `M_option`, when applicable, ≤ M_threshold is selected. The provisional winner's scalar is never reused for an alternate option. One-frame shots apply only the spatial gate and record temporal `not_applicable`. A retained direct must also satisfy structural/fine/shot gates and both residuals. If none passes, the deterministic safe Source fallback remains flagged `unresolved`/`shot mismatch`.
- T17 runs the same production functions and freezes all 747 final decisions before any sealed evidence is opened.

### 5.3 Independent decision, fallback, review, and display-check fields

Every final frame persists four independent editorial fields; there is no overriding `final_status`:

- `candidate_method`: the actual displayed reconstruction (`direct`, `single-warp`, `two-frame`, or `safe-source-fallback`).
- `fallback_reason`: `none` or the stable reason (`unresolved`, `shot-mismatch`, `fine-check-rejected`, `non-finite-input`, `geometry-error`, or `no-candidate-passed`). Fallback output retains its reason permanently for that decision.
- `needs_review`: true whenever fallback_reason is not `none`, a structural/shot/manual clamp condition requires it, or the final display check fails. It never automatically becomes false because an edge passes or is inapplicable.
- `display_check`: `pass`, `fail`, or `not_applicable`, computed only by §5.4 after final selection. One-frame fallback and resolved frames both use `not_applicable`.

These fields compose independently: unresolved/pass, unresolved/fail, unresolved/not_applicable, shot-mismatch/pass, shot-mismatch/fail, and shot-mismatch/not_applicable all retain their exact reason and `needs_review=true`. A resolved candidate with display_check=fail has fallback_reason=`none` but needs_review=true; a resolved candidate with pass/not_applicable retains its independent structural review reasons, if any. Neither branch promotes a fallback to selected/accepted-direct. Audit and MA1E project all four fields, donors and exact weight; no derived `selected` label is persisted as a substitute.

### 5.4 Final displayed-sequence temporal recheck

Final acceptance has a second, bounded phase after every frame's candidate has been selected by §5.2:

1. Materialize the selected Source-derived output for every Target frame in Target order. This ordered sequence is the only final displayed neighbor sequence; provisional calibration neighbors no longer participate.
2. For each frame i, recompute the engine-contract temporal residual `M_final[i]` from the final displayed previous/current/next outputs and corresponding Target frames, using the same motion/gradient weights and `[1::2,1::2]` sampling as the validated formula. At a shot boundary use only the within-shot neighbor(s). Persist incident displayed-edge difference maps for diagnosis, but do not invent a second edge threshold.
3. A shot with at least two frames has a finite temporal scalar for each frame: one displayed edge for an edge frame and at most two for an interior frame. **A one-frame shot records `display_check=not_applicable` and no numeric `M_final`; it performs no temporal-threshold comparison and is not treated as residual zero.** Its spatial, donor, shot and visual gates still apply.
4. If `M_final[i] > M_threshold`, set `display_check=fail` and `needs_review=true` for frame i while preserving candidate_method and fallback_reason unchanged. Keep the already selected Source-derived candidate, donors, weight and displayed pixels fixed as an explicitly unverified output. Do not reselect a candidate, change either neighbor, invalidate the sequence, or iterate until the edge passes. There is no invalidate-and-loop path.
5. Otherwise set `display_check=pass`; for a one-frame shot set `not_applicable`. Neither outcome changes candidate_method, fallback_reason, donors, weight or any pre-existing review reason. The display check can add review but can never promote or erase fallback state.

Abort during final selection/recheck publishes no partial sequence and preserves the previous complete MA1. MA1P/audit stores per-option residuals, the provisional winner residual `M_provisional`, final candidate spatial residual, and final displayed residual `M_final` or `not_applicable`. MA1E stores the independent candidate_method/fallback_reason/needs_review/display_check fields. Calibration uses only provisional aggregate residuals; T17 freezes both final selection and this one final displayed recheck; T20 compares final editorial decisions exactly; T23 visual/numerical/preservation checks consume only final displayed evidence, with provisional values available solely as diagnostics.

### 5.5 Sealed known-good and reported-frame post-check — T23

A named Custodian, not a calibrator, implementer, calibration reviewer, or acceptance evaluator, receives prior manual material only after T17's freeze. The Custodian records hashes and opaque handles for:

- known-good Source-derived automatic outputs that must be preserved;
- known-bad/negative comparators that must not satisfy the preservation criterion;
- the 44 previously reported cases, including the nine false-confidence cases, without exposing their identities to blind personnel;
- generated-donor/provenance facts and new-shot transition facts already present in the evidence; and
- untouched comparison cases selected by a recorded deterministic sampling rule.

R6 does not expose their frame identities to blind personnel. Sealed acceptance separately records:

1. **Visual:** adjacent-frame playback for every sealed case on each host, with PASS/FAIL/UNRESOLVED and verbatim observation. UNRESOLVED never counts as PASS.
2. **Numerical:** frozen spatial/temporal residuals and measured comparison against sealed Source-derived accepted renders under the same-host exact rules and the open cross-host D4-P boundary. Target is a residual reference only, never preservation output.
3. **Donor/provenance:** exact expected donor/method/shot where the sealed contract establishes it; a custodian-approved alternate must be explicit, not improvised by the evaluator.
4. **Transition:** no cross-shot donor, geometry pop, duplicated/dropped content, or new adjacent-frame flicker; cut and non-cut strata are reported separately.

The control set is valid only if known-good controls PASS and negative controls FAIL the preservation check. A non-discriminating control set makes the round INVALID/UNRESOLVED, not a product pass. Aggregate PASS requires every required case and control to pass with no unresolved item. Any leakage voids the round; no retune is permitted.

### 5.6 Held-out B6

At least two genuinely novel pairs are required: one with a different frame-rate ratio and one with internal cuts. Their identities remain undisclosed to calibration/implementation until after T17. No post-disclosure tuning is allowed. Missing clips/owners remain explicit BLOCKED rows and prevent final M1 DONE unless the user explicitly approves a reduced final scope in a later revision; silence is not acceptance.

## 6. Corrected memory, concurrency, and field verification

### 6.1 Corrected fixed accounting

Let `Q=230,400`, `F=518,400`, `S=native Source full-format area`, `T=Target/output full-format area`, `N=N_t+N_s`, `K=node count`, `R=concurrent renders`, `M=serialized MA1 bytes`, and `M'=measured parsed record bytes`. `C_analysis` is measured OpenCV/internal scratch for the active analysis/candidate phase; `C_cv` is measured per active render. `C_analysis`, `C_cv`, `H`, `M`, and `M'` are measured, never inferred from string length.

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

The memory research's fine fixed-core sum is arithmetically corrected even on its own float-proxy assumptions: `29,030,400 + 6,451,200 + 24,883,200 = 60,364,800`, not 59,364,800. R6's Y8-only proxy implementation uses the table above instead; it does not allocate both obsolete float proxies and additional Y8 planes.

For the evidenced `N=1,460` example, fixed initial storage before tile/summary/parsed terms is **35,216,640 B**; fixed fine/residual storage before those terms is **46,160,640 B**. These are derived bounds, not runtime measurements.

### 6.2 Exact render scratch for unequal native sizes

Let `S=S_w×S_h` be native Source full-format area and `T=T_w×T_h` be Target/output full-format area; P in earlier drafts is replaced by these distinct terms. Source RGBAf buffers are 16S each; Target-grid RGBAf buffers are 16T each; a Target-grid CV_32FC2 flow/map is 8T. Native Source/Target luma conversion transients are 4S/4T and are counted once even with two donors because conversion is sequential. Direct sampling uses a reusable Target-row CV_32FC2 map of at most `8T_w` bytes. OpenCV-internal allocations remain `C_cv`.

| Case | Engine-owned fixed scratch per active render, excluding `C_cv` |
|---|---|
| Direct | native Source RGBAf 16S + Target output RGBAf 16T + row map ≤8T_w = **16S + 16T + 8T_w** |
| One warp | native Source 16S + Target-grid warped donor 16T + output 16T + flow/map 8T + native luma transients 4S+4T + proxy Target/Source Y8 and proxy flow 10Q = **20S + 44T + 10Q** |
| Two warps | two native Source 32S + two Target-grid warped donors 32T + output 16T + two flow/maps 16T + one Source-luma transient 4S + Target-luma transient 4T + proxy planes/fields 19Q = **36S + 68T + 19Q** |

The formula assumes all listed buffers are simultaneously admitted, so it remains a bound even if implementation lifetimes reduce the peak. Direct/single cases do not allocate a second donor or field. Target RGBAf is not retained for reconstruction; its 4T luma transient is the only engine-owned full Target conversion plane. Host-owned row duplication remains H.

Define `render_scratch` as exactly one row of this table plus that render's `C_cv`, **without R**. Total concurrent render scratch is then `R × render_scratch` once; the already-scaled term is never multiplied by R again. Candidate reconstruction uses the same native-S/Target-output formulas as a separate analysis phase, with no second candidate set admitted.

For the supported Source 3840×2160 (`S=4T`) / Target 1920×1080 (`T=2,073,600`) case:

| Case | Fixed bytes, excluding `C_cv` and H |
|---|---:|
| Direct | `16S+16T+8T_w = 80T+15,360 = 165,903,360 B` |
| One warp | `20S+44T+10Q = 124T+10Q = 259,430,400 B` |
| Two warps | `36S+68T+19Q = 212T+19Q = 443,980,800 B` |

T17 records the corresponding offline peak and T18/T19 record actual full/partial host peaks for this fixture, with R and K explicit. A partial region does not reduce these full-format engine allocations; any additional host partial-region copies belong to H.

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
4. For **every analyzed frame and view on both ordinary inputs**, capture two identities without an external manifest:
   - **Portable MA1E content identity:** `ContentIdentity` streams the actual returned-Iop rows into SHA-256 over a canonical record containing little-endian RGBA32F in R,G,B,A order, channel-presence flags, full format/origin/dimensions, data-bbox coverage, PAR, frame/time/range/fps/time-origin, view and proxy. Outside-bbox pixels are transparent black; negative/overbright/negative-zero and non-finite float bit patterns are preserved without clamp/color transform. Missing alpha is a marker, not fabricated pixel data. Per-frame records combine in input/frame/view order into Target and Source sequence digests. Original paths, filenames, Read-node names, host Op hashes and topology are excluded.
   - **Local MA1L race identity:** generated-op hash/`haveHash`, upstream topology/connection identity and local context, exactly as signed in T01. Store no host pointers.
   Capture digesting shares the existing row/luma buffers, has no full-clip pixel allocation, and checks cancellation during row loops. Actual host-presented pixels—not original path metadata—are authoritative.
5. At `endExecuting`, a fresh `Execute` repeats the signed whole-range MA1L revalidation **and recomputes the canonical per-frame/sequence content digests**, remaining alive through publication. Publish only if both identities, every metadata element and payload length/hash match. An upstream pixel edit therefore fails even if a path or external file hash is unchanged. This preserves the signed fresh local publication gate and adds no per-render whole-range scan; actual edit exclusion, callback lifetime and publication order remain live gates.
6. A job token carries cancelled/superseded/completed state; a node-lifetime weak token prevents late publication after destruction. The token is not evidence that host deletion during a callback is safe; T18/T19 must observe that case.
7. D-T03-7 and D-T03-9 remain closed under the carried T01/T02 signoff. No `input_frame` symbol or unnamed interpolation byte may be invented.
8. Exact key presence uses the signed T02 view-consistent Python writer and C++ reader: `is_key_at(F,c,v)` and `get_value_at_view(F,v,c)` after animation enablement, with `changeInterpolation(..., nuke.CONSTANT)` on every write. Both epoch companions use those same exact write/read/removal operations and are never evaluated as held curve values. Zero override is presence+value zero. `reviewed` is only a knob; MA1 has no reviewed member. Two hidden animated integer knobs, `slip_epoch` and `reviewed_epoch`, independently bind their respective controls to identity generation. A control is active iff its own exact key exists and its own epoch key equals the current epoch. Only the active control and its own epoch contribute to F's hash.
9. Reanalysis with unchanged portable content identity retains active keys. Only a portable content/geometry/timing/view change advances epoch after successful publication. A same-content move/rename, different host graph, or same-host topology/path change with identical canonical pixels does not advance epoch. During an in-flight job, any MA1L mismatch still rejects that candidate conservatively and preserves the prior record; a fresh capture/publication is required, but identical portable pixels keep existing keys active. A different host's local graph/path with matching portable identity neither forces reanalysis nor advances epoch. If both controls exist in epoch A, a B-epoch slip write leaves A-epoch reviewed inert; conversely a B-epoch reviewed write leaves A-epoch slip inert. Return-auto removes slip+`slip_epoch` only; clear-reviewed removes reviewed+`reviewed_epoch` only. No boundary/sentinel keys or shared companion are used.
10. Every race has a trigger and finite observation in T18/T19: Abort A; start B during A; delete node during A; save during A; save immediately after B; mutate input content away from current frame; rewire input; change range/fps/geometry/view/proxy; render while Analyze runs. Any hang, stale/partial publish, late access, or neighbor invalidation FAILS and stops the affected gate without closing the app forcibly.

## 8. Build graph, targets, directories, and exact package identity

### 8.1 Owned source/package surface

Only new files below `plugins/motion_alignment/` are implementation scope:

```text
CMakeLists.txt                         # T08 CLI/import; T09, T12 add their sources; T13 conditional Nuke target
cmake/Dependencies.cmake              # T08
cmake/OpenCV-4.12.0-linux.cmake       # T05
cmake/OpenCV-4.12.0-windows.cmake     # T07
cmake/Nuke.cmake                      # T13 only
engine/Proxy.h                        # T08: shared float→Yf/Y8 conversion
engine/Proxy.cpp                      # T08
engine/NativeInput.h                  # T08: bounded native-frame/region reads
engine/NativeInput.cpp                # T08
engine/MotionAlignment.h              # T09
engine/Analysis.cpp                   # T09
engine/Reconstruction.cpp             # T09: shared renderDecision/native sampling; T12 calls it
engine/Persistence.cpp                # T09
engine/Cache.h                        # T09
engine/ContentIdentity.h              # T08: shared streaming canonical digest before import
engine/ContentIdentity.cpp            # T08
engine/Calibration.cpp                # T09: aggregate-only calibrate before T10
engine/Decision.h                     # T09: finalizeSequence/renderDecision interface
engine/Decision.cpp                   # T12: sole final selection/display-check implementation
engine/CalibratedThresholds.h         # T12 only
cli/MotionAlignCli.cpp                # T08/T09/T12
cli/RawManifest.h                     # T08
cli/RawManifest.cpp                   # T08
cli/raw-manifest.schema.json          # T08
cli/controlled-decision.schema.json   # T09: generic offline controlled render input, not a test suite
nuke/MotionAlignNuke.cpp              # T13
nuke/Plugin.cpp                       # T13
packaging/linux/package-layout.json    # T14 static definition, no final artifact hash/commit self-reference
packaging/linux/ShiftloomMotionAlignNuke17_1.map
packaging/linux/NOTICE
packaging/linux/LICENSE.opencv
packaging/windows/package-layout.json  # T15 static definition, no final artifact hash/commit self-reference
packaging/windows/ShiftloomMotionAlignNuke17_1.def
packaging/windows/NOTICE
packaging/windows/LICENSE.opencv
```

T08 configures the CLI with only its own existing sources. T09 adds its translation units to that target when delivered, T12 adds Decision.cpp with its caller, and T13 alone enables the Nuke target. At T09 a declaration of finalizeSequence creates no link dependency. The shared call boundary from T09 onward is `Decision.h`: `finalizeSequence(const CandidateSequence&, const CalibrationThresholds&, CancellationToken&)` is implemented only in `Decision.cpp` and returns the complete independent per-frame decision/display records. `renderDecision(const FrameDecision&, NativeFrameSource&, FlowSource&, CancellationToken&)` is implemented in `Reconstruction.cpp`; CLI `NativeInput` and Nuke returned-Iop rows are the two NativeFrameSource implementations, and injected/real-DIS are distinct FlowSource implementations. CLI analyze and Nuke Analyze call finalizeSequence. CLI render and Nuke rendering call renderDecision. CLI audit reads the persisted records.

No existing editor, vendored dependency, prior plan, or research file is editable by implementation.

### 8.2 Actual paths and producers

- CLI target: `shiftloom_motion_align`; executables:
  - `build/ma-cli-linux/bin/shiftloom_motion_align`
  - `build/ma-cli-windows/bin/shiftloom_motion_align.exe` (CMake per-config runtime output pinned to this path).
- Linux probe directory/output: `build/ma-ndk-probe-linux/NormaliseExecute.so`.
- Nuke target: `ShiftloomMotionAlignNuke17_1`; build outputs under `build/ma-n171-linux/` and `build/ma-n171-win/`.
- Packages: `build/ma-package-linux/ShiftloomMotionAlign/` and `build/ma-package-windows/ShiftloomMotionAlign/`.
- Calibration: `work/ma-r6/calibration/{input,candidates,residuals}`; final blind output: `work/ma-r6/final`; offline evidence: `work/ma-r6/offline`.
- `shiftloom_motion_align import` is the label-free movie manifest producer, and `import-float` is the separate real-float manifest producer. They record decoder/tool versions where applicable, exact commands, input SHA-256, frame counts/timestamps/fps, dimensions, per-frame hashes, and Q/F RGBA32F, Yf32 and Y8 paths. Movie import streams native decoded RGBA through shared `Proxy.cpp`; float import reads existing little-endian RGBA32F without an 8-bit round trip. Both also store per-frame native full-format RGBA32F under `input/native/{target,source}/` with independent dimensions/origins/bbox/PAR/times/views and SHA-256. `NativeInput` performs bounded native frame/region reads for later render; proxy-only artifacts are never presented as native donor storage. Native disk admission is checked against `16(S×N_s + T×N_t)` plus proxy/candidate requirements before processing. A gray-only manifest is insufficient because Yf cannot be recovered from Y8. Both consume only explicit paths and perform no discovery.
- Canonical host-input production is a T17 verification setup task using ordinary Nuke Read/Write nodes to make one frame-numbered 32-bit float EXR package and SHA-256 manifest. Both primary hosts receive the identical package, not each other's rendered outputs. T17 uses §8.7 to decode these exact EXRs independently and submit actual floats plus complete metadata to T08 ContentIdentity. Movie import, EXR file hashes, portable digests and MA1L each have distinct evidence.

### 8.3 Frozen arithmetic and loader policy

- Source input: official OpenCV 4.12.0 archive plus user-supplied expected tarball/tag hashes. Outputs: `build/opencv-4.12.0-linux`, `build/opencv-4.12.0-install-linux`, and corresponding Windows directories. `OPENCV_CMAKE_DIR` is discovered only inside the install output after `OpenCVConfig.cmake` exists; source and install prefixes are never interchangeable.
- Both OS: `BUILD_LIST=core,imgproc,video`, `CPU_BASELINE=SSE2`, `CPU_DISPATCH=""`, OpenCL/IPP/ITT/TBB/OpenMP and all codec/UI/test/example/app/Java/Python options OFF per build-policy §2–§5.
- Linux: shared OpenCV, Release, same qualified GCC for dependency/engine, `-fno-fast-math -ffp-contract=off`, new ABI, `$ORIGIN` RUNPATH on plug-in and installed OpenCV libraries.
- Windows: static OpenCV primary, VS2022 vc143 x64 Release, `/fp:strict`, `/MD`, no OpenCV DLL dependency. No global PATH or loader-search mutation. Static-mode defect may trigger only the build policy's reviewed absolute-path delay-load fallback.
- Linux non-private binding or SONAME collision triggers reviewed static fallback. Any OpenCV version/dispatch/arithmetic change requires separately authorized changed scope and a new blind freeze.

### 8.4 Exact per-platform package hashing and loaded-path proof

Linux and Windows have separate generated outputs, never a shared manifest path:

- `build/ma-package-linux/ShiftloomMotionAlign/dependency-manifest.json` and `package-manifest.json`;
- `build/ma-package-windows/ShiftloomMotionAlign/dependency-manifest.json` and `package-manifest.json`.

Each platform Package Implementer owns only its two external files. They are build artifacts, not tracked inputs overwritten by another row. Each manifest names `definition_commit`: the exact pre-existing T13/T14 Linux or T13/T15 Windows source/package-definition commit that already exists when artifact generation begins. The final manifest/archive hashes are written only into T16's external review record and subsequent host evidence. No manifest contains its own hash, its archive's hash, or the ID of a commit that would introduce the manifest itself.

Each `package-manifest.json` contains a path-sorted entry for **every** shipped payload: plug-in, every Linux OpenCV `.so`/symlink target or Windows static-library link-input record, export map/`.def` and `package-layout.json` source identity, NOTICE, LICENSE.opencv, any EffectCraft attribution if text was copied, and any explicitly authorized CRT payload. Each entry records byte size and SHA-256. The dependency manifest binds source/tag hashes, effective compiler flags, generated CPU definitions, configure summary, notices, install layout and `definition_commit`.

T18 appends actual Linux OpenCV absolute paths from `/proc/<nuke_pid>/maps` to external host evidence; T19 records actual Windows CRT module absolute paths and static-link evidence. Runtime observations never rewrite the sealed package manifest. Import/export names alone are not loader proof. The exact externally reviewed manifest/archive hashes are required inputs to the corresponding host row.

### 8.5 Literal producer → consumer command chain

All paths below are relative to `/home/npittas/.t3/projects/shiftloom` unless absolute. The producer creates its declared output directory; no command discovers media or overwrites another stage's manifest. Linux uses `MA_CLI="$PWD/build/ma-cli-linux/bin/shiftloom_motion_align"`; Windows uses `MA_CLI="$PWD/build/ma-cli-windows/bin/shiftloom_motion_align.exe"` with the identical arguments and platform-specific absolute roots. `$FFMPEG_BIN` and `$FFPROBE_BIN` are the explicit tool paths recorded by T11, not lookup/discovery inputs.

```sh
MA_CLI="$PWD/build/ma-cli-linux/bin/shiftloom_motion_align"
CAL="$PWD/work/ma-r6/calibration"
FINAL="$PWD/work/ma-r6/final"

"$MA_CLI" import \
  --ffmpeg "$FFMPEG_BIN" --ffprobe "$FFPROBE_BIN" \
  --target "/mnt/Dagobah/Projects/Retime/DUREX 01 1-35__G1.mov" \
  --source "/mnt/Projects/Retime/openart-cgt-20261209233023-m4zub_1796830627691_83ccacac.mp4" \
  --out-dir "$CAL/input" --manifest "$CAL/input/raw-manifest.json"

"$MA_CLI" candidates \
  --manifest "$CAL/input/raw-manifest.json" \
  --out-dir "$CAL/candidates/frames" --record "$CAL/candidates/candidates.ma1"

"$MA_CLI" residuals \
  --manifest "$CAL/input/raw-manifest.json" \
  --candidates "$CAL/candidates/candidates.ma1" --candidate-dir "$CAL/candidates/frames" \
  --out-dir "$CAL/residuals" --table "$CAL/residuals/provisional-residuals.csv"

"$MA_CLI" calibrate \
  --residuals "$CAL/residuals/provisional-residuals.csv" \
  --environment "$CAL/input/environment.json" \
  --out "$CAL/calibration-bundle.json"

"$MA_CLI" analyze \
  --manifest "$CAL/input/raw-manifest.json" \
  --candidates "$CAL/candidates/candidates.ma1" --candidate-dir "$CAL/candidates/frames" \
  --calibration "$CAL/calibration-bundle.json" \
  --out-dir "$FINAL" --record "$FINAL/final.ma1" --displayed-dir "$FINAL/displayed"

"$MA_CLI" render \
  --manifest "$CAL/input/raw-manifest.json" --analysis "$FINAL/final.ma1" \
  --out-dir "$FINAL/rendered"

"$MA_CLI" audit \
  --manifest "$CAL/input/raw-manifest.json" --analysis "$FINAL/final.ma1" \
  --displayed-dir "$FINAL/displayed" --provisional-residuals "$CAL/residuals/provisional-residuals.csv" \
  --out-dir "$FINAL/audit" --exact-projection "$FINAL/audit/final-ma1e.json" \
  --report "$FINAL/audit/final-residuals.csv"

"$MA_CLI" dump-proxy \
  --manifest "$CAL/input/raw-manifest.json" --out-dir "$FINAL/audit/proxy"
```

Both import producers write the same versioned raw-manifest format consumed by candidates/render/dump-proxy. Candidates produce both the record and candidate frames consumed by residuals/analyze. Residuals produce the sole calibration input. Analyze consumes frozen thresholds and candidates, performs §5.4's final displayed recheck, and produces final.ma1 plus the displayed sequence consumed by render/audit. Audit consumes final—not provisional—displayed evidence and separates MA1E/MA1P.

For real float fixtures, T08 also provides the generic `import-float` producer; it does not generate expected test answers:

```sh
"$MA_CLI" import-float \
  --target-raw "$PWD/work/ma-r6/offline/float-fixture/target.rgba32f" \
  --source-raw "$PWD/work/ma-r6/offline/float-fixture/source.rgba32f" \
  --target-width 16 --target-height 16 --target-frames 1 \
  --source-width 16 --source-height 16 --source-frames 1 \
  --target-origin 0 0 --source-origin 0 0 \
  --out-dir "$PWD/work/ma-r6/offline/float-fixture/input" \
  --manifest "$PWD/work/ma-r6/offline/float-fixture/input/raw-manifest.json"
```

T17 writes those little-endian float32 inputs with the exact standard-library command in its actions, then executes this literal chain with the frozen calibration constants but a completely separate artifact namespace:

```sh
FIX="$PWD/work/ma-r6/offline/float-fixture"
"$MA_CLI" candidates --manifest "$FIX/input/raw-manifest.json" \
  --out-dir "$FIX/candidates/frames" --record "$FIX/candidates/candidates.ma1"
"$MA_CLI" residuals --manifest "$FIX/input/raw-manifest.json" \
  --candidates "$FIX/candidates/candidates.ma1" --candidate-dir "$FIX/candidates/frames" \
  --out-dir "$FIX/residuals" --table "$FIX/residuals/provisional-residuals.csv"
"$MA_CLI" analyze --manifest "$FIX/input/raw-manifest.json" \
  --candidates "$FIX/candidates/candidates.ma1" --candidate-dir "$FIX/candidates/frames" \
  --calibration "$CAL/calibration-bundle.json" \
  --out-dir "$FIX/final" --record "$FIX/final/final.ma1" --displayed-dir "$FIX/final/displayed"
"$MA_CLI" render --manifest "$FIX/input/raw-manifest.json" --analysis "$FIX/final/final.ma1" \
  --out-dir "$FIX/final/rendered"
"$MA_CLI" audit --manifest "$FIX/input/raw-manifest.json" --analysis "$FIX/final/final.ma1" \
  --displayed-dir "$FIX/final/displayed" --provisional-residuals "$FIX/residuals/provisional-residuals.csv" \
  --out-dir "$FIX/final/audit" --exact-projection "$FIX/final/audit/final-ma1e.json" \
  --report "$FIX/final/audit/final-residuals.csv"
```

The fixture is never combined with the two-movie calibration distribution. Its one-frame temporal result must be `not_applicable`. Whether the frozen ladder selects a candidate or its deterministic safe-unresolved Source fallback, the generated-only output must preserve the supplied negative/overbright/zero-alpha RGBA values; the fixture never fabricates an accepted match.

### 8.6 Native unequal-size geometry producer and bounded render consumers

`import-float` accepts independent `--target-width/height/frames` and `--source-width/height/frames`, origins, PAR and timing metadata, and stores native frames plus proxies. `render` obtains donors through `NativeInput`; its generic `--controlled-decision`, optional `--flow-a/--flow-b`, `--regenerate-flow` and `--region` arguments are normal offline CLI operations, not a Nuke hidden control or a test framework. Controlled JSON follows T09's schema. Injected-field output is labeled `geometry_injected`; `--regenerate-flow` is mutually exclusive with `--flow-a/--flow-b`, is labeled `real_dis`, and records the actual per-donor fields. Neither label is inferred from the other.

T17 executes the following bounded producer once. It streams rows, creates two native Source frames and one Target frame, and writes constant Q-sized CV_32FC2 fields plus controlled decisions. This is verification data authored after implementation, not test code added by an implementer.

```sh
python - <<'PY'
from pathlib import Path
import json, struct
root=Path('work/ma-r6/offline/geometry'); root.mkdir(parents=True,exist_ok=True)
TW,TH,SW,SH=1920,1080,3840,2160
base=(.25,.5,.75,1.)
# Within each donor, zero/A/B footprints have different exact float32 values.
patches=[{'zero':(-2.,.5,3.,0.),'single':(2.,-.25,1.5,.5),'double':(6.,0.,0.,1.)},
         {'zero':(16.,1.,0.,0.),'single':(32.,0.,1.,.5),'double':(.5,1.,-.5,1.)}]
points={'zero':[(0,0),(1,0),(0,1),(1,1),(2000,1080),(2001,1080),(2000,1081),(2001,1081)],
        'single':[(2006,1083),(2007,1083),(2006,1084),(2007,1084)],
        'double':[(1994,1082),(1995,1082)]}
for donor in (0,1):
    feature={p:patches[donor][kind] for kind,ps in points.items() for p in ps}
    with (root/f'source-{donor}.rgba32f').open('wb') as f:
        for y in range(SH):
            row=bytearray()
            for x in range(SW): row += struct.pack('<4f',*feature.get((x,y),base))
            f.write(row)
with (root/'target.rgba32f').open('wb') as f:
    for y in range(TH):
        row=bytearray()
        for x in range(TW): row += struct.pack('<4f',*base)
        f.write(row)
for name,field in [('field-a',(1.,.5)),('field-b',(-1.,.25))]:
    with (root/f'{name}.cv32fc2').open('wb') as f:
        for _ in range(640*360): f.write(struct.pack('<2f',*field))
common={'version':1,'target_frame':0,'fallback_reason':'none','needs_review':False}
for name,method,donors,u in [('direct','direct',[0],0.),('single','single-warp',[0],0.),('two','two-frame',[0,1],.25)]:
    (root/f'{name}.json').write_text(json.dumps(dict(common,candidate_method=method,donors=donors,u=u),sort_keys=True))
PY
```

The exact importer and render commands are:

```sh
GEOM="$PWD/work/ma-r6/offline/geometry"
"$MA_CLI" import-float \
  --target-raw "$GEOM/target.rgba32f" --source-raw "$GEOM/source-0.rgba32f" \
  --additional-source "$GEOM/source-1.rgba32f" \
  --target-width 1920 --target-height 1080 --target-frames 1 \
  --source-width 3840 --source-height 2160 --source-frames 2 \
  --target-origin 100 50 --source-origin -200 100 \
  --target-par 1 1 --source-par 1 1 --fps 25 1 --time-origin 0 \
  --out-dir "$GEOM/input" --manifest "$GEOM/input/raw-manifest.json"

for method in direct single two; do
  args=(--manifest "$GEOM/input/raw-manifest.json" --controlled-decision "$GEOM/$method.json")
  if test "$method" != direct; then args+=(--flow-a "$GEOM/field-a.cv32fc2"); fi
  if test "$method" = two; then args+=(--flow-b "$GEOM/field-b.cv32fc2"); fi
  "$MA_CLI" render "${args[@]}" --out-dir "$GEOM/$method/injected/full" --region 100 50 1920 1080
  "$MA_CLI" render "${args[@]}" --out-dir "$GEOM/$method/injected/partial" --region 1000 500 200 200
  if test "$method" != direct; then
    "$MA_CLI" render --manifest "$GEOM/input/raw-manifest.json" --controlled-decision "$GEOM/$method.json" --regenerate-flow --out-dir "$GEOM/$method/real-dis/full" --region 100 50 1920 1080
  fi
done
```

T17 then executes this literal consumer; assertions are verification observations made after implementation, not implementation-time tests:

```sh
python - <<'PY'
from pathlib import Path
import json,struct
G=Path('work/ma-r6/offline/geometry')
expected={'direct':(-2.,.5,3.,0.),'single':(2.,-.25,1.5,.5),'two':(1.625,.0625,1.,.625)}
fixed={'direct':165903360,'single':259430400,'two':443980800}
for method in ('direct','single','two'):
    full=(G/method/'injected/full/frame-000000.rgba32f').read_bytes()
    part=(G/method/'injected/partial/frame-000000.rgba32f').read_bytes()
    fi=((590-50)*1920+(1100-100))*16; pi=((590-500)*200+(1100-1000))*16
    fp=full[fi:fi+16]; pp=part[pi:pi+16]
    assert fp==pp and struct.unpack('<4f',fp)==expected[method],method
    assert len(full)==1920*1080*16 and len(part)==200*200*16
    for j in range(200):
        start=((500-50+j)*1920+(1000-100))*16
        assert part[j*3200:(j+1)*3200]==full[start:start+3200]
    for region in ('full','partial'):
        r=json.loads((G/method/'injected'/region/'render-report.json').read_text())
        assert r['provenance']=='geometry_injected' and r['R']==1
        assert r['engine_fixed_bytes']==fixed[method]
        assert r['observed_engine_peak_bytes']<=fixed[method]
        assert r['peak_bytes']>=r['observed_engine_peak_bytes']
for method in ('single','two'):
    r=json.loads((G/method/'real-dis/full/render-report.json').read_text())
    assert r['provenance']=='real_dis' and len(r['donor_field_hashes'])==(1 if method=='single' else 2)
    assert r['observed_engine_peak_bytes']<=fixed[method]
print('native geometry/full-partial/real-DIS/memory observations PASS')
PY
```

Every render writes `frame-000000.rgba32f` and `render-report.json` containing method, injected/real-DIS provenance, S/T, region origin/size, per-donor field hashes when applicable, actual engine/OpenCV/peak bytes and R=1. Direct/single/two fixed allocations must reconcile to §6.2; full and partial engine allocations remain equal, with CLI host overhead reported separately.

At Target (1100,590), Source-local zero/A/B coordinates are (2000.5,1080.5), (2006.5,1083.5), and (1994.5,1082). Zero and A each average four equal taps. B averages the two horizontal taps. With no color transform, clamp or alpha division, donor 0 at zero gives direct **(-2,.5,3,0)**, donor 0 at A gives single **(2,-.25,1.5,.5)**, and .75 of donor 0 at A plus .25 of donor 1 at B gives two **(1.625,.0625,1,.625)**. Full index 1,037,800 and partial index 18,100 are zero-based RGBA pixel indices. All constants and interpolation weights at these points are binary-exact.

For the blended red channel, rows below select donor 0's footprint, columns select donor 1's footprint. Each entry is `.75*r0 + .25*r1`; only A/B produces 1.625. Thus omitting either field, zeroing both, reusing either field or swapping A/B fails at both indices. A single warp accidentally using B gives red 6, and one using zero gives −2. Regions use absolute coordinates and must agree throughout their overlap. Real-DIS rows exercise regenerated per-donor fields independently and retain actual field and output hashes and measured peaks. The injected-field oracle only applies to the injected outputs.

| donor 0 / donor 1 | zero (16) | A (32) | B (.5) |
|---|---:|---:|---:|
| zero (−2) | 2.5 | 6.5 | −1.375 |
| A (2) | 5.5 | 9.5 | **1.625** |
| B (6) | 8.5 | 12.5 | 4.625 |

### 8.7 Independent EXR pixels → canonical native rows → shared ContentIdentity

**Owners and prerequisites.** T08 implements the generic CLI operation `identity-native --frames FILE --out FILE` in its existing CLI/RawManifest/NativeInput/ContentIdentity surface. T17 alone prepares the EXR verification package, including the decoder script below. T18 and T19 each run it independently with their local reviewed CLI and standalone Python environment. Only these verification rows require Python with NumPy and the official OpenEXR Python binding (File API, version 3.3 or later). Supply the absolute interpreter and exact package root in each brief and seal the script, package versions and hashes. The binding is independent of Nuke, the plug-in, FFmpeg and the product's OpenCV build. Record a missing decoder environment against the corresponding verification row. Reference for the actual read/write API, separate channels and window indexing: [OpenEXR Python module](https://openexr.com/en/latest/python.html).

1. T17's ordinary Nuke Read/Write setup writes a single-part, single-view-per-file ZIP scanline EXR, all present RGB or RGBA channels as FLOAT, unit sampling, full resolution, raw/data transfer with identical explicit Read settings on both hosts. Use RGB-only output for an absent alpha. Use a normalized, zero-origin display window for the canonical movie package. Save the actual Read/Write script, working space, raw/color/premult settings and input frame mapping. The independent geometry fixture in §8.6 retains offset origins. Disallow half, lossy compression, automatic alpha insertion, proxy/read transformations, or unverified window mappings in the canonical package.
2. Write `package.json` in `work/ma-r6/offline/canonical/`. It contains ordered `frames` entries (target first, then source, ascending actual timeline frame and UTF-8 view within frame). Each is `{"exr":"<literal package-relative file>", "meta":{...}}`. Each meta carries role, frame, range [first,last] inclusive, time, time_origin, fps, par (each a reduced numerator/positive-denominator integer pair; time and time_origin in seconds, fps in frames/second), view (actual host name), proxy (two rational scale pairs, both [1,1]), format [x,y,w,h], bbox [l,b,r,t] half-open in absolute host coordinates, channels (ordered names R,G,B[,A]). Capture times/ranges/PAR/view/proxy from the ordinary host setup and its time mapping, including independent Source timing. Record actual observed working space separately. File names never supply a default for missing context. Check one complete record per expected role/frame/view and window/channel agreement with the actual returned Read. The canonical package's display and data windows must be recorded even when equal.
3. For EXR display [L,U]..[R,V] inclusive (top-down Y) and host format [x,y,w,h], absolute EXR sample (i,j) maps to host (x+i−L,y+V−j). For data [l,u]..[r,v] the half-open host bbox is [x+l−L,y+V−v,x+r−L+1,y+V−u+1]. The script requires the canonical data window to fit inside the display window. Output rows run bottom-to-top in host coordinates, columns left-to-right. Float bit patterns are copied by channel with no color or premultiplication operation. Covered RGB lacking A carries an explicit absent-channel marker: native RGBA storage uses +0 in the unused A lane and ContentIdentity omits that lane for absent A. Outside bbox, present channels contribute +0. Ordinary returned-Iop capture applies the same channel-presence rule.
4. The T08 `identity-native` input is UTF-8 JSON with `version:1` and ordered `frames` entries containing that same complete `meta` and a relative `raw` filename resolved against the descriptor directory. Each file holds full-format little-endian interleaved RGBA32F in the above order, exactly 16×w×h bytes. Refuse missing/duplicate frame/view, incompatible geometry/flags, malformed ranges/rationals, unsafe or truncated paths, and incorrect lengths. Read rows with NativeInput, feed the same canonical metadata and actual bytes to ContentIdentity, and emit `{"version":1,"frames":[{"meta":...,"sha256":...},...],"sequences":{"target":...,"source":...}}`. Use the same versioned field order, fixed integer widths/little-endian encoding, length-prefixed UTF-8 names, presence mask and role/frame/view ordering in ordinary capture, publication, native import and this command. Hash each sequence over its ordered frame identities with role/count framing. Never use JSON formatting, paths, EXR file hashes or a supplied digest as input pixel identity. Reject missing metadata or partial digests on error/cancel.
5. Freeze a changed control using the *second* Source frame in timeline order (first view, away from the node's current frame). Create a separate sibling EXR with one covered R sample changed. No other sample or context changes. Record the row index in `package.json` as `control_index` and the relative control path as `changed_exr`. T17 creates it from the named original with the same standalone interpreter, using `with OpenEXR.File(str(original), separate_channels=True) as f:`, assigning `red=f.channels()["R"].pixels`, `red[0,0]=0.5 if red[0,0]==0 else 0.0`, and `f.write(str(changed))`. The two paths must differ. Package the full baseline sequence, single replacement frame, metadata and explicit mapping for reading that replacement on each host. Reconcile decoded raw bytes: exactly one 4-byte R word differs at the top-left data-window pixel, all other words and canonical metadata agree. Only that Source frame digest and the Source sequence digest may change; both must change. The Target sequence and every other frame digest must match exactly.
6. T17 places this verification-only script at `canonical/decode_identity.py`. Use a fresh writable output directory per invocation; the read-only package is a separate argument. All input paths are explicit. Account for decoded channels, one assembled frame, control-comparison scratch and the mapped baseline frame. Peak memory is bounded by frame dimensions independently of clip length. Admit scratch disk on each host for both output sets at 16 bytes per full-format pixel, plus descriptors/reports. Record those offline allocations separately from §6 production render peaks.

```python
import argparse
import json
import subprocess
from pathlib import Path
import numpy as np
import OpenEXR

parser = argparse.ArgumentParser()
for name in ("package", "out", "cli"):
    parser.add_argument("--" + name, required=True, type=Path)
args = parser.parse_args()
package = args.package.resolve(strict=True)
spec = json.loads((package / "package.json").read_text(encoding="utf-8"))
control = spec["control_index"]
assert spec["frames"][control]["meta"]["role"] == "source"
out = args.out.resolve()
out.mkdir(parents=True, exist_ok=False)
reports = []
for variant in ("base", "changed"):
    dest = out / variant
    dest.mkdir()
    records = []
    for index, entry in enumerate(spec["frames"]):
        m = entry["meta"]
        edited = variant == "changed" and index == control
        name = spec["changed_exr"] if edited else entry["exr"]
        path = package / name
        assert not Path(name).is_absolute() and ".." not in Path(name).parts
        with OpenEXR.File(str(path), separate_channels=True) as f:
            h, c = f.header(), f.channels()
            assert len(f.parts) == 1 and h["type"] == OpenEXR.scanlineimage
            assert h["compression"] == OpenEXR.ZIP_COMPRESSION
            (L,U),(R,V) = (tuple(map(int, pt)) for pt in h["displayWindow"])
            (l,u),(r,v) = (tuple(map(int, pt)) for pt in h["dataWindow"])
            x,y,w,height = m["format"]
            assert (x,y,L,U)==(0,0,0,0) and (R-L+1,V-U+1)==(w,height)
            assert L<=l<=r<=R and U<=u<=v<=V
            assert h["pixelAspectRatio"] == np.float32(m["par"][0]/m["par"][1])
            assert m["bbox"] == [x+l-L,y+V-v,x+r-L+1,y+V-u+1]
            assert m["channels"] in (list("RGB"),list("RGBA"))
            assert set(c)==set(m["channels"])
            pixels = np.zeros((height,w,4),dtype="<f4")
            for k,channel in enumerate(m["channels"]):
                plane = c[channel].pixels
                assert plane.dtype==np.dtype("float32") and plane.shape==(v-u+1,r-l+1)
                assert c[channel].xSampling==1 and c[channel].ySampling==1
                pixels[V-v:V-u+1,l-L:r-L+1,k] = plane[::-1,:]
            raw = dest / f"{index:06d}.rgba32f"
            pixels.tofile(raw)
            if edited:
                original = np.memmap(out/"base"/raw.name,mode="r",dtype="<u4",shape=pixels.shape)
                delta = np.argwhere(original != pixels.view("<u4"))
                assert delta.tolist() == [[V-u,l-L,0]]
                del original
            del pixels
        records.append({"meta":m,"raw":raw.name})
    descriptor = dest/"native-frames.json"
    descriptor.write_text(json.dumps({"version":1,"frames":records}),encoding="utf-8")
    report = dest/"content.json"
    subprocess.run([str(args.cli.resolve(strict=True)),"identity-native","--frames",
                    str(descriptor),"--out",str(report)],check=True)
    data = json.loads(report.read_text(encoding="utf-8"))
    assert [r["meta"] for r in data["frames"]] == [e["meta"] for e in records]
    reports.append(data)
base, changed = reports
assert [i for i,(a,b) in enumerate(zip(base["frames"],changed["frames"]))
        if a["sha256"] != b["sha256"]] == [control]
assert base["sequences"]["target"] == changed["sequences"]["target"]
assert base["sequences"]["source"] != changed["sequences"]["source"]
```

In T17, run from the project root on Mustafar. In T18 repeat with a fresh `mustafar-identity` output. `EXR_PYTHON` is the recorded absolute interpreter path with the qualified modules. On Kamino the brief supplies the absolute Windows checkout, the sealed canonical package directory and interpreter in `MA_PROJECT`, `MA_CANON`, `EXR_PYTHON`. The same script invokes the Windows CLI through an argument list. Verify all transferred package file sizes/SHA-256 (including both EXR variants, script and sidecar) before either host computes its report.

```sh
CANON="$PWD/work/ma-r6/offline/canonical"
"$EXR_PYTHON" "$CANON/decode_identity.py" --package "$CANON" --cli "$PWD/build/ma-cli-linux/bin/shiftloom_motion_align" --out "$PWD/work/ma-r6/offline/reference-identity"
```

```powershell
& $env:EXR_PYTHON (Join-Path $env:MA_CANON "decode_identity.py") --package $env:MA_CANON --cli (Join-Path $env:MA_PROJECT "build/ma-cli-windows/bin/shiftloom_motion_align.exe") --out (Join-Path $env:MA_PROJECT "work/ma-r6/offline/kamino-identity")
```

T17 seals reports, metadata and settings independently of either candidate. T18/T19 use ordinary Read nodes with the same sealed files, context and settings. Compare each actual host-produced MA1E input digest to its local offline result and T17's reference for both variants. An off-current edit during capture rejects publication and preserves the prior record; a fresh complete changed capture publishes only after fresh whole-range MA1L and content validation. The unchanged and same-content rewire controls retain their §7 requirements. T20 checks the two sealed host observations independently. A missing input, metadata discrepancy, transfer transform, unchanged edited digest, digest mismatch or missing fresh MA1L evidence fails the corresponding gate. Container hashes check transport, decoded digests check presented content, and MA1L records local topology and races.

## 9. Numbered execution gates and tasks

Execution follows this order. Independent platform rows may continue after another row's FAIL/BLOCKED to preserve useful evidence, but no blocked task is checked DONE and T27 retains every incomplete item. Any code/threshold change after T17 invalidates its blind freeze and downstream evidence, requiring new exact-diff review and a new T17 freeze; repair verification is a new observation, not reproduction of an evidenced failure.

### Gate A — ordered SDK signoff, independent findings and dispatch record

1. **Solution review, T01–T03.** Carry the signed SDK operations, the prior independent reviews, and this single Astra correction.
2. **Implementation routing, T04.** Bind the exact plan and the user's implementation directive to the briefs.
3. **Implementation and build qualification, T05–T09.** Start the dependency rows and progress each available platform through its actual prerequisites.
4. **Solution/code review and calibration, T10–T11.** Inspect the pre-calibration implementation, then produce the blind aggregate.
5. **Implementation, T12–T15.** Wire production consumers and build each host package.
6. **Independent exact-diff review, T16.** Bind the actual binaries and complete diff.
7. **Verification/integration, T17–T27.** Freeze offline evidence, exercise real hosts, compare real renders, integrate and record the user's pixel decision and independent final verdict.

- [ ] T03: Bind the independent R5 findings to the final Astra handoff.
  - **Owner / sole verification owner:** Astra High, Planner, for delivery and traceability. The independent R5 reviewer owns its historical verdict.
  - **Exact scope and inputs:** §0 R5 plan/review hashes, its two retained closures and three remaining findings, the existing SDK signoffs and the user's single-pass instruction.
  - **Actions:** [ ] Match the two inputs. [ ] Deliver this single R6 document with the T08/T12 dependency, §8.6 oracle and §8.7 independent handoff reflected in the affected tasks.
  - **Evidence / DONE:** Delivered R6 path and SHA with named producers, real consumers, discriminating observations and owners. This task records planner delivery only.
  - **FAIL/stop:** A mismatched source or missing deliverable blocks dispatch against that packet. Historical R5 REVISE remains on record.
  - **Next gate:** T04, without a new plan-review cycle.

- [ ] T04: Record implementation authority and distribute resource-bounded briefs.
  - **Owner / sole verification owner:** Orchestrator for the dispatch record.
  - **Exact scope and inputs:** User's quoted direction, the final R6 hash, §3 controls, §9 first dispatch and per-row resource list, §12 inline rules.
  - **Actions:** [ ] Record directive and R6 hash together. [ ] Route only M1; record resource owners and availability for each applicable gate, including independent blind Custodian and held-out owners. [ ] Leave D4-P OPEN.
  - **Evidence / DONE:** Revision-specific routing record and bounded briefs for available rows. Unavailable later resources stay with their owning gate.
  - **FAIL/stop:** Dispatch outside M1, conflicting hash, or missing required testing instructions stops the affected dispatch. No runtime, pixel or release approval follows from this administrative record.
  - **Next gate:** T05 Linux and T07 Windows are independent by platform. T06 follows Linux T05. T08 consumes each available row's install.

### Gate B — dependencies, probes, and first build definition

**First dispatch and first commands.** Supply the exact §0 plan/review hashes, this plan's delivered hash, the build-policy and reuse attachment hashes, §8.1 ownership, each row's checklist/DONE/FAIL and the following resources in the brief. Use the existing shared master checkout; each writer stages/commits only its listed file(s) using path-limited commits. No worktrees, simultaneous edits to common files, checkout-wide formatting, push or publication. Supply all binding project rules; paste §12 in full into every testing/verification prompt. Limit each wait/poll to 15 seconds. The root routes evidence only. Code reviewers remain independent; diagnosis uses existing evidence without crash reproduction. No tests during implementation.

| First independent unit | Brief inputs and exact owned source | First commands and handoff |
|---|---|---|
| T05 on Linux | `plugins/motion_alignment/cmake/OpenCV-4.12.0-linux.cmake`, read-only source tree, explicit archive path, expected archive SHA-256 and tag commit, their provenance, explicit compiler path `NUKE_CXX` (recorded inventory GCC 16.2.1, subject to T06 and live qualification). Write only this policy file and the named Linux build/install/evidence outputs. | From the project root run `sha256sum -- "$OPENCV_ARCHIVE"`, compare to expected, verify tag as below, run `"$NUKE_CXX" --version` and `cmake --version`, then T05 configure/build/install. Pass real prefix/config path, notices, generated flags, libs and logs to reviewer, T06 and T08. |
| T07 on Kamino-3 | `plugins/motion_alignment/cmake/OpenCV-4.12.0-windows.cmake`, same identified archive/tag, Kamino checkout root, vc143 x64 Release, existing CRT. The Windows worker owns only that file and Windows-specific outputs. | From that checkout use `Get-FileHash -Algorithm SHA256 -LiteralPath $env:OPENCV_ARCHIVE`, compare to expected, verify tag, run T07's vswhere and registry commands and `cmake --version`, then its configure/build/install. Pass real static install config path and CRT/toolset evidence to reviewer, T08 and T15. |

Use the bound reuse report's [official OpenCV 4.12.0 release](https://github.com/opencv/opencv/releases/tag/4.12.0). T04 supplies the authorized archive/tag pins or records exactly which is missing. Compare the expected commit to the tag target (`git ls-remote https://github.com/opencv/opencv.git refs/tags/4.12.0 'refs/tags/4.12.0^{}'`, use the peeled entry for an annotated tag). Extract the verified archive into the explicit clean source directory or check the supplied tag checkout's HEAD and clean tracked content. Never compile an unrelated directory merely because it has the right name. Workers can author their bounded dependency policy file from §8.3 while a build input is pending. Wire each file as the initial cache via `-C` in that row's configure command. Actual archive/tag or toolchain failures block qualification on that row. Do not mark an unbuilt dependency DONE.

After each install the owning worker locates OpenCVConfig.cmake strictly under that install prefix, supplies its containing directory as OPENCV_CMAKE_DIR, and reports the exact CLI platform command in T08. Linux T06 needs the installed Linux v1 NDK; Windows T07 and T08 CLI do not. T08's first shared source unit needs neither calibration media nor Nuke to implement, and links only the matching installed dependency on each build row. T09 starts on a qualified T08 CLI row while any unavailable other-platform evidence stays visible. FFmpeg/FFprobe are explicit movie-import inputs, the canonical EXR decoder is verification-only, and held-out custody, Nuke minor hosts, Nuke 17.0/AE SDKs and optional CRT redistribution do not block T05/T07 source work. Missing required M1 resources block their owning evidence row and final DONE. No fallback or resource substitution changes thresholds, arithmetic, paid resources or agreed roles.

- [ ] T05: Build/install the pinned Linux OpenCV dependency.
  - **Owner:** Linux Dependency Implementer.
  - **Verification owner / sole check-off:** Independent Dependency Reviewer.
  - **Exact scope:** Only Linux OpenCV build/install outputs and `cmake/OpenCV-4.12.0-linux.cmake`/dependency evidence.
  - **Inputs/dependencies:** T04; user-supplied official source archive and expected hashes; named `$NUKE_CXX` candidate for qualification.
  - **Actions:**
    - [ ] Verify source/tag hashes and keep source read-only.
    - [ ] Run `cmake -S "$OPENCV_4_12_0_SRC" -B build/opencv-4.12.0-linux -C plugins/motion_alignment/cmake/OpenCV-4.12.0-linux.cmake -DBUILD_LIST=core,imgproc,video -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER="$NUKE_CXX" -DCMAKE_CXX_FLAGS="-fno-fast-math -ffp-contract=off" -DCPU_BASELINE=SSE2 -DCPU_DISPATCH="" -DBUILD_SHARED_LIBS=ON -DCMAKE_INSTALL_RPATH='$ORIGIN' -DWITH_OPENCL=OFF -DWITH_IPP=OFF -DWITH_ITT=OFF -DWITH_TBB=OFF -DWITH_OPENMP=OFF -DWITH_EIGEN=OFF -DWITH_OPENEXR=OFF -DWITH_JPEG=OFF -DWITH_PNG=OFF -DWITH_WEBP=OFF -DWITH_FFMPEG=OFF -DWITH_GSTREAMER=OFF -DWITH_V4L=OFF -DWITH_1394=OFF -DWITH_WIN32UI=OFF -DWITH_GTK=OFF -DBUILD_TESTS=OFF -DBUILD_PERF_TESTS=OFF -DBUILD_EXAMPLES=OFF -DBUILD_APPS=OFF -DBUILD_opencv_apps=OFF -DBUILD_JAVA=OFF -DBUILD_opencv_python3=OFF -DBUILD_opencv_python2=OFF`.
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
  - **Next gate:** Linux NDK qualification supplied to T13/T14. T07 proceeds independently from T04.

- [ ] T07: Build Windows static OpenCV and establish CRT authority.
  - **Owner:** Windows Dependency Implementer on Kamino-3.
  - **Verification owner / sole check-off:** Independent Dependency Reviewer.
  - **Exact scope:** Windows OpenCV build/install, `cmake/OpenCV-4.12.0-windows.cmake`, CRT/toolset evidence; no Nuke launch.
  - **Inputs/dependencies:** T04; same official source/hashes, independent of Linux T05/T06; `C:\Program Files\Nuke17.1v2`; VS2022/CMake inventory.
  - **Actions:**
    - [ ] In PowerShell run `cmake -S "$env:OPENCV_4_12_0_SRC" -B build/opencv-4.12.0-windows -C plugins/motion_alignment/cmake/OpenCV-4.12.0-windows.cmake -DBUILD_WITH_STATIC_CRT=OFF -G "Visual Studio 17 2022" -A x64 -DBUILD_LIST=core,imgproc,video -DCMAKE_CXX_FLAGS="/fp:strict" -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL -DCPU_BASELINE=SSE2 -DCPU_DISPATCH="" -DBUILD_SHARED_LIBS=OFF -DWITH_OPENCL=OFF -DWITH_IPP=OFF -DWITH_ITT=OFF -DWITH_TBB=OFF -DWITH_OPENMP=OFF -DWITH_EIGEN=OFF -DWITH_OPENEXR=OFF -DWITH_JPEG=OFF -DWITH_PNG=OFF -DWITH_WEBP=OFF -DWITH_FFMPEG=OFF -DWITH_GSTREAMER=OFF -DWITH_V4L=OFF -DWITH_1394=OFF -DWITH_WIN32UI=OFF -DWITH_GTK=OFF -DBUILD_TESTS=OFF -DBUILD_PERF_TESTS=OFF -DBUILD_EXAMPLES=OFF -DBUILD_APPS=OFF -DBUILD_opencv_apps=OFF -DBUILD_JAVA=OFF -DBUILD_opencv_python3=OFF -DBUILD_opencv_python2=OFF`, then `cmake --build build/opencv-4.12.0-windows --config Release --parallel 2` and `cmake --install build/opencv-4.12.0-windows --config Release --prefix "$PWD/build/opencv-4.12.0-install-windows"`.
    - [ ] Capture `vswhere` toolset record, full `.vcxproj` effective flags, configure summary, CPU definitions, static library hashes, and notices.
    - [ ] Run `Get-ItemProperty -Path 'HKLM:\SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64' -Name Version` and `& "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -format json`; record CRT/toolset authority and never infer binding from DLL names.
    - [ ] Record actual install `OpenCVConfig.cmake` path and static link-input list for T15.
  - **Evidence:** Kamino build logs, manifest inputs, registry/vswhere output, static libraries and notices.
  - **DONE:** Reproducible Windows static dependency and authoritative CRT/toolset prerequisites exist.
  - **FAIL/stop:** Missing toolset/CRT authority, `/MT`, fast FP, dispatch, or build failure leaves Windows BLOCKED. App-local CRT redistribution requires separate user handling.
  - **Next gate:** T08.

- [ ] T08: Create the minimal buildable CLI, raw/float manifests, and import producers.
  - **Owner:** Build/CLI Implementer.
  - **Verification owner / sole check-off:** Independent Build Reviewer.
  - **Exact scope:** All paths relative to plugins/motion_alignment: CMakeLists.txt, cmake/Dependencies.cmake, engine/{Proxy,NativeInput,ContentIdentity}.{h,cpp}, cli/RawManifest.{h,cpp}, cli/raw-manifest.schema.json and cli/MotionAlignCli.cpp. Initial CLI commands: import, import-float, identity-native (§8.7).
  - **Inputs/dependencies:** T05 Linux install or T07 Windows install for its respective CLI build; T06 qualifies Linux NDK linkage and T18 runtime, neither is an input to an import-only CLI build. A single Build/CLI Implementer owns the common files in the shared checkout.
  - **Actions:**
    - [ ] Define `SHIFTLOOM_MA_BUILD_CLI`, `SHIFTLOOM_MA_BUILD_NUKE=OFF` default, strict engine FP policy, and exact executable output paths from §8.2.
    - [ ] Implement §4's shared streaming float proxy conversion, versioned raw-manifest read/write/hashing, native full-format RGBA32F storage, bounded `NativeInput` frame/region reads, and `ContentIdentity` before any importer uses it.
    - [ ] During ordinary import, close and reopen stored native frames and compute the final per-frame and sequence digests through NativeInput's bounded absolute-region row reads; compare against the input-stream digest before publishing the raw manifest. Read each covered row in ordered chunks (at most 1024 pixels); validate offsets, bounds and file length with checked wide arithmetic. Truncation, digest mismatch, cancellation or incomplete output fails atomically and preserves any previous complete manifest. identity-native uses the same reader and ContentIdentity directly on the §8.7 descriptor. Neither command calls a reconstruction API.
    - [ ] Implement label-free `import`: FFmpeg decodes native RGBA with `-map 0:v:0 -an -pix_fmt rgba -fps_mode passthrough -f rawvideo`; `Proxy.cpp` converts to float and area-resamples to Q/F, writing RGBA32F, pre-quantization Yf32 and final Y8 planes. Record FFprobe frame timestamps/fps using the explicitly supplied `$FFPROBE_BIN`; no labels or filesystem discovery.
    - [ ] Implement generic `import-float` for existing little-endian RGBA32F input with independent Target/Source dimensions, frame counts, origins, PAR and timing, using §8.5/§8.6's exact arguments; do not derive real float fixtures from FFmpeg's 8-bit stream or generate expected test answers.
    - [ ] Configure Linux with `cmake -S plugins/motion_alignment -B build/ma-cli-linux -DSHIFTLOOM_MA_BUILD_CLI=ON -DSHIFTLOOM_MA_BUILD_NUKE=OFF -DOpenCV_DIR="$OPENCV_CMAKE_DIR" -DCMAKE_CXX_COMPILER="$NUKE_CXX" -DCMAKE_CXX_FLAGS="-fno-fast-math -ffp-contract=off" -DCMAKE_BUILD_TYPE=Release`, then `cmake --build build/ma-cli-linux --target shiftloom_motion_align -j2`.
    - [ ] Configure Windows with `cmake -S plugins/motion_alignment -B build/ma-cli-windows -G "Visual Studio 17 2022" -A x64 -DSHIFTLOOM_MA_BUILD_CLI=ON -DSHIFTLOOM_MA_BUILD_NUKE=OFF -DOpenCV_STATIC=ON -DOpenCV_DIR="$env:OPENCV_CMAKE_DIR" -DCMAKE_CXX_FLAGS="/fp:strict" -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL`, then `cmake --build build/ma-cli-windows --config Release --target shiftloom_motion_align`.
    - [ ] Record each actual install-derived OpenCV_DIR rather than assuming the Linux layout on Windows.
  - **Evidence:** Exact commits/files, clean build logs, executable paths/hashes, schema and sample producer help text.
  - **DONE:** Both available CLI rows compile/link from a clean checkout; movie/raw-float imports publish hashed native storage only after reader/stream agreement. The reviewer inspects the actual importer→NativeInput→ContentIdentity calls, independent identity-native mode, bounded offsets, errors and cancellation, and the linked target's import-only source list. Record actual import/reader behavior with §12-compliant independent verification on explicit label-free non-calibration input; T17 owns the post-implementation oracle. Real render linkage is T12 and measured full/partial behavior is T17. A failed row remains BLOCKED but the successful row's evidence is retained.
  - **FAIL/stop:** Missing root build ownership, source-tree OpenCV consumption, unresolved target/path, or introduced compile/link error prevents dependent calibration on the affected row.
  - **Next gate:** T09.

**T08 evidence handoff (after implementation).** An independent offline verification worker, briefed with §12 inline, uses only disposable import data. The Build Reviewer inspects that worker's artifacts and the exact implementation. Run the following argument vectors from the project root using the recorded absolute Python, FFmpeg, FFprobe, and T08 CLI. Bash assignments below are for Linux; on Windows the worker can launch identical argument vectors with Python `subprocess.run([...], check=True)` and the T08 Windows executable. Both importers write `native-frames.json` beside their manifest and a `content.json` report in the §8.7 format from the acquisition stream. Publication requires agreement with the bounded reader. Record actual filenames/lengths and compare the two reports in each directory; digest and metadata agree frame-for-frame. The raw fixture places a distinct final pixel past the first 1024-pixel row chunk.

```sh
D="$PWD/work/ma-r6/import-admission"
"$MA_PYTHON" -c 'from pathlib import Path; import sys,struct; d=Path(sys.argv[1]); d.mkdir(parents=True,exist_ok=False); n=1026*16; (d/"frame.rgba32f").write_bytes(struct.pack("<4f",.25,.5,.75,1.)*(n-1)+struct.pack("<4f",-2.,.5,3.,0.)); (d/"frame.rgba8").write_bytes(bytes((64,128,192,255))*n)' "$D"
"$FFMPEG_BIN" -n -f rawvideo -pixel_format rgba -video_size 1026x16 -framerate 25 -i "$D/frame.rgba8" -frames:v 1 -c:v rawvideo -pix_fmt rgba -f nut "$D/import.nut"
"$MA_CLI" import --ffmpeg "$FFMPEG_BIN" --ffprobe "$FFPROBE_BIN" --target "$D/import.nut" --source "$D/import.nut" --out-dir "$D/movie" --manifest "$D/movie/raw-manifest.json"
"$MA_CLI" import-float --target-raw "$D/frame.rgba32f" --source-raw "$D/frame.rgba32f" --target-width 1026 --target-height 16 --target-frames 1 --source-width 1026 --source-height 16 --source-frames 1 --target-origin 0 0 --source-origin 0 0 --target-par 1 1 --source-par 1 1 --fps 25 1 --time-origin 0 --out-dir "$D/float" --manifest "$D/float/raw-manifest.json"
for mode in movie float; do
  "$MA_CLI" identity-native --frames "$D/$mode/native-frames.json" --out "$D/$mode/reopened.json"
  "$MA_PYTHON" -c 'import json,sys; from pathlib import Path; d=Path(sys.argv[1]); assert json.loads((d/"reopened.json").read_bytes())==json.loads((d/"content.json").read_bytes())' "$D/$mode"
done
```

Record aggregate NativeInput evidence for the two 1026×16 frames per import: each full-width row is read at x=0 for 1024 pixels and at x=1024 for two, and each reopen digest matches. Any missing final chunk, wrong offset, digest discrepancy, unqualified build or absent import evidence is a named incomplete T08 row. Retain the float manifest and native storage for the production caller check at T12. This evidence needs no DIS, reconstruction, thresholds, Nuke, EXR decoder or blind calibration clips.

### Gate C — threshold-free engine, blind calibration, and threshold integration

- [ ] T09: Implement blind analysis, candidate reconstruction, residuals, persistence, and P-1 producer.
  - **Owner:** Engine Implementer.
  - **Verification owner / sole check-off:** Independent Engine Reviewer at T10.
  - **Exact scope:** engine/MotionAlignment.h, Analysis.cpp, Reconstruction.cpp, Persistence.cpp, Cache.h, Calibration.cpp, Decision.h (all engine files under engine/), cli/MotionAlignCli.cpp, cli/controlled-decision.schema.json and CMakeLists.txt source registration in §8.1; no Nuke adapter/package edits and no final residual thresholds.
  - **Inputs/dependencies:** T08 CLI target, bound engine/host/memory/blind protocols, and frozen §5.1 formulas.
  - **Actions:**
    - [ ] Implement all-pairs/two-sample analysis, anchors/intervals/fine checks, exposure and shot correspondence.
    - [ ] Implement direct/one-DIS/two-independent-DIS candidate reconstruction and §5.1 provisional ordering before thresholds.
    - [ ] Implement §4.2's absolute pixel-center mapping, unequal-size native Source/Target buffers and conversion transients, full/partial invariance, and §6.2's per-case allocation counters.
    - [ ] Implement §5.1's per-option spatial and temporal residuals with frozen provisional previous/next neighbors, both edges where present, cut boundaries and one-frame `not_applicable`; only the provisional winner enters the B3 sample population.
    - [ ] Implement MA1, two-generation cache/admission, instrumentation, cancellation, and exact MA1E/MA1P/MA1L portable-versus-host-local separation from §11.
    - [ ] Reuse T08's `ContentIdentity` for analysis/native-manifest identity and declare `Decision.h`'s shared `finalizeSequence`/`renderDecision` interface.
    - [ ] Implement aggregate-only `Calibration.cpp` and the literal `calibrate` command before any T10 review/T11 execution; add the generic controlled-decision schema without test cases.
    - [ ] Add bounded diagnostic-only `dump-proxy` emitting Yf/Y8 at Q/F with shapes/frame identities. Existing rendered outputs/residual CSVs cannot reproduce these buffers and are not substitutes.
    - [ ] Build `shiftloom_motion_align` with T08 commands; write no tests.
  - **Evidence:** Exact commit, clean builds, raw artifact schemas, instrumentation definitions, no-threshold statement.
  - **DONE:** The buildable CLI can produce complete per-option candidates/residuals, native-render inputs, content digests, MA1 diagnostics, P-1 buffers and a deterministic aggregate calibration bundle without preexisting calibration constants; `Decision.h` is available for independent inspection.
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
    - [ ] Confirm T09 exposes the single reconstruction/residual functions that T12 final decisions must call, with no alternate calibration implementation.
    - [ ] Independently evaluate §4.3 coordinates, §5.1 per-option frozen-neighbor residuals and §6.2 byte formulas.
    - [ ] Inspect the actual aggregate `calibrate` implementation/arguments and `Decision.h` caller contract before T11; confirm no final-selection logic is CLI-only.
    - [ ] Record `docs/reviews/motion-alignment-precalibration-r6.md` with exact commit hashes.
  - **Evidence:** Source/build review verdict; no media verdict.
  - **DONE:** No calibration-blocking source/build finding remains.
  - **FAIL/stop:** Any finding returns for separate bounded repair and new review before T11.
  - **Next gate:** T11.

- [ ] T11: Produce blind candidates/residuals and freeze the two B3 thresholds.
  - **Owner:** Blind Calibration Worker, not a Researcher or implementer.
  - **Verification owner / sole check-off:** Blind Calibration Reviewer who has no sealed-report exposure.
  - **Exact scope:** Only the blind protocol's Target `/mnt/Dagobah/Projects/Retime/DUREX 01 1-35__G1.mov` and Source `/mnt/Projects/Retime/openart-cgt-20261209233023-m4zub_1796830627691_83ccacac.mp4`; isolated `work/ma-r6/calibration/`.
  - **Inputs/dependencies:** T10-passed binary, §5 formula, full §12 inline prompt rules, recorded `$FFMPEG_BIN` and `$FFPROBE_BIN`; no prior artifacts/reports.
  - **Actions:**
    - [ ] Execute §8.5's literal `import` command with both `--ffmpeg "$FFMPEG_BIN"` and `--ffprobe "$FFPROBE_BIN"`, producing `calibration/input/raw-manifest.json` and `environment.json`.
    - [ ] Execute §8.5's exact `candidates` command, then `residuals` with the resulting `candidates.ma1`/frame directory, then `calibrate` with only `provisional-residuals.csv` and `environment.json`.
    - [ ] Reconcile 532,611 initial comparisons and 747 provisional outputs/residuals; hash every artifact on creation.
    - [ ] Apply §5.2 exactly; publish only aggregate calibration bundle and environment/tool provenance.
    - [ ] Repeat calibration determinism check without exposing per-index residuals.
  - **Evidence:** `docs/verification/motion-alignment-b3-r6.md`, aggregate bundle hash, sealed-input manifests and counters.
  - **DONE:** Both thresholds reproduce byte-identically from the same blind aggregate artifacts and match §5.2, with 747 spatial values and an exactly reconciled temporal applicable/not_applicable count.
  - **FAIL/stop:** Any report/contact-sheet/manual output/per-index inspection, missing frame/pair, non-finite residual, changed formula, or count target leaves B3 BLOCKED.
  - **Next gate:** T12.

- [ ] T12: Integrate frozen thresholds and perform the final displayed-sequence recheck.
  - **Owner:** Engine Implementer.
  - **Verification owner / sole check-off:** Independent Engine Reviewer.
  - **Exact scope:** `engine/CalibratedThresholds.h`, `engine/Decision.cpp`, `CMakeLists.txt` source registration and `cli/MotionAlignCli.cpp` analyze/render/audit wiring to the shared engine operations; no candidate-formula change.
  - **Inputs/dependencies:** T11 frozen bundle and T10-passed implementation.
  - **Actions:**
    - [ ] Copy exactly two numeric thresholds with bundle hash/provenance.
    - [ ] Apply §5.2 final option order and accepted-direct recheck using existing reconstruction/residual functions.
    - [ ] Implement `Decision.cpp::finalizeSequence` as the single shared final-selection/display-check operation using each option's own residual, then exactly one §5.4 final displayed-neighbor pass.
    - [ ] Persist independent candidate_method/fallback_reason/needs_review/display_check fields; implement one-frame `not_applicable` and fixed-output display failure without promotion, reason erasure, reselection or iteration.
    - [ ] Wire CLI `analyze` to `finalizeSequence`, `render` to shared `renderDecision`/`NativeInput`, and `audit` to the persisted independent fields and per-option/provisional/final evidence; implement §8.6 controlled/injected/real-DIS/region arguments.
    - [ ] Build both available CLI rows with T08 commands and record binary/source hashes.
    - [ ] Write no tests and make no threshold/algorithm adjustment.
  - **Evidence:** Exact diff, bundle provenance, build logs.
  - **DONE:** Independent exact-diff, normal CLI link/build and the post-build observation below trace the first production render caller cli/MotionAlignCli.cpp → renderDecision → NativeFrameSource backed by NativeInput → stored native donor regions, including absolute partial-region arguments. T17 records actual outputs from that caller. CLI analyze calls finalizeSequence, audit reads the persisted result, every frame persists composable decision/display fields, and `Decision.h`/`renderDecision` are ready for T13's real adapter calls.
  - **FAIL/stop:** Any changed formula, extra threshold, candidate rewrite, or build error stops integration.
  - **Next gate:** T13.

**First production render observation, T12.** After the implementation builds, an independent §12-briefed offline worker uses the unchanged T08 float manifest. Issue the production controlled-direct command below in a fresh evidence directory. `D` is the T08 directory above. The single-pixel ROI is the last native Source pixel at absolute (1025,15). Its expected 16 bytes are the input file's last 16 bytes. The Independent Engine Reviewer binds output/report hashes, build hash and the real NativeInput call path to this task. A missing caller, unresolved render link, proxy sample or differing output fails T12. T17 still owns the full/partial, displacement, peak and real-DIS gates.

```sh
"$MA_PYTHON" -c 'import json,sys; from pathlib import Path; p=Path(sys.argv[1]); p.write_text(json.dumps(dict(version=1,target_frame=0,candidate_method="direct",fallback_reason="none",needs_review=False,donors=[0],u=0)))' "$D/direct.json"
"$MA_CLI" render --manifest "$D/float/raw-manifest.json" --controlled-decision "$D/direct.json" --region 1025 15 1 1 --out-dir "$D/first-render"
"$MA_PYTHON" -c 'from pathlib import Path; import sys; p=Path(sys.argv[1]); assert (p/"first-render/frame-000000.rgba32f").read_bytes()==(p/"frame.rgba32f").read_bytes()[-16:]' "$D"
```

### Gate D — native adapter and separately bounded packages

- [ ] T13: Implement the Nuke 17.1 adapter and complete frame-local controls.
  - **Owner:** Nuke Adapter Implementer.
  - **Verification owner / sole check-off:** Independent NDK Reviewer before package integration.
  - **Exact scope:** `cmake/Nuke.cmake`, `nuke/MotionAlignNuke.cpp`, `nuke/Plugin.cpp`, and root conditional Nuke target wiring only.
  - **Inputs/dependencies:** T12, T01/T02 SDK mechanisms, §3 implementation scope, §7 identity/race contract.
  - **Actions:**
    - [ ] Implement Target 0/Source 1, flattened donors, current-Target warp regeneration, requests, channels, view/proxy/bbox/PAR/origin and partial regions.
    - [ ] Reuse §4.2's absolute Target→common→native-Source mapping for direct/one/two-warp full and partial rendering, with §6.2 native-area/transient accounting.
    - [ ] Implement documented Analyze/Abort/Executable acquisition, whole-range capture/revalidation, publication tokens, and immutable previous-state preservation.
    - [ ] Invoke the same `Decision.cpp::finalizeSequence` and `renderDecision` entry points as the CLI before whole-range publication/render; progress includes acquisition, solve, final-recheck and fresh identity-validation phases.
    - [ ] Invoke `ContentIdentity` while reading actual returned-Iop rows for every frame/view, reconcile offline manifest digests when supplied for verification, and preserve the signed fresh MA1L+digest publication revalidation without requiring an external manifest for normal use.
    - [ ] Implement all §3 controls with the signed T02 key operations, independent `slip_epoch`/`reviewed_epoch`, single reviewed authority and Target viewer comparison only; no shared epoch companion.
    - [ ] Build Linux with `cmake -S plugins/motion_alignment -B build/ma-n171-linux -DSHIFTLOOM_MA_BUILD_CLI=ON -DSHIFTLOOM_MA_BUILD_NUKE=ON -DNuke_DIR=/opt/Nuke17.1v1/cmake -DOpenCV_DIR="$OPENCV_CMAKE_DIR" -DCMAKE_CXX_COMPILER="$NUKE_CXX" -DCMAKE_CXX_FLAGS="-fno-fast-math -ffp-contract=off" -DCMAKE_BUILD_TYPE=Release && cmake --build build/ma-n171-linux --target ShiftloomMotionAlignNuke17_1 shiftloom_motion_align -j2`.
    - [ ] Build Windows in PowerShell with `cmake -S plugins/motion_alignment -B build/ma-n171-win -G "Visual Studio 17 2022" -A x64 -DSHIFTLOOM_MA_BUILD_CLI=ON -DSHIFTLOOM_MA_BUILD_NUKE=ON -DNuke_DIR="C:/Program Files/Nuke17.1v2/cmake" -DOpenCV_STATIC=ON -DOpenCV_DIR="$env:OPENCV_CMAKE_DIR" -DCMAKE_CXX_FLAGS="/fp:strict" -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL && cmake --build build/ma-n171-win --config Release --target ShiftloomMotionAlignNuke17_1 shiftloom_motion_align`.
    - [ ] Record actual full configure/build commands and target paths; do not launch hosts or write tests.
  - **Evidence:** Exact commit, both build logs or named row blocker, NDK source review.
  - **DONE:** Both available adapter builds compile/link; Nuke Analyze/render call shared finalization/renderDecision and ordinary capture produces canonical content digests, while every control has a real handler. An unavailable row stays INCOMPLETE without erasing the other row.
  - **FAIL/stop:** Speculative API, stub control, wrong upstream op, Target output, missing whole-range validation, or introduced build error blocks packaging for that row.
  - **Next gate:** T14.

- [ ] T14: Build and hash the complete Linux Nuke package.
  - **Owner:** Linux Package Implementer.
  - **Verification owner / sole check-off:** Independent Package Reviewer at T16.
  - **Exact scope:** Linux target, export map/package-layout definition, private libraries, notices, and only Linux's external dependency/package manifests under `build/ma-package-linux/ShiftloomMotionAlign/`.
  - **Inputs/dependencies:** T13 Linux build, T05/T06 evidence.
  - **Actions:**
    - [ ] Clean-build `ShiftloomMotionAlignNuke17_1` and install plug-in/private OpenCV/notices into the exact package directory.
    - [ ] Audit `nm -D --defined-only`, `nm -D --undefined-only`, `readelf -d`, and `ldd`; record RUNPATH and all static observations.
    - [ ] Hash every payload per §8.4; record the pre-existing Linux `definition_commit` and write only Linux's two external manifests. Put final manifest/archive hashes in T16's separate review evidence, never inside those artifacts.
    - [ ] Leave loaded absolute-path evidence explicitly pending T18.
  - **Evidence:** Package tree/archive hashes, manifests, export/dependency logs and build output.
  - **DONE:** Complete Linux package builds and passes static package inspection with no missing payload hash/notice.
  - **FAIL/stop:** Missing RUNPATH/private payload/hash/notice or unexpected export blocks Linux host promotion; static `ldd` is not called runtime proof.
  - **Next gate:** T15.

- [ ] T15: Build and hash the complete Windows Nuke package.
  - **Owner:** Windows Package Implementer on Kamino-3.
  - **Verification owner / sole check-off:** Independent Package Reviewer at T16.
  - **Exact scope:** Windows target, `.def`/package-layout definition, static OpenCV link inputs, notices, and only Windows's external dependency/package manifests under `build/ma-package-windows/ShiftloomMotionAlign/`.
  - **Inputs/dependencies:** T13 Windows build and T07 evidence; independent of Linux runtime results.
  - **Actions:**
    - [ ] Clean-build/install the plug-in and notices with static OpenCV and `/MD`.
    - [ ] Record `dumpbin /exports`, `dumpbin /dependents`, exact static link inputs, and CRT prerequisites.
    - [ ] Hash every payload per §8.4; record the pre-existing Windows `definition_commit` and write only Windows's two external manifests. Include no OpenCV DLL, self-reference, Linux overwrite or unapproved CRT installer/global mutation.
    - [ ] Leave actual loaded CRT paths pending T19.
  - **Evidence:** Package/archive hashes, manifests, export/dependency/build logs.
  - **DONE:** Complete Windows package builds and passes static package inspection with authoritative CRT prerequisites.
  - **FAIL/stop:** OpenCV DLL dependency, `/MT`, missing CRT authority/payload hash/notice, or unexpected export blocks Windows promotion.
  - **Next gate:** T16.

- [ ] T16: Independently review the exact complete M1 diff and both packages.
  - **Owner:** Independent Final Diff Reviewer, never an M1 implementer.
  - **Verification owner / sole check-off:** Independent Final Diff Reviewer.
  - **Exact scope:** Every T05–T15 source/build/package file and exact commits, including manifests, notices, export maps, `.def`, schemas, and P-1 producer.
  - **Inputs/dependencies:** T14/T15 distinct external manifests and all prior review findings; final artifact hashes are not embedded in those manifests.
  - **Actions:**
    - [ ] Review the full diff and effective compiler/dependency flags against build policy.
    - [ ] Reconcile every package payload hash, notice, export and dependency observation; verify each `definition_commit` pre-exists artifact generation and record final manifest/archive hashes externally.
    - [ ] Recheck all seven findings, memory arithmetic, SDK binding, blind isolation, controls, and open D4-P handling.
    - [ ] Write `docs/reviews/motion-alignment-m1-r6-final-diff-review.md` with exact commit/package hashes.
  - **Evidence:** Exact-diff REVIEW verdict, separate from runtime verification.
  - **DONE:** No source/package/build acceptance-blocking finding remains in the exact reviewed artifacts.
  - **FAIL/stop:** Any omitted file, unreviewed edit, unresolved build/package finding, or invented runtime claim blocks verification promotion.
  - **Next gate:** T17.

### Gate E — offline freeze and independent real-host verification

- [ ] T17: Verify offline behavior, prepare canonical host inputs, and freeze final blind decisions.
  - **Owner:** Offline/Canonical-Input Verification Worker.
  - **Verification owner / sole check-off:** Independent Offline Verification Reviewer.
  - **Exact scope:** T16-passed CLI, calibration media, real RGBA fixtures, §8.7 EXR package/metadata and independent decode utility, `work/ma-r6/{final,offline}`; no sealed report access.
  - **Inputs/dependencies:** T16, T11 thresholds, §5/§6/§11, and full §12 rules in the delegated prompt.
  - **Actions:**
    - [ ] Execute §8.5's literal final analyze/render/audit chain twice and in separate processes; freeze all 747 final decisions, final displayed statuses/residuals and 532,611 comparisons before any sealed evidence.
    - [ ] Produce the dedicated real float fixture with `python -c 'from pathlib import Path; import struct; p=Path("work/ma-r6/offline/float-fixture"); p.mkdir(parents=True,exist_ok=True); n=16*16; (p/"source.rgba32f").write_bytes(struct.pack("<"+str(4*n)+"f", *([-0.25,0.5,1.5,0.5, 2.0,-1.0,0.25,0.0]+[0.25,0.5,0.75,1.0]*(n-2)))); (p/"target.rgba32f").write_bytes(struct.pack("<"+str(4*n)+"f", *([0.25,0.5,0.75,1.0]*n)))'`, then execute §8.5's exact import-float/candidates/residuals/analyze/render/audit chain.
    - [ ] Verify exact MA1E/output determinism, cancellation/old-state retention, Source-only sentinels, transparent/negative/HDR/nonzero-origin fixtures, one-frame `display_check=not_applicable`, per-option frozen-neighbor selection, memory instrumentation, two-donor fields, slip and return-auto.
    - [ ] Exercise unresolved and shot-mismatch fallbacks with display_check pass/fail/not_applicable, plus resolved display failure: candidate_method/fallback_reason and pre-existing review reasons must survive, needs_review must remain correct, and no fallback may be promoted.
    - [ ] Execute §8.6's literal native geometry producer/import/render/consumer commands. Exercise the T12 CLI caller on reopened T08 native storage and verify §8.6’s distinct direct/single/two pixel tuples, rejected field substitutions and full/partial crop equality, independent two-donor fields, real-DIS regeneration separately, and every per-method actual peak against §6.2 with R applied once.
    - [ ] Use ordinary Read/Write nodes on Mustafar v2 with the plug-in unloaded to create §8.7's canonical EXRs and changed-pixel control. Execute its standalone float decoder and identity-native command, compare metadata and changed frame/sequence digests, then seal both variants, capture settings, artifact hashes and digest reports before host verification.
    - [ ] Hash and seal final MA1, exact projection, residual diagnostics, outputs, memory observations, and canonical input manifest.
  - **Evidence:** `docs/verification/motion-alignment-offline-r6.md`, frozen artifact hashes and canonical input package.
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
    - [ ] Run both independent-epoch cases after identity change and reopen: A-epoch slip+reviewed → B-epoch slip only leaves reviewed A inert; reset fixture → B-epoch reviewed only leaves slip A inert. Verify removal, present-zero and F±1 presence/value/cache/pixels in both directions.
    - [ ] Exercise full/partial/out-of-order/concurrent renders, views/proxy/bbox/PAR/origins/channels/hash invalidation and generated-only/HDR/alpha fixtures.
    - [ ] Run §4.3's zero/nonzero displacement feature through direct/one/two-warp full and partial renders; record §6.2 4K/1080p actual peaks and R-scaled concurrency once.
    - [ ] Record actual OpenCV absolute paths from `/proc/<nuke_pid>/maps` and append them to the bound manifest evidence.
    - [ ] Verify ordinary two-input graphs compute canonical digests without an external manifest: an off-current upstream pixel edit rejects the stale candidate; unchanged control publishes; identical content moved/renamed or rewired preserves portable identity and epoch after fresh validation; a different presented-pixel fixture mismatches. Execute §8.7 locally on the sealed EXRs for both variants, compare each frame/sequence digest and metadata to T17 and to this host's actual ordinary Read inputs, and record bounded digest memory/cancel evidence.
    - [ ] Render every Target frame using identical canonical inputs/settings; independently inspect every frame with adjacent-frame playback and record PASS/FAIL/UNRESOLVED.
    - [ ] Seal Linux MA1E/MA1P, environment provenance, per-donor evidence, float EXR/raw outputs, visual observations and measured hashes without sending results to Kamino.
  - **Evidence:** `docs/verification/motion-alignment-mustafar-17.1v2-r6.md` and sealed Linux render/provenance bundle.
  - **DONE:** Every Linux runtime, deterministic, package-binding and per-frame visual-quality gate passes; all required artifacts are sealed.
  - **FAIL/stop:** Any load/render/race/determinism/geometry/visual failure remains a separate FAIL/BLOCKED row; T19 may still gather independent Windows evidence.
  - **Next gate:** T19.

- [ ] T19: Independently verify Nuke 17.1v2 on Kamino-3 Windows.
  - **Owner:** Kamino Verification Worker.
  - **Verification owner / sole check-off:** Independent Windows Host Reviewer.
  - **Exact scope:** Kamino-3 `C:\Program Files\Nuke17.1v2`, exact T15 package/T17 canonical inputs; Linux results remain sealed.
  - **Inputs/dependencies:** T17 PASS, reviewed package/input hashes, full §12 rules inline; no Linux render/MA1 artifacts.
  - **Actions:**
    - [ ] Independently execute T18's complete fresh-node/runtime/control/race/visual matrix on Windows, including both reciprocal independent-epoch cases, reopen/F±1 behavior, §4.3 geometry and §6.2 unequal-size peak checks.
    - [ ] Record actual loaded `vcruntime140.dll`/`msvcp140.dll` absolute paths and static-link/no-OpenCV-DLL evidence.
    - [ ] Independently execute §8.7 on Kamino with its own CLI/decoder and both sealed variants, reconcile all per-frame/sequence digests and metadata with T17 and ordinary local Read inputs, and repeat T18's no-manifest canonical-digest, pixel-edit/unchanged-control, rename/rewire, offline-manifest reconciliation and bounded-cancel checks on Windows.
    - [ ] Render every Target frame with the same canonical inputs and reviewed equivalent settings; preserve deterministic repeat/reopen evidence.
    - [ ] Independently inspect every frame with adjacent-frame playback and record per-host quality before seeing Linux output.
    - [ ] Seal Windows MA1E/MA1P, provenance, fields, outputs, visual observations and hashes.
  - **Evidence:** `docs/verification/motion-alignment-kamino-17.1v2-r6.md` and sealed Windows bundle.
  - **DONE:** Every Windows runtime, CRT/static-package, deterministic and per-frame visual-quality gate passes independently.
  - **FAIL/stop:** Any Windows failure remains separate; D4-P cannot waive donor/repair disagreement or poor visual quality.
  - **Next gate:** T20.

- [ ] T20: Compare sealed v2 artifacts and present real renders for the user's later D4-P decision.
  - **Owner:** Cross-Platform Evidence Integrator.
  - **Verification owner / sole check-off:** Independent Parity Reviewer.
  - **Exact scope:** Only sealed T17–T19 artifacts and the bound parity protocol as amended by §11; no regeneration or retuning.
  - **Inputs/dependencies:** Both primary bundles, matching input/package provenance, and each host's recorded outcome; a per-host visual/runtime FAIL is preserved and does not erase the renders needed for comparison.
  - **Actions:**
    - [ ] Verify identical EXR file hashes and settings/config manifests, both independent decoded-pixel reports (including the changed control), host-presented content digests and same-platform exact determinism first.
    - [ ] Compare all MA1E fields exactly, including portable per-frame/sequence digests, candidate_method, fallback_reason, needs_review, display_check and persisted weights; classify any donor/repair/decision mismatch as FAIL independent of pixels. Keep MA1L host hashes/topology/paths and OS provenance outside that editorial verdict.
    - [ ] Record MA1P residual differences and per-frame raw float pixel/alpha observations without choosing a tolerance.
    - [ ] Compare P-1 Yf/Y8 diagnostics as localization only; do not claim they prove actual Nuke Row conversion by themselves.
    - [ ] Preserve both full render sequences, provenance and measured differences in one comparison bundle.
    - [ ] Provide a native Nuke comparison script with two Read nodes using bundle-relative Linux/Windows EXR paths, ordinary viewer input switching and frame stepping over the full range; no new UI or common-libm work.
    - [ ] Record `docs/verification/motion-alignment-17.1v2-cross-platform-r6.md`; mark D4-P OPEN, not PASS/FAIL by magnitude.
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
  - **Evidence:** `docs/verification/motion-alignment-nuke-17.1v1-r6.md` with actual host release and artifacts.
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
  - **Evidence:** `docs/verification/motion-alignment-nuke-17.1v3-r6.md`.
  - **DONE:** Every v3 compatibility and visual criterion has observed PASS.
  - **FAIL/stop:** Unavailable host or any failure leaves v3 BLOCKED/INCOMPLETE.
  - **Next gate:** T23.

### Gate F — sealed acceptance, held-out evidence, integration, and final decision

- [ ] T23: Conduct guarded sealed acceptance and known-good preservation checks.
  - **Owner:** Acceptance Evaluation Worker, distinct from Custodian/calibrators/implementers.
  - **Verification owner / sole check-off:** Independent Acceptance Reviewer with no prior calibration role.
  - **Exact scope:** T17-frozen outputs plus Custodian-bound sealed material and per-host renders; no algorithm changes.
  - **Inputs/dependencies:** T20 comparison, T21/T22 rows, §5.5 and full §12 rules for every media-review delegate.
  - **Actions:**
    - [ ] Custodian seals identities/handles, known-good and negative controls, reported/false-confidence cases, donor facts and transitions after the freeze.
    - [ ] Evaluator records separate adjacent-frame visual, final displayed numerical, donor/provenance and transition verdicts for every case on each OS; provisional residuals are diagnostic only.
    - [ ] Verify known-good Source-derived controls pass and negative controls fail; otherwise mark the control round INVALID/UNRESOLVED.
    - [ ] Report every UNRESOLVED explicitly and make no per-index correction or threshold change.
  - **Evidence:** `docs/verification/motion-alignment-sealed-acceptance-r6.md`, sealed-set hash, control discrimination and per-case observations.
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
  - **Evidence:** `docs/verification/motion-alignment-heldout-r6.md` or explicit unavailable-media blockers.
  - **DONE:** Every pre-registered B6 row passes with the frozen algorithm and no unresolved row remains.
  - **FAIL/stop:** Unavailable media, failed generalization, leakage or post-freeze tuning leaves B6 BLOCKED/FAIL and prevents M1 DONE.
  - **Next gate:** T25.

- [ ] T25: Integrate only the exact reviewed and verified M1 commits.
  - **Owner:** Integrator in `/home/npittas/.t3/projects/shiftloom`, shared checkout, no worktree requirement imposed by this plan.
  - **Verification owner / sole check-off:** Integration Reviewer, not root and not an implementer.
  - **Exact scope:** Exact T16-reviewed source/packages plus verification evidence, with unrelated editor files excluded.
  - **Inputs/dependencies:** T16 PASS, applicable T17–T24 evidence and no unreviewed source changes.
  - **Actions:**
    - [ ] Confirm every staged path belongs to the reviewed commit/package/evidence set; external platform manifests/archives are referenced by their T16 external hashes, not rewritten or made self-referential during integration.
    - [ ] Integrate/commit only owned `plugins/motion_alignment/**` and named `docs/{reviews,verification}/motion-alignment-*-r6*` evidence paths.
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
  - **FAIL/stop:** No reply, ambiguous response, or requested algorithm/host scope change leaves D4-P OPEN and final M1 acceptance/release blocked; record changed scope separately if requested.
  - **Next gate:** T27.

- [ ] T27: Issue the final technical M1 verification verdict.
  - **Owner:** Independent M1 Evidence Reviewer who did not implement M1.
  - **Verification owner / sole check-off:** Independent M1 Evidence Reviewer; root has no technical check-off.
  - **Exact scope:** Exact integrated commit, T16 review, T17–T24 evidence, T25 integration and T26 decision.
  - **Inputs/dependencies:** All M1 rows and open-item register.
  - **Actions:**
    - [ ] Produce `docs/verification/motion-alignment-m1-r6-verdict.md` listing every task, host minor, B/D/D-T03 gate and user decision separately.
    - [ ] Distinguish source review, runtime verification, per-host visual quality, sealed/held-out evidence, cross-platform pixel acceptance and release authorization.
    - [ ] Preserve every FAIL/BLOCKED/UNVERIFIED/OPEN item by name.
  - **Evidence:** Final DONE or INCOMPLETE verdict tied to exact integrated hash.
  - **DONE:** Every required M1 task/gate passes, known-good/held-out evidence passes, D4-P has an explicit satisfied user decision, and no M1 blocker remains.
  - **FAIL/stop:** Any missing host, failed visual/donor/repair result, blocked qualification, unavailable B6, unresolved sealed case, or open D4-P yields M1 INCOMPLETE. No deferred-host or release claim.
  - **Next gate:** None under r6. Later regression tests, deferred hosts, Shiftloom integration and publishing require separate reviewed/authorized scope.

## 10. Gap and unresolved-qualification register

| Item | Current R6 disposition / owner |
|---|---|
| B1 | Host-proxy contract bound; §4 adopts Y8 quantization and resolves non-finite/missing-alpha behavior. Actual host behavior remains T17–T19. |
| B2/B5 | Closed by engine/prototype evidence; explicit `INTER_LINEAR` and actual `BORDER_REFLECT_101` checked at T10/T16. |
| B3 | T09 per-option residuals plus aggregate calibrate → T10 inspection → T11 fixed robust calibration → T12 shared final selection/display check → T17 blind freeze. Only provisional winners calibrate; independent fallback/display fields compose without promotion or reason erasure. |
| B4 | Real RGBA/alpha/HDR behavior and §8.6's native offset-origin unequal-size injected/real-DIS full/partial/peak commands remain T17–T19 and per-host visual gates. |
| B6 | T24; missing held-out media/owners blocks final DONE. T04 must name owners or preserve the blocker. |
| D1 / D-T03-1 | T06 is compile/link only; T18 is real v2 load/runtime. Blocked probe never counts DONE. |
| D2/D6/D7 | Build policy freezes SSE2/no dispatch/OpenCV 4.12.0; T05/T07 record actual generated flags/third-party set/notices. No upgrade. |
| D3/D5 | Windows static OpenCV + `/MD`; CRT registry/toolset at T07 and actual process modules at T19. App-local CRT fallback requires user terms handling. |
| D4 exact/S | Actual-presented-pixel content digests, portable MA1E/donor/repair/fallback/display decisions and exact weights compare cross-platform; within-host MA1/output/fields remain deterministic. MA1L stays local race evidence only. |
| D4-P pixels | OPEN by explicit user sequencing decision; T20 measures/presents, T26 decides. No default tolerance or release waiver. |
| D-T03-2 | Registration source corrected; real instantiation remains T18/T19/T21/T22. |
| D-T03-3/8 | Abort/publication/thread behavior remain independent T18/T19 runtime gates. |
| D-T03-4 | Exact F-only cache/pixel preservation remains T18/T19. |
| D-T03-5/6 | Deletion and save/publication ordering remain T18/T19 with finite stops. |
| D-T03-7/9 | Carried T01→T02 PASS under final SDK recheck `a1ddc8ca…2784b`; no new prerequisite. R4 changes only independent epoch ownership, while signed key operations remain binding. |
| D-T03-10 | Exact independent slip/review epoch, reciprocal stale-sibling, zero/Before-After and F±1 serialization in fresh processes at T18/T19. |
| P-1 | Existing outputs cannot supply Yf/Y8. T09 adds bounded CLI `dump-proxy`; diagnostic/localization only, not host-runtime proof and not an acceptance threshold. |

## 11. Exact MA1 comparison projection versus diagnostics/provenance

Whole-file MA1 byte comparison is not used for cross-platform acceptance because residual diagnostics are continuous Layer P observations. The T09 schema divides data as follows:

- **Portable input identity:** computed by shared `ContentIdentity` from actual presented pixels, never merely supplied by a file manifest. Ordinary Nuke capture hashes the returned-Iop rows under §7.4; offline import hashes the stored native RGBA32F frames with the same operation and metadata schema. For verification, T17 independently decodes the base and changed EXRs through §8.7. T18/T19 compare the sealed file hashes, their independent local decoded-pixel results and their own ordinary host-capture digests, separately; portable equality includes all canonical metadata. Different import formats match only when their presented canonical pixels and timing/geometry/view metadata match; file extension/path/codec alone is neither equality nor inequality. No external manifest is required for ordinary node use.
- **Host-local stale-record identity:** the signed T01 ordered whole-range capture/publication vector additionally contains host-generated Op hashes, `haveHash` results, upstream topology/connection identity and local context. It detects same-host edits and rejects a stale candidate while preserving the prior record. It is stored in **MA1L** local validation/provenance, never in MA1E. A same-host local mismatch rejects the in-flight candidate under the signed gate and requires fresh capture/publication; after that fresh pass, identical portable pixels preserve applicability and epoch. A different host's Read graph/path with identical portable identity never causes stale classification.
- **MA1E — exact comparable projection:** schema/algorithm versions; portable per-frame/sequence content digests; range/fps/time origin; full geometry/PAR/view/proxy/channel presence; counters; ordered cut/shot/candidate integer tables; every Target's candidate_method/fallback_reason/needs_review/display_check/donor A/B/shot/fine rank; final persisted blend weight `u` as locale-independent round-trip text; and the independent slip/review epoch identities where applicable. MA1E has canonical field order and no MA1P/MA1L or OS fields. C7/C8 compare this projection byte-for-byte and parse/re-derive every field.
- **MA1P — continuous observations:** per-option residuals, provisional-winner spatial/temporal residuals, final candidate spatial residual, final displayed `M_final` or `not_applicable`, raw candidate scores/margins, fractional exposure diagnostics, and per-donor field hashes/measurements. These are hashed and compared numerically as observations; they are excluded from MA1E. Final donor/method/`u` remain exact even if diagnostics differ.
- **OS/runtime provenance:** OS/host release, compiler/CRT, package/install paths, process IDs, environment and wall-clock run metadata live in environment/package manifests, not MA1E. They are compared for qualification and preserved, never allowed to cause an editorial-decision mismatch.
- **Within-host:** MA1E+MA1P canonical bytes and outputs must be byte-identical across repeat/reopen/separate-process runs of the same build/inputs. MA1L may be regenerated only by the signed capture/publication procedure; its valid/stale outcome must agree, while host-local hash/topology values remain diagnostics rather than portable editorial identity. Cross-host: MA1E exact; MA1P/pixels observed under open D4-P; MA1L never compared as editorial content.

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

## 13. Handoff

The orchestrator records the delivered R6 hash and issues §9's T05/T07 dependency briefs. Each platform can reach its own T08 import-only build independently. T09 owns reconstruction; T12 supplies the production CLI render caller. The independent final-diff review, offline observations, real host renders and user decision at T26 are outstanding. Publication requires separate explicit authorization.
