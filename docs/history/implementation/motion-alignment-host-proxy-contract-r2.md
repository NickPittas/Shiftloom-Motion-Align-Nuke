# Motion Alignment host proxy → DIS contract R2 (T01 addendum)

**Status:** research deliverable for T01 per `motion-alignment-plugins-plan-r2.md` §4.1 (B1) and review finding 5 of `docs/reviews/motion-alignment-plugins-plan-r2-review.md`.
**Scope:** the exact conversion of host-supplied premultiplied RGBA float rows into the buffers consumed by the pinned DIS estimator, and the geometry contract that maps host formats onto a common coordinate grid. Documentation only. No build, no host run, no media processing, no execution.
**Banned inputs respected:** no fixture-based tuning; no reported-frame leakage; only the files and official sources named below were consulted.

## 0. Evidence inventory (all consulted sources)

| Source | Path / URL | Used for |
| --- | --- | --- |
| Plan R2 | `docs/implementation/motion-alignment-plugins-plan-r2.md` §3–§5 | working-space rules, proxy geometry, memory classes, state names |
| Engine contract R1 | `docs/implementation/motion-alignment-engine-contract-r1.md` lines 116–120, 173–192 | flow direction, remap/resize policy, record header |
| Review finding 5 | `docs/reviews/motion-alignment-plugins-plan-r2-review.md` | required coverage list |
| OpenCV 4.12.0 tagged source | `https://raw.githubusercontent.com/opencv/opencv/4.12.0/modules/video/src/dis_flow.cpp` (tag `4.12.0`, `modules/video/src/dis_flow.cpp`) | exact DIS input/output assertions, buffer types, presets |
| OpenCV 4.12.0 tagged header | `https://raw.githubusercontent.com/opencv/opencv/4.12.0/modules/video/include/opencv2/video/tracking.hpp` | public `DISOpticalFlow` API, presets enum |
| Nuke 17.1v1 SDK (installed, `/opt/Nuke17.1v1`) | `include/DDImage/Channel.h`, `include/DDImage/Format.h`, `include/DDImage/Read.h`; `Documentation/NDKExamples/examples/IDistort.cpp` | channel constants, Format origin/size API, premult knob semantics |
| Foundry official NDK reference | `https://learn.foundry.com/nuke/developers/141/ndkreference/Plugins/classDD_1_1Image_1_1Iop.html` | `Iop::engine`/`get` row contract; `blending_shader` default is "pre-multiplied alpha compositing (`Pixel::over`)" |
| Foundry official NDK dev guide | `https://learn.foundry.com/nuke/developers/latest/ndkdevguide/2d/architecture.html` | Row = per-channel float buffers; missing channels fetch as zeroes; no premult invariant stated |
| Foundry official Merge reference | `https://learn.foundry.com/nuke/current/content/reference_guide/merge_nodes/merge.html` | "When using most of the available merge algorithms, Nuke expects premultiplied input images"; `plus` = A+B, "may result in pixel values higher than 1.0" |
| Foundry official Premult / Unpremult references | `https://learn.foundry.com/nuke/content/reference_guide/merge_nodes/premult.html`, `.../unpremult.html` | Premult node exists precisely because inputs are *not guaranteed* premultiplied; Read `premultiplied` knob normalizes file premult into working space |
| Foundry official Read reference | `https://learn.foundry.com/nuke/current/content/reference_guide/image_nodes/read.html` | Read converts to "Nuke's native 32-bit linear RGB colorspace" working space; `premultiplied` and `auto_alpha` knobs |

Not consulted (out of scope): FFmpeg headers (boundary item only), any viewer/LUT code, any prototype fixture output.

## 1. The three buffer classes (hard separation)

Finding 5 requires separating descriptor, DIS and reconstruction buffers. This contract fixes them as follows; T02 inherits these classes in its memory formula.

### 1.1 Descriptor / evidence buffers (analysis only)

- **Proxy luma (single source of truth):** `CV_8UC1`, 640×360, packed continuous rows, one per Target/Source frame (§2 conversion). Every estimator reads from or derives from this buffer; no estimator re-derives luma from float rows.
- **Appearance descriptors:** per plan §4.3, 48×27 float32 per frame (5,184 bytes), computed from the proxy luma values interpreted as `float32(Y8)` where `Y8` is the stored uint8 value. **PROPOSED** (see §7 D3): descriptors consume the quantized values, not the pre-quantization float luma, so descriptor scores and DIS fields are derived from identical samples.
- **Tile correlation buffers:** 32×32 tiles over the same proxy luma, per plan §4.3; tiles are summaries over quantized values.
- Lifetime: analysis-scope only; descriptors survive only in the bounded per-frame records; raw proxy luma drops when the ±3 fine window advances (plan §4.3 analysis bounds).

### 1.2 DIS buffers (flow estimation only)

From pinned source `dis_flow.cpp` (tag 4.12.0), function `DISOpticalFlowImpl::calc`:

```cpp
CV_Assert(!I0.empty() && I0.depth() == CV_8U && I0.channels() == 1);
CV_Assert(!I1.empty() && I1.depth() == CV_8U && I1.channels() == 1);
CV_Assert(I0.sameSize(I1));
CV_Assert(I0.isContinuous());
CV_Assert(I1.isContinuous());
...
if (flow.sameSize(I0) && flow.depth() == CV_32F && flow.channels() == 2)
    use_input_flow = true;
else
    flow.create(I1Mat.size(), CV_32FC2);
```

**Proven conclusions:**

- The pinned estimator accepts **exactly `CV_8UC1`** grayscale input, same size, continuous rows. It cannot consume the plan's float32 `Y = (0.2126R+0.7152G+0.0722B) × 255` values directly; a quantization step to uint8 is mandatory (§3). This closes the review's central question: *the float luma is the contract representation; DIS itself sees only its uint8 projection.*
- Output is `CV_32FC2` at the input resolution (640×360). Passing a preallocated `CV_32FC2` 640×360 Mat enables the `use_input_flow` path; the product passes a fresh empty Mat so `flow.create` runs (behavior identical for an empty Mat; no initial-flow prior is used in M1). **PROPOSED** to pin "empty input Mat, no temporal prior", matching the prototype; initial-flow code paths (`initial_Ux`/`initial_Uy`, `use_temporal_candidates`) stay unused.
- Internal pyramid buffers are `Mat_<uchar>` (`I0s`, `I1s`, `I1s_ext`), built by `resize(..., INTER_AREA)` down the pyramid; gradients come from `spatialGradient` into `Mat_<short>`; patch search, structure tensor, densification and variational refinement run in float32 with `EPS = 0.001F`, `INF = 1E+10F`, 16-px `BORDER_REPLICATE` on `I1s_ext`. All of this is internal and pinned by the version pin; the product never touches it.
- Size guard: `coarsest_scale < 0` raises `cv::Error::StsBadSize` ("input image must have either width or height >= 12"). At the fixed 640×360 proxy this cannot trigger (coarsest_scale computes to 4: `round(log2(640/32)) = 4`, `round(log2(360/8)) = 5`, `min = 4`; finest_scale 1 < 4, so `autoSelectPatchSizeAndScales` is **not** invoked and patch_size stays 8, patch_stride 3). The guard is recorded because the fine-band path at 960×540, if it ever calls DIS directly, computes `coarsest_scale = min(round(log2(960/32)), round(log2(540/8))) = min(5, 6) = 5` — also safe. Any future resolution below 12 px on an axis is `geometry error` before `calc` is called.
- Determinism: with `use_spatial_propagation == true` (MEDIUM default) the inverse search runs a **fixed 8 stripes** regardless of thread count — the source comments this exists "to make inverse search with spatial propagation reproducible". `setNumThreads(1)` per the plan pins the remaining `parallel_for_` sites (densification, refinement) to a single stripe. OpenCL path is unreachable because the product passes `cv::Mat` (`CV_OCL_RUN` is gated on `flow.isUMat()`).
- `PRESET_MEDIUM` = `patch_size 8, finest_scale 1, patch_stride 3, grad_descent_iter 25, variational_refinement_iter 5` (`DISOpticalFlow::create`). Output fields are scaled `flowMat *= 1 << finest_scale` (= ×2 at 640×360, finest level 1).

### 1.3 Untouched float render donors (reconstruction)

- Host rows checked out for reconstruction are full-proxy `RGBAf` float32, straight from `Row::get`, in the script's working space, never quantized, never premultiplied/unpremultiplied, never clamped (plan §4.1 items 1–3).
- `buildWarp` may read Target pixels **only** through the uint8 proxy luma path (§1.2); `reconstruct` receives no Target-pixel argument at all (plan §4.2).
- DIS output (`CV_32FC2` 640×360) is resized to the full proxy resolution with `INTER_LINEAR` pinned explicitly, components scaled by the independent X/Y geometry ratios (engine contract line 120; plan §3.2 step 8), then applied with `cv::remap` to the float donor. `remap` flags are pinned `INTER_LINEAR`; **PROPOSED** (§7 D4): out-of-bounds samples use `BORDER_CONSTANT` with value (0,0,0,0) so a warped donor's outside area is transparent black and the two-donor blend (engine contract lines 116–119) behaves correctly; validated by the T15–T17 transparent-value fixtures. `remap` uses no sub-pixel map interpolation beyond `INTER_LINEAR` on the maps themselves; map type pinned `CV_32FC2`.

## 2. Host → proxy conversion (executable definition)

Per frame, per input (Target input 0, Source input 1), per requested view/proxy from the same `OutputContext`:

**S1 Channels.** Exactly `Chan_Red`, `Chan_Green`, `Chan_Blue` must be present in the requested `ChannelSet` (`DDImage/Channel.h`: `Chan_Red=1, Chan_Green=2, Chan_Blue=3, Chan_Alpha=4`). Any of R/G/B missing → state `unsupported channel`. Alpha missing is an interpretation question (§7 D2). Extra channels (Z, U/V, masks, arbitrary AOVs) are ignored and never copied.

**S2 Geometry** (see §4): map the input's full-size `Format` (its `x()`, `y()`, `w()`, `h()`, `DDImage/Format.h`) to 640×360 with pixel-center-aligned area resampling; outside-bbox pixels are transparent black (RGB 0, A 0) *after* conversion, i.e. they yield luma 0 in the DIS buffer and RGBAf (0,0,0,0) in the donor buffer. Nonzero bbox/format origins are translated explicitly before sampling and the inverse translation applied to flow coordinates (§4.3).

**S3 Luma.** On the presented premultiplied working-space RGBA (see §7 D1 for the boundary assumption):

```
Yf = (0.2126·R + 0.7152·G + 0.0722·B) × 255      // float32 arithmetic, no clamping here
```

Rec.709 coefficients on linear working-space values; alpha is never a luma term; plan §4.1 items 1–3 are followed verbatim: no display transform, no gamma lift, no tone mapping, no normalization.

**S4 Finite check.** If any sampled R/G/B (or A, for the premult convention record of §6a) is NaN or ±Inf in either frame of a pair, the pair is rejected before quantization and DIS never runs. The finite check is repeated **after** the S3 sum: finite RGB terms can still overflow float32 addition to Inf when channels are near `FLT_MAX` (legal after `plus` merges; the official Merge reference documents results "higher than 1.0" without bound), so a non-finite `Yf` is treated identically. Outcome state: **PROPOSED** (§7 D1b) to map to `unresolved` with a per-pair `non-finite input` cause, because the plan's enumerated state list (plan line 94) contains no non-finite state. Clamping NaN/Inf into a byte would silently corrupt evidence and is forbidden.

**S5 Clamp then quantize (the only rounding/saturation in the pipeline).** To guarantee no overflow occurs **before** rounding, clamping happens in the float domain first:

```
Yc = min(max(Yf, 0.0f), 255.0f)      // float32 clamp; NaN never reaches here (S4)
Y8 = saturate_cast<uchar>(cvRound(Yc))
```

This order is deliberate: `cvRound` of an out-of-int-range float is implementation-defined (hardware `cvtss2si` overflow sentinel), so a large HDR `Yf` (e.g. 1e6 after additive merges) must be clamped to ≤ 255 *before* any float→int conversion. `cvRound` then sees only values in [0, 255] and its rounding mode is fully specified:

- `cvRound` uses the hardware float→int conversion with the current rounding mode; on the pinned x86-64 SSE2 baseline this is **round-half-to-even** (banker's rounding), e.g. `94.5 → 94`, `95.5 → 96`. This is a documented consequence of the pinned build flags (`-DCPU_BASELINE=SSE2 -DCPU_DISPATCH=""`, `-fno-fast-math -ffp-contract=off` / `/fp:strict`), not an invented tolerance.
- Negative `Yf` (possible from negative RGB after filters or negative-weight convolutions) saturates to **0**; `Yf > 255` (overbright/HDR) saturates to **255**. Saturation applies to the DIS/descriptor buffers only; the untouched float donors (§1.3) keep the true values, and the eventual host output is float so no output clamping occurs (plan §4.1 item 3).
- The saturating cast is the OpenCV-documented `saturate_cast<uchar>` behavior; implementers must not substitute `std::clamp(round(...))`, `+0.5` truncation, or float templates, because these change half-integer outcomes and would change every field.

**S6 Buffer assembly.** The 640×360 `Y8` values are written into one packed, continuous `CV_8UC1` `cv::Mat` per frame (never wrapping host row buffers — Nuke `Row` storage is per-row and must be copied to satisfy `calc`'s `isContinuous()` assertion, dis_flow.cpp lines above). Target and Source frames of a pair are two such Mats; `calc(TargetY8, DonorY8, flow)` per engine contract line 119 (`flow.calc(target, b[j])` — backward field, applied as `remap(donor, x+fx, y+fy)`).

**Evidence estimator input (finding 5).** All analysis evidence — appearance descriptor correlation, tile scores, and the T10 residual statistics — reads the same stored `Y8` proxy luma (as float32 0–255 values), i.e. the identical samples DIS consumed. No estimator may read the pre-quantization `Yf`. **PROPOSED** (§7 D3).

## 6a. Channel presence vs numeric values vs interpretation (T01a result)

T01a consulted the official Foundry sources listed in §0. Findings, separated as required:

**Channel presence** (mechanical, per S1): the `ChannelSet` decides what exists. NDK dev guide: "Attempts to fetch channels from Iops that do not have these channels result in zeroes" — a *missing* channel fetched anyway yields zeros; it is never evidence that alpha is meaningfully 0. Presence is the only universally well-defined fact.

**Numeric row values** (mechanical): `Row` buffers are per-channel float32 arrays the upstream `engine` wrote; `Iop::get` docs warn buffers may be cached/reused pointers. Values are whatever the graph produced — used verbatim by S3, never repaired, never zero-replaced, never unpremultiplied. No invariant connects RGB to A at this boundary.

**Interpretation** (convention, not invariant): the official evidence establishes premultiplication as Nuke's documented *convention*, and simultaneously proves it is *not an enforced invariant*:

- Merge reference: "When using most of the available merge algorithms, Nuke expects premultiplied input images" — expectation of the caller, not a guarantee about the data.
- Premult/Unpremult node references: these nodes exist specifically because inputs may be unpremultiplied; the docs state "Merge nodes in Nuke expect premultiplied images ... if your input images are unpremultiplied" use Premult first.
- Read reference: the `premultiplied` knob normalizes *file* premultiplication into working-space premultiplication at decode only. An upstream straight image with alpha, a `plus` merge (A+B, unbounded, documented "pixel values higher than 1.0"), an offset grade outside a premult sandwich, or an additive/emissive pass with A=0 and RGB>0 all arrive at an Iop boundary violating the premult relation.
- NDK dev guide `engine()` examples show arbitrary float writes; `Iop::blending_shader` defaults to premultiplied-over, again a consumer-side assumption.

**Therefore: interpretation is flag- and graph-dependent, not invariant, and a single observation could not establish universal semantics** — one measured tree proves only that tree. Arbitrary 2D inputs cannot be classified at the row boundary from values alone (a straight soft-edge pixel and a premultiplied soft-edge pixel differ numerically; an additive glow is indistinguishable from a bad premult). M1 accordingly does not classify; it declares a convention and never corrects RGB from alpha.

**Proposed M1 behavior (D1 resolution):** treat presented RGBA as **premultiplied-by-convention**: apply S3 luma to the RGB values exactly as presented, never divide by alpha, never multiply, never zero-replace RGB where A=0. Consequences, deliberately chosen:

- **Zero-alpha nonzero RGB** (additive/emissive channels, upstream `plus`): contributes its luma to the DIS/evidence buffers (motion of a glow is real motion) and keeps its exact RGB in the render donors. It is never silenced, never unpremultiplied, never treated as corruption. This differs from plan §4.1 item 2's phrase "transparent premultiplied pixels therefore contribute zero": that sentence describes true premultiplied pixels (RGB=0 when A=0); a zero-alpha nonzero RGB pixel is not a premultiplied-transparent pixel and its nonzero RGB contributes. Recorded here so T04 reviews the reading explicitly.
- **Ambiguous soft edges** (0<A<1, straight-vs-premult unknown): luma uses presented RGB either way; the two conventions differ numerically at such pixels only. As a motion estimator this is acceptable ambiguity; it must never be silently resolved.
- **Unknown primaries / working space**: S3's Rec.709 weights apply to whatever working space the script declares. If the declared working space primaries are non-Rec.709 (e.g. Rec.2020 via project settings), the weights are technically inexact; M1 does not detect primaries (plan §4.1 item 1 forbids invented color-management detection). The record header (engine contract line 173) stores the identity of the working-space declaration so any change invalidates, rather than guesses. **PROPOSED:** luma-weight mismatch is accepted as estimator approximation, never silently corrected.
- **Missing alpha** (D2): luma uses no alpha term (S3), so a missing alpha channel does not block analysis. **PROPOSED resolution:** accept; R/G/B presence remains required (S1). Missing alpha removes the ability to even record the premult relation, so the record header stores `alpha=absent` explicitly.

**Where values go (analysis vs stored/rendered), precisely:** the quantized `Y8` exists only in analysis (DIS input, descriptors, tiles); the exact float RGB and A row values are the only thing stored/copied into render donors and the only thing `reconstruct` consumes; alpha participates only in the donor blend weights as rendered (transparent black outside bbox per S2), never in luma. No quantized value ever reaches output pixels.

**Rounding/precision contingency:** S5's round-half-to-even and the clamp-before-round order are consequences of the pinned build policy (`-ffp-contract=off` / `/fp:strict`, SSE2 baseline). If T04/T07's final build policy changes rounding mode or vectorization, S5's exact byte outputs are contingent on that policy and this contract must be re-affirmed against the recorded effective compiler flags before T15–T17 pixel gates.

**Bounded later host proof gate (no runtime now):** D1's convention claim is completed by a bounded observation task **T01b** (owner: Researcher, executed only under the full testing-agent rules): four representative cases, each asserted against fresh observed state — (1) Read of a known premultiplied EXR with soft alpha edge; (2) Read of a straight-alpha source with `premultiplied` knob off, 0<A<1 edge; (3) additive pass with A=0, RGB>0; (4) `plus` merge producing RGB>1. Pass = observed row values confirm the convention behavior assumed here in each case; Fail = any case contradicts S3/S5 assumptions → return for r3 before implementation. A single observation establishes nothing universal; the four cases bound the failure modes this contract actually depends on.

## 3. Worked numerical expectations (documented, not executed)

Pixel-level (linear working-space, premultiplied; `cvRound` half-to-even):

| Premultiplied RGB (A=1 unless stated) | `Yf` (exact float) | `Y8` | Note |
| --- | --- | --- | --- |
| (0.2, 0.4, 0.6) | (0.04252+0.28608+0.04332)×255 = 94.8399… | 95 | mid-range, round-half-to-even irrelevant |
| (0.5, 0.5, 0.5) | 127.5 | 128 | half case: nearest-even → 128 |
| (1.0, 1.0, 1.0) | 255.0 | 255 | white saturates exactly at the boundary |
| (−0.1, 0, 0) | −5.3661 | 0 | negative premult RGB: donor keeps −0.1, DIS buffer sees 0 |
| (1.5, 1.5, 1.5) | 382.5 | 255 | overbright clamps in DIS buffer only |
| (0.8, 0.6, 0.2), A = 0 (additive pass) | (0.17008+0.42912+0.01444)×255 = 156.51 | 157 | zero-alpha nonzero RGB per §6a: luma **contributes** (emissive motion); donor keeps exact RGB and A=0; nothing replaced |
| any NaN / ±Inf component | non-finite | pair rejected (S4) | never quantized |

Geometry-level (worked, symbolic arithmetic only):

- Full format 1920×1080 → 640×360: ratio 3.0 exactly in both axes. Proxy pixel center (u+0.5, v+0.5) maps to full-res center (3(u+0.5), 3(v+0.5)); the area filter averages the source rectangle whose corners are the projections of the proxy pixel's edges. At exact-integer ratios the box filter covers exactly 3×3 source pixels — the expected luma of a uniform 3×3 block of value Yf is Yf, so quantization error is bounded by the S5 half-step.
- Non-integer ratio example: full width 2048 → 640 = 3.2. Proxy column u averages source columns over [3.2u, 3.2(u+1)); the filter weight pattern shifts per column. This is the FFmpeg `flags=area` equivalence boundary (plan §4.1 item 6): the contract requires the same box filter, and FFmpeg evidence calibrates only the prototype decode path, never this conversion.
- Nonzero origin example: Target bbox (100, 50, 740, 410) inside full format 1920×1080. Translation before sampling: full-res coordinate = origin + bbox-relative coordinate; proxy pixel (u,v) samples centered at (100 + 3(u+0.5) − full-format-x(), 50 + 3(v+0.5) − full-format-y()) with `Format::x()/y()` from `DDImage/Format.h`. Pixels outside the bbox are transparent black (S2). The flow field is defined on the 640×360 proxy grid regardless of bbox placement; the §4.3 inverse translation applies it on the full grid.
- Fine band 960×540 from 1920×1080: ratio 2.0, same construction; a fine-band DIS call would need its own pair of `Y8` buffers at 960×540 (memory per plan §4.3: `2 × 7 × F × 4` covers the float raw proxies; the two additional `F`-sized `Y8` planes, 2 × 7 × 518,400 bytes in-window, are an analysis-scratch class T02 must include — **flagged to T02 owner**, not silently assumed free).

Field-level expectations (later finite host observations, not predictions to tune on):

- Static pair (identical frames): DIS output is not guaranteed identically zero (variational refinement and patch search operate on quantized data); the contract records **no** zero-field assertion. Verification is via T15–T17 pixel/donor-provenance checks, not a threshold invented here.
- Field magnitude is in **proxy pixels**: `flowMat *= 1 << finest_scale` (×2) already applied by `calc`; the render-time upscale to full proxy resolution scales by the geometry ratios (engine contract line 120).

## 4. Common coordinate grid, differing dimensions and PAR

### 4.1 Grid

All geometry (format, bbox, origins, view, proxy) is taken from one `OutputContext` per Target and per Source donor request; proxy and view come from that context (plan §4.1 item 5). The common grid is the 640×360 analysis proxy (and 960×540 fine band); every flow vector, descriptor coordinate and bbox offset is expressed on that grid before any render-time scaling.

### 4.2 Supported / unsupported (exact rational predicate, plan §4.1 item 5)

Let Target display aspect `DAT = (Tw·PARx_T)/(Th·PARy_T)` reduced to lowest rational terms, likewise Source. Supported iff reduced `DAT_T == DAT_S` exactly (integer/rational comparison; no tolerance). Dimensions may differ freely; PAR may differ iff display aspect still matches.

| # | Target | Source | Verdict | Reason |
| --- | --- | --- | --- | --- |
| G1 | 1920×1080, PAR 1:1 | 1280×720, PAR 1:1 | supported | both 16:9 reduced |
| G2 | 1920×1080, PAR 1:1 | 960×540, PAR 2:1 | supported | both 16:9 reduced (960·2)/(540·1) = 32/9? — no: (960·2)/(540·1) = 1920/540 = 32/9 ≠ 16/9 ⇒ **unsupported, `geometry error`** |
| G2′ | 1920×1080, PAR 1:1 | 960×540, PAR 1:1 | supported | both 16:9 |
| G3 | 1920×1080, PAR 1:1 | 1920×1080, PAR 2:1 | unsupported, `geometry error` | 16:9 vs 32:9 |
| G4 | 1440×1080, PAR 4:3 (display 4:3·(1440/1080)=16:9) | 1920×1080, PAR 1:1 | supported | 1440·4/(1080·3) = 16/9 = 1920/1080 reduced |
| G5 | 1920×1080 PAR 1:1 | 1920×1082 (2-row pad, PAR 1:1) | unsupported, `geometry error` | 960/541 reduced ≠ 16/9; no tolerance |
| G6 | any | either axis < 12 px at proxy | unsupported, `geometry error` | DIS `StsBadSize` guard (§1.2); unreachable at fixed proxies, kept as a precondition |

(G2 is kept in the table as an explicit worked example of the reduction arithmetic: PAR 2:1 on 960×540 is *not* display-16:9. G2′ is the supported counterpart.)

PAR is ignored for the proxy mapping itself (area resampling treats pixels as squares, as FFmpeg `scale=…:flags=area` does) but preserved in output metadata (plan §4.1 item 4).

### 4.3 Bounds offsets and flow translation

Proxy-space flow `(fx, fy)` at proxy pixel (u,v) maps to full proxy-resolution coordinates as `X = u + fx·Sx`, `Y = v + fy·Sy` where `Sx, Sy` are the render-time upscale ratios (plan §3.2 step 8; the prototype's uniform ×2 is the special case). If the sampled region's origin was nonzero (bbox or format origin), the donor sampling position is the translated full coordinate *including* the same origin that was applied at S2, so donor and Target remain registered on the common grid. Flow is never translated by bbox origin — the origin translation happened before proxy sampling — it is only scaled by `Sx, Sy`.

## 5. Proven vs proposed register

**Proven (cited):**

1. DIS input must be `CV_8UC1`, same-size, continuous; flow `CV_32FC2` — `dis_flow.cpp` `calc` assertions (§1.2).
2. Mandatory uint8 quantization; half-to-even rounding on the pinned SSE2 build — `cvRound`/`saturate_cast` semantics under pinned flags (§3 S5).
3. Negative/overbright saturation to 0/255 in DIS buffers only — `saturate_cast<uchar>` + plan §4.1 item 3 (§3 S5).
4. MEDIUM preset parameters and ×(1<<finest_scale) output scaling — `DISOpticalFlow::create` and final lines of `calc` (§1.2, §3).
5. Fixed-8-stripe reproducibility with spatial propagation; OpenCL path unreachable via `cv::Mat` — `dis_flow.cpp` comments and `CV_OCL_RUN` gate (§1.2).
6. Channel constants and `Format::x()/y()/w()/h()` origin API — installed `DDImage/Channel.h`, `DDImage/Format.h` (§2 S1, §4.3).
7. Exact rational aspect predicate and supported/unsupported matrix — plan §4.1 item 5 (§4.2).
8. Flow direction and remap form — engine contract line 119 (§2 S6).
9. T01a: premultiplied is Nuke's documented input convention, not an enforced row invariant — official Merge/Premult/Unpremult/Read references and NDK 2D architecture guide (§6a).
10. T01a: missing channels fetched from Iops yield zeroes; Row buffers are arbitrary per-channel floats — NDK dev guide, `Iop::get` reference (§6a).
11. Clamp-before-round necessity: `plus` merges are documented unbounded ("pixel values higher than 1.0") and finite float32 terms can sum to Inf — official Merge reference + S4 (§2).

**Proposed (requires reviewer/plan acknowledgment, marked in text):**

- P-a: empty flow input Mat, no temporal prior (§1.2).
- P-b: `remap` `INTER_LINEAR` + `BORDER_CONSTANT` transparent out-of-bounds (§1.3).
- P-c: descriptors/tiles/residuals consume the quantized `Y8` values (§1.1, §2).
- P-d: non-finite pair → `unresolved` with `non-finite input` cause (§2 S4).
- P-e: fine-band 960×540 `Y8` planes are an additional analysis-scratch class charged to T02 (§3).
- P-f: missing-alpha interpretation (§7 D2).

## 6. Unknown metadata and unobservable interpretations

If the script's declared working space / color interpretation cannot be grounded against a cited host API, conflicting-interpretation detection is **UNVERIFIED/BLOCKED**, not claimed (plan §4.1 item 1, restated here verbatim in force). This contract invents no color-management API and reads no viewer/LUT state. The adapter declares the assumption it relies on in the record header (engine contract line 173) so any later conflict is an `identity changed` invalidation.

## 7. Unresolved decisions and named prerequisites

| ID | Question | Status | Resolution owner | Pass | Fail |
| --- | --- | --- | --- | --- | --- |
| D1 | Are colors presented at the 2D `Iop`/`Row` boundary premultiplied or straight? | **RESOLVED-as-convention (T01a, §6a).** Official Foundry docs establish premultiplied as the documented convention (Merge reference) and prove it is not an invariant (Premult/Unpremult nodes exist; `plus` unbounded; arbitrary Row writes). No universal classification is possible from row values | Convention recorded; bounded observation gate **T01b** (four representative cases, Researcher, full testing rules) verifies before T15–T17 | T01b cases confirm §6a assumptions | Any contradicting case → r3 before implementation; §4.1 item 1's UNVERIFIED/BLOCKED rule applies to any *detection* claim (none is made) |
| D1b | State name for non-finite input pairs (S4) | Open — plan state list has no entry | Plan reviewer + explicit user-visible plan revision | State added or `unresolved`-with-cause accepted in r3 | Implementation blocked on pairs containing NaN/Inf |
| D2 | Missing alpha channel | **RESOLVED-as-proposed (§6a):** accept; luma has no alpha term; header records `alpha=absent`; R/G/B presence still required (S1) | T04 independent review of this contract | Accepted in r3 | Reviewer rejects → fall back to `unsupported channel` |
| D3 | Descriptor/tile/residual input = quantized `Y8` (P-c) | Proposed | T04 independent solution review of this contract | Accepted in review | Re-specify from unquantized luma with explicit float buffers; memory formula changes |
| D4 | `remap` border mode P-b | Proposed | T15–T17 fixture verification (transparent/negative/overbright) | Fixtures confirm blend behavior | Change border policy with new review |
| D5 | Fine-band `Y8` scratch accounting (P-e) | Proposed | T02 memory contract owner | Formula includes the planes | Memory DONE criteria fail if unaccounted |

## 8. PASS / FAIL statement

**PASS condition:** §1–§4 constitute an executable conversion definition: buffer types and lifetimes (§1), step-by-step conversion with finite-outcome handling (§2 S1–S6), worked pixel and geometry expectations (§3), grid/PAR/offset rules with supported and unsupported examples (§4), each cited to pinned OpenCV 4.12.0 source, installed NDK headers, or the hashed plan/contract documents, and the evidence estimator's input defined (§2). Open items are enumerated with named owners and pass/fail conditions (§7), not left as implementation freedom.

**FAIL condition:** any fact marked open in §7 (D1b; D3–D5) that blocks a step of §2 without its prerequisite resolved; additionally, a contradicting T01b observation reopens D1. The contract then reports the named bounded prerequisite and its pass/fail conditions above and implementation of the affected step does not proceed. Verification of §3's numeric expectations and P-b/D4 behavior remains with later finite host observations (T15–T17); nothing in this document is verified by execution here.
