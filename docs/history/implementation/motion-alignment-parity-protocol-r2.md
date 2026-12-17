# Motion Alignment — cross-platform numerical parity protocol R2 (T04 deliverable)

**Status:** RESEARCH DELIVERABLE for T04 per `motion-alignment-plugins-plan-r2.md` (T04, D4, T18). Documentation only. NOT review-approved, NOT user-approved. No build, no test, no host/GUI/media run, no numerical experiment, no code, no commit, no nested agent was performed while writing this document. No output, label, frame index, user-reported list, prior result media, audit, or host run was consulted; only the arithmetic/specification sections of the documents listed in §0 were read.
**Purpose:** pre-register, BEFORE any build or any observed Linux/Windows difference, every comparison T18 will run between the sealed independent Nuke 17.1v2 Linux row (T16/Mustafar) and the sealed independent Nuke 17.1v2 Windows row (T17/Kamino-3), so that no criterion is chosen or widened from observed discrepancies (plan T04 FAIL rule; reuse contract §3.5/D4).

---

## 0. Evidence inventory (all consulted sources)

| Source | Identity | Used for |
| --- | --- | --- |
| Plan R2 | `docs/implementation/motion-alignment-plugins-plan-r2.md` — §2, §4.1–4.3, §5, §6 (D-table), §8 T04/T15–T18, §9, §11 | comparison scope, frozen artifact names, T18 inputs, partial-region rule, T15 freeze order |
| Build policy R2 | `docs/research/motion-alignment-build-policy-r2.md`, SHA-256 `d49938abefa6d5279c4c3f77652f3fd37276ad9c508319622fc59a98866e8d26` — verified this session with `sha256sum` — esp. §3 (CPU baseline/dispatch), §4 (compiler/FP policy), §6 (sanctioned cross-platform variability, exhaustive), §11 (frozen arithmetic configuration, quotable verbatim) | the frozen configuration all tolerances/requirements derive from |
| Host proxy contract R2 | `docs/implementation/motion-alignment-host-proxy-contract-r2.md`, SHA-256 `5a6581456f703ba3049380c7ff464711c8552c872da67fccedd8c221fd971f11` — verified this session with `sha256sum` — esp. §2 S1–S6, §3 (worked numeric expectations), §6a | conversion arithmetic, quantization/rounding identity (S5), non-finite handling (S4), saturation semantics |
| Blind protocol R2 | `docs/implementation/motion-alignment-blind-protocol-r2.md` — §1–§8 | information barriers, artifact hashing/custody, 532,611/747 counters, freeze-before-disclosure ordering |
| Memory contract R2 | `docs/implementation/motion-alignment-memory-contract-r2.md` — sampling/shape arithmetic sections (field slices, descriptor shapes, ring) | buffer shapes/precisions that define what is compared |
| Engine contract R1 | `docs/implementation/motion-alignment-engine-contract-r1.md` — flow direction/remap lines (116–120), record header (173–192), §9 persistence (`std::to_chars` ASCII), repeatability citations | what MA1 persists and at what precision; flow/remap form |
| Reuse contract R1 | `docs/research/motion-alignment-reuse-r1.md` §3.5, D4/V7 | the pre-existing parity requirement wording (decisions exact, pixels tolerance-bounded, byte parity explicitly NOT required and explicitly a new-scope decision if wanted) |
| OpenCV 4.12.0 tagged source (cited by URL, as in the hashed contracts) | `https://raw.githubusercontent.com/opencv/opencv/4.12.0/modules/video/src/dis_flow.cpp`, `.../modules/imgproc` resize/remap/GaussianBlur headers referenced there | DIS input/output assertions, internal buffer types; arithmetic description only. No build or experiment against it |

**Banned inputs respected:** no rendered output, no per-frame label or verdict, no report-derived list, no prior result media, no audit or host log was opened. Nothing below is calibrated to any observed Linux/Windows difference — none exists or was seen at authoring time.

---

## 1. Comparison layers (the complete T18 surface, three disjoint layers)

### 1.1 Layer E — exact discrete decisions (cross-platform, exact equality)

Compared with exact equality, no tolerance of any kind:

- per-Target-frame automatic decision: accepted mode (direct / one-warp / two-warp / unresolved and every unsupported state string);
- donor identity: selected Source frame index/identity per donor (A and B where present), shot assignment, donor frame identity persisted in MA1;
- method and flags: algorithm identity (DIS MEDIUM), `INTER_LINEAR` resize/remap flags, direction/record fields, per-index method flags;
- blend weights: persisted at MA1 precision, exact string/value equality (engine contract §9: locale-independent `std::to_chars` ASCII — the persisted bytes must be byte-identical);
- continuous flow-derived values that MA1 persists at persisted precision (indices, weights, geometry keys) — exact at persisted precision;
- output metadata: Target timing, fps, frame count, full-size format, bbox, nonzero origin, PAR, view, proxy context (plan §2) — exact.

**Nature of this requirement (stated precisely, not silently strengthened):** exact cross-platform decision parity is a **pre-registered acceptance requirement inherited from the already-hashed contracts** (reuse contract §3.5: "identical automatic decisions, donor indices, method flags, blend weights at persisted precision"; build policy §11 repeats it verbatim as required). It is **not** a mathematical guarantee: §4.2 below shows no finite a-priori bound exists that proves two independent toolchains produce identical residual/threshold margins. The protocol therefore requires exactness as acceptance and records, per §5.4, a *margin band* observation for any mismatch so a near-threshold flip is distinguishable from a genuine decision difference — without ever adopting an epsilon that would tolerate a mismatch.

### 1.2 Layer S — same-platform exact determinism (each platform independently, byte-identical)

Required byte-identical on EACH platform separately (not a cross-platform comparison):

- repeated runs in the same process context and in **separate fresh processes** (reuse §3.5 "same build, same platform: byte-identical MA1 and byte-identical rendered output"; plan V6/T15);
- save/reopen regeneration without reanalysis (plan §3 Save/reopen row; §4.2 regeneration contract);
- return-to-auto restoring exact stored automatic pixels (plan §3 Return to auto row);
- zero and nonzero manual slip at frame F leaving F−1/F+1 hashes and pixels unchanged (plan §5 runtime matrix);
- out-of-order and concurrent renders producing identical per-frame results (plan §5);
- **partial-region render vs full-region render: the partial region's pixels must be byte-identical to the corresponding pixels of the full-region render** (plan §5 runtime matrix line; this is the T18 partial-region comparison rule and is exact, same-platform);
- reopen in a separate same-platform process reproducing exact pixels (plan §4.2).

### 1.3 Layer P — rendered float pixels, alpha, and residuals (cross-platform, tolerance)

- rendered premultiplied linear float RGBA pixels, including negative and overbright values, per frame, both donors' contribution;
- raw residual statistics emitted by `audit` (the T15 blind artifacts) and the residual ring statistics;
- alpha handling: transparent black outside bbox (host proxy contract S2), zero-alpha nonzero RGB donors keep exact RGB and A=0 (§6a) — presence/absence semantics are Layer E (structural), the numeric pixel values are Layer P.

**Cross-platform acceptance criterion for Layer P: BLOCKED.** See §4.3 — no defensible finite tolerance is derivable from the pinned configuration, and none is invented here. The comparison in T18 for Layer P is therefore a **recorded observation** (per-frame differing-pixel count, max absolute component difference, per-component histograms, byte-identity yes/no) with an explicitly BLOCKED pass/fail status until §8's resolution path completes.

---

## 2. Preconditions T18 must verify before any comparison (version/pixel/identity)

All checks below are static/document/manifest checks performed on the sealed T16/T17 artifacts; none launches a host.

### 2.1 Input identity

- Byte-identical raw-float-RGBA frame manifest (the versioned T10 schema) used on both hosts: SHA-256 of the manifest and of every frame buffer entry recorded in both rows' environment manifests and **equal across the two rows**. The manifest is produced once (recorded FFmpeg version/filter per blind protocol §1.3) and copied; decode is never re-run per platform, so decoding cannot be a difference source.
- The manifest must state: frame counts (Target 747 / Source 713 expected), per-frame dimensions, per-frame hashes, and the producing decode command string.

### 2.2 Engine/dependency configuration identity (verify host and engine/compiler manifests)

From each row's dependency manifest (build policy §9) T18 verifies the following are **equal across the two rows** and match build policy §11:

| Item | Required equal value (build policy §11 verbatim policy) | Verify via |
| --- | --- | --- |
| OpenCV version | tag 4.12.0, tag commit + tarball SHA-256 | manifest §9.1 |
| Modules | `core,imgproc,video` only | manifest §9.1, configure summary |
| CPU baseline/dispatch | baseline SSE2 only, `CV_CPU_DISPATCH_COMPILE_*` empty, no AVX*/FMA3 | generated `cv_cpu_helper.h` / configure CPU lines, V-B3 evidence |
| Threading/accel | IPP, OpenCL, ITT, TBB, OpenMP off; `cv::setNumThreads(1)` called before any OpenCV use | configure summary parallel-framework line; engine source check (T14 already reviewed) |
| Linux FP flags | `-fno-fast-math -ffp-contract=off`, Release, no `-march` beyond default | `flags.make` copies, V-B4 |
| Windows FP flags | `/fp:strict`, `/MD`, Release, no `/arch:` beyond x64 defaults | `.vcxproj` copies, V-B4 |
| Linkage | Linux shared private `.so` with `RUNPATH=$ORIGIN`; Windows static OpenCV, no `opencv_*.dll` dependency | `readelf -d` / `dumpbin /dependents` (V-B5/V-B7) |
| Actual runtime binding | Linux: `/proc/<pid>/maps` opencv lines all inside the bundle; Windows: static-link equivalent + actual loaded `vcruntime140.dll`/`msvcp140.dll` absolute paths | V-B6 / V-B8, filled into manifest §9.7 |
| Engine TUs | same per-platform FP flags as the dependency build | engine build flag records, manifest §9.3 |

A manifest gap or mismatch is **BLOCKED for T18** (named gate: the V-B item), never waived: comparisons run only against rows whose frozen configuration is proven identical. This is the sense in which "effective settings" are verified — from recorded artifacts, not from a live host query at comparison time.

Additionally each row's MA1 record header (engine contract line 173) must record the same working-space declaration, view/proxy, and geometry keys — a header mismatch invalidates the comparison row as `identity changed`, not as a numeric difference.

### 2.3 Common range, units, metadata

- Common compared range: the full Target range (747 frames). Every frame, every decision, every output frame is compared; no sampled subset substitutes (blind protocol counter discipline: 532,611 initial comparisons, 747 decisions must reconcile in both rows' artifacts).
- Units: flow fields are in proxy pixels (host proxy contract §3: output already scaled by `1 << finest_scale`; render-time upscale by geometry ratios per engine contract line 120). Residuals are on the stored `Y8`-derived float32 values in 0–255 units (proxy contract P-c). Blend weights in alpha units. All comparisons use these persisted units directly; no unit conversion is applied at comparison time.
- Output metadata per frame (fps, format, PAR, origin, view, proxy) compared as exact values (Layer E).

---

## 3. Comparison procedure (concrete, deterministic; producer interfaces named)

### 3.1 Artifact custody (inherits blind protocol §1.2/§6.1)

T16 seals its Linux MA1, output raw-float stacks, audit CSVs, and manifest hashes; T17 seals the Windows equivalents, independently, without seeing Linux artifacts (plan T17). T18 (independent reviewer, plan) receives both sealed bundles plus this protocol and produces `docs/verification/motion-alignment-17.1v2-cross-platform-r2.md`. No comparison input may be regenerated at T18; any regeneration is a FAIL of custody.

### 3.2 Concrete comparisons and commands

All commands are plain deterministic byte/line operations run by the T18 reviewer on the sealed artifacts; no engine execution, no new tooling written at T18.

| # | Comparison | Layer | Exact procedure / command form |
| --- | --- | --- | --- |
| C1 | Input manifests identical | pre | `sha256sum` both manifest copies; equal or BLOCKED |
| C2 | Configuration manifests identical per §2.2 table | pre | field-by-field diff of the two dependency manifests against §2.2; any gap = BLOCKED naming the V-B item |
| C3 | Same-platform repeat identity | S | `sha256sum` of run-1 vs run-2 MA1 and output stacks per platform; also separate-process artifacts; all pairs byte-identical |
| C4 | Reopen / return-auto / slip-neighbor identity | S | per plan §3/§5 artifacts: reopened MA1 and output hashes vs pre-save hashes; F−1/F+1 output hashes vs baseline; byte-identical per platform |
| C5 | Partial-region vs full-region | S | pixel-exact byte comparison of the partial-region raw buffer against the corresponding byte offsets of the full-region raw buffer (same stride math, same dtype f32 RGBA); byte-identical per platform |
| C6 | Out-of-order/concurrent equality | S | per-frame output hashes from the concurrent/out-of-order run vs the ordered run; equal per platform |
| C7 | MA1 discrete content | E | byte-level diff of the two MA1 files. Because MA1 is ASCII with locale-independent `std::to_chars` (engine contract §9), byte-identity is the exact equality test for donor identity, method, flags, indices, weights at persisted precision, states, and headers. Any byte difference is enumerated line-by-line and classified (numeric-content difference vs state difference vs header difference) |
| C8 | Decisions/donors/weights cross-platform re-derivation | E | independent parse of both MA1 files into records; record-by-record equality across the 747 frames; this re-derivation exists so a serialized-format anomaly cannot mask a semantic difference (and vice versa) |
| C9 | Residual statistics | P | compare audit CSVs numerically; for each frame record per-statistic values from both rows and their difference; **no pass/fail threshold applied** (§4.3); differences recorded verbatim |
| C10 | Rendered pixels/alpha incl negative/overbright | P | per frame, byte-compare the raw f32 RGBA buffers; record: byte-identical yes/no; if not, count of differing pixels, max absolute component difference, per-component min/max over both rows, count of pixels differing only in sign of near-zero components; **no pass/fail threshold applied** (§4.3) |
| C11 | Proxy-luma identity diagnostic | localization | requires interface P-1 (§3.3). Compare the dumped 640×360 (and fine-band) `Y8` buffers byte-wise across platforms; identity expected but not guaranteed (§4.1); a difference localizes the divergence to the host conversion, upstream of DIS |

### 3.3 Producer interfaces (required artifact shapes; owners if any are missing)

These already exist or are already in reviewed plan scope:

- MA1 ASCII file with the frozen record format — T10/T12 (exists in plan scope).
- Raw-float-RGBA output frame stacks + hashes — T15 artifacts (plan scope).
- `shiftloom_motion_align audit --analysis … --report …` raw residual CSV — T10/T11 (plan scope).

Interface **P-1 (flagged prerequisite, not currently in T10's task wording):** a `--dump-proxy` audit option emitting the exact `Y8` proxy luma buffers (and fine-band equivalents) per frame, plus the pre-quantization `Yf` plane, as raw bytes with a header naming frame index and buffer shape. Purpose: C11 localization tier only. Owner if adopted: T10 implementer (bounded CLI addition, no algorithm change); adoption itself is a plan-scope note the T05 reviewer must acknowledge. Without P-1, C11 is omitted and any Layer P/E difference is localized less precisely; T18 does not fabricate the tier.

### 3.4 Ordering (freeze discipline)

1. C1–C2 (preconditions; failure = BLOCKED row, no comparison proceeds on an unproven configuration).
2. C3–C6 (same-platform exact determinism) on each row independently; any mismatch is a determinism FAIL of that row, reported as such, not as a cross-platform difference.
3. C7/C8 (Layer E) — exact; any difference is a FAIL under the pre-registered requirement (§1.1), recorded with the margin-band observation of §5.4.
4. C9/C10 (Layer P) — recorded observations with BLOCKED acceptance status (§4.3), never tuned to the observed values.
5. C11 where available — localization evidence only.
Order is fixed here, before any artifact is opened; step 4 must not influence step 3's verdict.

---

## 4. Tolerance and exactness derivation (what is defensible, what is not)

### 4.1 What IS bounded by the frozen configuration (derivable identities)

**Proxy-conversion straight-line arithmetic is fixed-data-flow under the pinned flags.** The S3 luma sum `Yf = (0.2126·R + 0.7152·G + 0.0722·B) × 255` is a fixed-order straight-line float32 expression; `-ffp-contract=off` (no FMA synthesis) and `/fp:strict` (no contraction, no reassociation) plus the C++ rule that standard-conforming compilers may not reassociate float expressions make each written operation a single IEEE f32 op in written order. The S5 clamp (f32 `min`/`max`) and `cvRound` on the pinned SSE2 baseline (round-half-to-even, host proxy contract S5) are deterministic. Therefore **if the resampling reductions feeding S3 are identical, Yf and Y8 are bit-identical cross-platform**.

**Where even this identity is not guaranteed:** the S2 area-resampling box filter is a summation over source pixels whose accumulation order and vector lane widths are chosen by each compiler's vectorizer (build policy §6 item 2 — "different SIMD lane widths chosen legally under SSE2"). Floating-point addition is not associative, so two legal orderings can differ in the last ULP. A last-ULP `Yf` difference can flip a half-integer `Y8` quantization boundary (e.g. 94.5 → 94 vs 95). Consequently:

- **Y8 identity is expected but is not a mathematical guarantee.** It is measured (C11), and a `Y8` difference is a legitimate finding that localizes divergence to the conversion — it does not by itself violate any criterion, because no downstream exact criterion can be soundly derived from an unguaranteed premise. Downstream behavior after a `Y8` difference is judged under Layer P's BLOCKED status.
- **No tolerance may be sized from this ULP argument.** One ULP of `Yf` is a bound on `Yf` alone; it says nothing about the magnitude of DIS-field divergence after quantization, which is data-dependent and unbounded in general.

### 4.2 What is NOT bounded: DIS internals and rendered pixels

DIS internal arithmetic (patch search, structure tensor, densification, variational refinement; float32 with `EPS = 0.001F`, libm-transcendentals in refinement, iterative fixed-iteration loops) consumes identical `Y8` inputs but its floating-point trajectory depends on codegen accumulation order and libm implementations (build policy §6 item 1). **No global finite error bound for the DIS output field is derivable** from the pinned configuration: the variational refinement is an iterative solver whose per-iteration rounding differences are amplified through subsequent iterations in a data-dependent way, and neither glibc nor UCRT publishes per-function error bounds in a form that would let a researcher compose a finite a-priori bound for this call graph. The protocol records this as the honest D4 outcome:

> **A global finite error bound for DIS flow fields, residuals, and rendered pixels is NOT supportable from the pinned configuration alone. BLOCKED, with the resolution path of §8.**

This is not an implementation failure or an escape hatch: it is the pre-registered answer to T04's question, fixed before any artifact exists, so T18 cannot improvise a tolerance (plan T04 FAIL rule) and cannot silently widen one (plan T18 FAIL rule).

### 4.3 Consequence for Layer P and for Layer E margins

- **Layer P (pixels/residuals): acceptance status BLOCKED.** T18 records C9/C10 observations but applies no threshold. Pixel-parity DONE stays blocked until §8 resolves the criterion with reviewer + explicit user decision.
- **Layer E (decisions): acceptance requirement exact, guarantee absent.** A cross-platform decision mismatch is a FAIL of the pre-registered requirement. §5.4 prescribes what is recorded with the FAIL — a margin observation, not an excuse.

### 4.4 Explicitly rejected moves (named so they cannot be smuggled back)

- SSE2-baseline does **not** make nonlinear DIS arithmetic identical across compilers: same instruction set ≠ same accumulation order or same libm. No document may claim it.
- "Observed max difference as tolerance" — prohibited (plan T04 FAIL).
- A generic epsilon (1e-3/1e-6) without a derivation — prohibited.
- Byte-identical cross-platform pixels as a silent requirement — prohibited: reuse contract §3.5 explicitly defines byte parity as a *new cross-platform scope decision requiring user approval* (e.g. one cross-platform math library). It is not adopted here; it is offered in §8 as option R-1.

---

## 5. Specific comparison semantics (fail examples and margin recording)

### 5.1 Donor identity, shot, method, flags/indices, continuous weights

Exact (Layer E). Fail examples: Linux MA1 says donor A = Source frame 412, Windows says 411; shot boundary assigned one frame earlier on one platform; a `clamped manual` state present in one row only; a persisted blend weight differing in the 9th significant digit (`0.512345671` vs `0.512345669` — a byte difference in the ASCII record is a Layer E FAIL even though the numeric difference is ~1 ULP; persisted precision is the contract precision).

### 5.2 Flow, residuals, rendered float pixels and alpha (incl. negative/overbright)

Layer P observations. Fail examples (recorded as observations, not tolerances): output frame byte-diff concentrated in warped regions only (expected localization: direct-copy frames byte-identical, warped frames differ); negative RGB preserved in one row and clamped in the other (that is a **structural** defect, promoted to a Layer E/plan FAIL — the no-clamp rule is plan §4.1 item 3, exact); alpha geometry mismatch (transparent black region differs) — structural, exact.

### 5.3 Non-finite and near-zero handling

- Non-finite inputs: pair rejected per S4 with `unresolved` + `non-finite input` cause (pending D1b state naming) — the *presence and cause* of the rejection is Layer E exact; it must match across platforms or FAIL.
- Negative/overbright saturation: applies to DIS buffers only (S5); donor/output floats keep true values — structural, exact.
- Near-zero: **no near-zero epsilon exists in this protocol.** Exact comparisons (Layers E/S) use exact zero; Layer P records sign-of-near-zero-difference counts as observations (C10) without any threshold. A "treat |x| < ε as zero" rule anywhere in comparison is prohibited.

### 5.4 Decision-mismatch margin band (recording rule, not a tolerance)

If C7/C8 shows a decision mismatch on frame(s), T18 additionally records, for each mismatching frame: both rows' margin (best − runner-up, or residual vs frozen threshold) as persisted. Classification output only:
- **margin-band flip**: both margins are within ~1e-4 *relative* of the frozen threshold — reported as a distinct finding class "sub-threshold-margin decision flip, cause consistent with §4.1/§4.2 divergence";
- **gross mismatch**: margins far apart — a genuine behavioral divergence, escalated as a bug.
This classification uses a *reporting* band (1e-4 relative), fixed here before any observation, solely to categorize findings; it never converts a Layer E FAIL into a PASS and never sizes any Layer P tolerance.

### 5.5 Structural-vs-numeric promotion rule

Any difference that indicates a violated exact contract — no-clamp rule, premult convention, transparent-outside-bbox, zero-alpha RGB pass-through, generated-only sentinel (no Target pixels in output), metadata (fps/PAR/origin/format), state strings — is reported as a **structural FAIL** regardless of magnitude, because those behaviors are discrete contracts, not toleranced quantities.

---

## 6. Expected invariance matrix (pre-registered summary)

| Condition | Linux row vs itself | Windows row vs itself | Linux vs Windows |
| --- | --- | --- | --- |
| Repeat run, same process context | byte-identical | byte-identical | — |
| Repeat run, separate fresh process | byte-identical | byte-identical | — |
| Save/reopen, no reanalysis | byte-identical | byte-identical | MA1 bytes: exact-equal expected (E); pixels: Layer P |
| Return-to-auto | exact stored automatic pixels | same | — |
| Slip zero/nonzero, neighbors F±1 | hashes+pixels unchanged | same | — |
| Out-of-order / concurrent renders | per-frame identical to ordered | same | — |
| Partial subrect vs full region | byte-identical corresponding pixels | same | pixels: Layer P observations |
| MA1 discrete content | — | — | **exact** (E requirement) |
| Decisions/donors/method/flags/weights | — | — | **exact** (E requirement) |
| Output metadata (fps/format/PAR/origin/view/proxy) | — | — | **exact** |
| Proxy `Y8` buffers | — | — | expected identical, measured (C11), not guaranteed (§4.1) |
| Residuals, rendered float pixels/alpha | — | — | recorded observations, acceptance **BLOCKED** (§4.3) |

---

## 7. T18 pass/fail mapping (pre-registered)

T18 DONE requires: C1–C2 pass on both rows; C3–C6 byte-identical on both rows; C7/C8 exact-equal (Layer E); all structural contracts (§5.5) intact; C9/C10 observations recorded. T18 FAIL/BLOCKED states:

- **FAIL (parity):** any Layer E difference; any same-platform determinism (Layer S) difference; any structural violation.
- **BLOCKED (named gate):** Layer P acceptance (no derived criterion exists — §4.2/§8); a missing manifest item (§2.2); missing interface P-1 only downgrades C11 (localization), it does not block C1–C10.
- **Escalation:** any FAIL goes to separate debugging from the sealed evidence (plan §9); the criterion is never widened, and any new acceptance criterion returns through r3 + user approval.

Per plan T18, final pixel-parity DONE cannot be claimed while the Layer P gate is BLOCKED; per plan T23, M1 DONE cannot be claimed with a BLOCKED item remaining.

---

## 8. BLOCKED item and bounded resolution (calibration-independent; owner and order)

**Item D4-P (Layer P cross-platform acceptance criterion).** Owner of resolution: assigned independent reviewer drafts the decision; explicit user approval required (it is cross-platform scope, per reuse contract §3.5). Order: before T18 issues its parity verdict; ideally resolved at T05/T06 so it ships inside the approved plan revision. Bounded options, none tuned to observations:

- **R-1 Strict byte equality.** Adopt byte-identical cross-platform pixels as the requirement. Defensible, simple, but exceeds current product scope (reuse contract names it as new scope) and effectively requires one shared math source/build; probability of spurious FAIL is real. Cost: possible r3 scope change (single cross-platform numerical library).
- **R-2 Decision-level parity only.** Formalize that M1's cross-platform guarantee is Layer E + Layer S exactly, and Layer P is recorded-evidence-only with no pass/fail. Defensible from §4.2 (no derivable bound) and from the product's actual dependency: downstream behavior is driven by discrete decisions. Cost: honest weakening of "pixel parity" language; needs the user to accept that wording explicitly.
- **R-3 Upstream-pin probe.** A bounded, future, separately-reviewed task builds both platforms from one common libm-substituted math build (e.g. a pinned portable math implementation) solely to *measure* achievable divergence, then the user chooses R-1/R-2 informed by that measurement. Cost: new research/implementation scope; explicitly NOT dispatched by this protocol.

If none is chosen by T18 time, T18 reports D4-P BLOCKED and pixel-parity DONE stays blocked. No default is silently adopted.

---

## 9. Failure examples (concrete, for the T18 report format)

1. *Layer E:* Windows MA1 records donor B absent where Linux records two donors → FAIL; classify per §5.4 margins if the flip cause is a residual threshold at sub-margin.
2. *Layer S:* Windows run-2 output hash ≠ run-1 → Windows determinism FAIL; T18 does not proceed to Layer P verdicts for that row's affected frames.
3. *Structural:* an output frame where a negative RGB was clamped to 0 → structural FAIL (plan §4.1 item 3), regardless of pixel counts.
4. *Custody:* a T18 input artifact hash does not match the T16/T17 sealed manifest → custody FAIL, comparison void for that row.
5. *Configuration:* Linux manifest lacks the `cv_cpu_helper.h` artifact → that row BLOCKED (V-B3 gate), no cross-comparison claimed.

---

## 10. PASS/FAIL statement for this document

**PASS:** every T18 comparison is either actionable with a pre-registered exact criterion (Layers E/S, §1, §3, §6) or precisely bounded as BLOCKED with a named gate, resolution owner, and order (Layer P, §4.2/§8); all rationales derive only from the pinned arithmetic configuration and hashed contracts (§4), with no generic epsilon, no observed-max tolerance, and no SSE2-implies-identical-nonlinear-arithmetic claim; expected same-platform invariances and the partial-subrect rule are stated (§6); non-finite/near-zero semantics are exact and epsilon-free (§5.3); evidence independence from any observed build difference is structural (§0, §3.4 ordering).

**FAIL/remaining gates:** Layer P acceptance is BLOCKED pending D4-P resolution (§8) — this document does not and cannot derive that criterion from the pinned configuration; interface P-1 is a flagged prerequisite for the C11 tier (§3.3) needing T05 acknowledgment and, if adopted, a bounded T10 addition; D1b (non-finite state name) and host-proxy contract proposals P-a…P-f remain owned by their named reviewers as recorded there. Verification of §6's expectations against reality belongs exclusively to T15–T18; nothing here is verified by execution.
