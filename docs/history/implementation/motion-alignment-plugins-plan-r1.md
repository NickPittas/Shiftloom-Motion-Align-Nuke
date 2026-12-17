# Motion Alignment shared engine and native plug-ins — plan revision 1

**Status:** READY FOR INDEPENDENT REVIEW ONLY. This revision is not USER APPROVED and has not been dispatched for feature implementation.  
**Planner:** Kimi 3.1, Planner role only.  
**Priority:** Milestone 1 is the shared engine plus native Nuke **17.1** plug-ins on Linux and Windows. Nuke 17.0, After Effects, and Shiftloom integration remain downstream. Missing later-host SDKs do not block Milestone 1.  
**Approval gate:** T04 independent review and T05 explicit user approval of this exact revision must precede T06–T15. Any substantive scope, execution-order, DONE, or FAIL change requires a new revision and new explicit user approval.

## 1. Product contract and bounded scope

### 1.1 Terminology and output

- **Source** always means the **GENERATED** image input, including a Shiftloom generation version. Prototype variables named `source` sometimes meant the original; that terminology is not carried into the product.
- **Target** always means the **ORIGINAL** reference input.
- The output has Target timing, frame count, frame rate, pixel aspect, format, bounding geometry, and coordinate origin. Its pixels come only from one Source donor or two motion-warped Source donors.
- Target pixels are analysis/reference data only. Target imagery, Target alpha, and Target auxiliary channels must never be rendered into the output. The reconstruction API does not accept a Target pixel buffer, making this a structural constraint rather than a convention.
- The accepted Python/OpenCV result is a finite YUV420 job. It is evidence for matching, exposure fitting, reconstruction, and residual assessment, not evidence of native host alpha, HDR, arbitrary-channel, or floating-point parity.

### 1.2 Milestones

1. **M1 — Nuke 17.1 first:** deterministic shared C++17/OpenCV engine, offline verification CLI, and two native NDK two-input `Iop` plug-ins, one Linux binary and one Windows binary. Nuke 17.1v2 on Mustafar and Kamino-3 is the preferred same-release cross-platform host check; local/Mustafar v1 and Mustafar v3 are scoped compatibility checks.
2. **M2 — Nuke 17.0:** separate Linux and Windows build and real-host rows. Each missing SDK/toolchain is an individual blocker.
3. **M3 — After Effects 26.5 Windows:** native SmartFX `.aex` with PiPL, not OpenFX. There is no Linux After Effects host and no Linux AE deliverable.
4. **M4 — Shiftloom standalone:** reuse the same engine and the same Source/Target contract in the standalone workspace and compositor node. This surface is deferred until its integration contract and applicable UI approval are confirmed.

### 1.3 Necessary controls, without UI layout design

Only these product controls and their host-required input selectors are in scope:

- **Analyze:** starts full-Target-range asynchronous analysis in a legal host execution context.
- **Abort:** requests cooperative cancellation and preserves the last complete valid analysis; partial work is never committed.
- **Per-frame flags:** automatic state (`direct`, `direct candidate`, `single warp`, `two-frame reconstruction`, `cut`, `hold`, `mixed`, `unresolved`, `fine-check rejected`, `shot mismatch`, `clamped manual`) plus a persistent per-frame `reviewed` flag and review readout of donors, method, and residuals.
- **Manual override and slip:** a keyable/per-frame integer offset applied to the automatic donor index or indices, restricted to the matched Source shot. Zero is a valid manual value. Out-of-range values clamp at the matched-shot boundary and set `clamped manual`; they never cross a cut.
- **Return to auto:** removes the current Target frame's manual override and restores its stored automatic decision.
- **Review:** exposes the current frame's generated-only result and its stored flags/donors/residuals. It never composites Target imagery into the result.

Nuke knobs and AE effect parameters use the hosts' ordinary native presentation. This plan chooses no panel layout, viewer layout, icons, or standalone UI. No threshold-tuning controls, cadence control, crop control, or new estimation mode is added.

### 1.4 Explicit exclusions

- No editing of the concurrently active editor workflow surface in M1–M3; all new code is under `plugins/motion_alignment/`.
- No changes to original or generated media, no editorial playback restrictions, and no generation-version invalidation. Analysis invalidation is internal correctness state for this effect only.
- No hardcoded fixture frame indices, shot positions, donor indices, method counts, or user-reported indices in product code or persisted defaults.
- No requirement that every Target instant have existed as a direct Source frame. Acceptance is based on every-frame residuals and review, including synthesized fractional-exposure results.
- No OpenFX AE implementation, no AE layer-duration mutation, no implicit network/farm cache, no global OpenCV installation requirement, and no publication or release.

## 2. Accepted evidence and decisions already supported

### 2.1 Requirements and prototype evidence

Read first: `docs/design/revision-02-requirements.md`. Generated assets remain independently editable, review requires synchronized timing/geometry/color interpretation, originals are preserved, and standalone UI remains subject to its approved proposal.

Only these media-analysis sources were used:

- `/mnt/Dagobah/Projects/Retime/Frame-match-review-gXLgay/code/match_frames.py`
- `/mnt/Dagobah/Projects/Retime/Frame-match-review-gXLgay/code/check_matches.py`
- `/mnt/Dagobah/Projects/Retime/Frame-match-review-gXLgay/code/known_answer.py`
- `/mnt/Dagobah/Projects/Retime/Motion-repair-VcAJXG/code/phase.py`
- `/mnt/Dagobah/Projects/Retime/Motion-repair-VcAJXG/code/repair.py`
- `/mnt/Dagobah/Projects/Retime/Motion-repair-VcAJXG/code/validate.py`
- `/mnt/Dagobah/Projects/Retime/Motion-repair-VcAJXG/frame-audit.csv`

Accepted evidence:

- The initial comparison covers all **747 Target × 713 Source = 532,611** visual pairs, reciprocally, with two disjoint spatial samples. A second-resolution fine check and forward/backward interval recheck are independent gates.
- Shot-local background suppression limits descriptor neighborhoods at strong cuts; cuts do **not** restrict initial cross-clip candidates. A maximum-support increasing chain removes contradictory anchors without assuming cadence.
- Fractional exposure is fitted independently for each generated frame on neighboring original-reference intervals. Reconstruction uses Target-guided OpenCV **DIS MEDIUM** flow and remaps Source pixels into Target coordinates. Candidates are direct, one warped donor, or two warped donors blended at the fitted exposure fraction.
- Accepted method accounting is **640 prior direct matches + 14 direct candidates + 61 single warps + 32 two-frame reconstructions = 747**. These counts describe the accepted YUV420 reference result; they are not a claim of native host parity.
- The audit contains **44 user-reported frames, including nine earlier accepted frames**. They are a blind post-check set only. Product analysis and tuning use all frames and never contain that list.
- In accepted zero-based evidence, **Target 533 uses generated donor G508**, correcting a previous cross-cut choice; **Target 534 is the first frame of the new shot**. These are post-check facts, not product constants.
- `known_answer.py` supplies a synthetic deletion/duplication/compression fixture: no false accepted matches, more than 65 accepted of 75, and deleted frames unresolved. It is a verification oracle, not a product fixture embedded in the engine.
- `validate.py` assesses decoded full-frame spatial detail and adjacent-frame temporal error on offset samples, weighted by motion and edge detail, and compares cut transitions. Product residual assessment likewise covers every frame, including direct matches and holds.

### 2.2 Reuse inspection

Inspected bounded sources:

- `vendor/effectcraft-effects/src/analysis_cache.rs`: content comparison on lookup, owned source text, immutable `Arc` values, duplicate-fill handling, poison-tolerant locks, and a nine-entry clear-on-overflow bound.
- `vendor/effectcraft-effects/src/warp_stab.rs`: hidden persisted analysis and analysis key, immutable render plans, and generated-image warping.
- `vendor/effectcraft-gpu/src/fx_warp.rs` and `shaders/fx_warp.wgsl`: existing warp dispatch/sampling infrastructure.
- `/home/npittas/.cargo/git/checkouts/effectcraft-94cd5c2ee1a609f7/1fc85a0/crates/raster/src/flow.rs`: hierarchical SAD **block matching**, sub-pixel parabola fitting, and vector median filtering.
- The same pinned crate's `src/warp.rs`: f32 premultiplied RGBA bilinear/bicubic sampling and warp conventions.
- `licenses/effectcraft-c20c1f15-LICENSE-MIT`, `licenses/effectcraft-c20c1f15-LICENSE-APACHE`, and `vendor/effectcraft-effects/Cargo.toml`: MIT OR Apache-2.0 with notice obligations.

Decision: selectively reuse cache/identity and sampling ideas only where their exact semantics fit. EffectCraft block flow is **not** DIS and is not a validated replacement. It must not silently replace DIS MEDIUM. Any replacement of DIS, border behavior, interpolation, or blend arithmetic requires the parity evidence in T02 and independent approval; otherwise the engine calls the pinned OpenCV DIS MEDIUM implementation directly. M1 does not modify vendored EffectCraft.

### 2.3 Host and toolchain inventory

- Local Linux: `/opt/Nuke17.1v1` has `include/DDImage`, `libDDImage.so`, and `cmake/NukeConfig.cmake`. `ddImageVersionNumbers.h` declares `DDImage_ABI_17_1_1`; `ndkVersionNumbers.h` declares `Ndk_ABI_17_1_1`.
- Mustafar verified inventory: `/opt/Nuke17.1v1`, `/opt/Nuke17.1v2`, and `/opt/Nuke17.1v3` each have `include/DDImage`, `libDDImage.so`, and `cmake/NukeConfig.cmake`, with the same `Ndk_ABI_17_1_1` tag. Runtime equivalence between minor releases is untested and must be observed separately. Subsequent verified inventory may refine this evidence without broad rediscovery.
- Mustafar/local toolchain evidence: GCC 16.2.1 and CMake 4.5.1; no configured GCC 11.2.1. The installed NDK guide requires GCC 11.2.1 **or compatible**, C++17, libstdc++, and `_GLIBCXX_USE_CXX11_ABI=1`; it documents Nuke itself as built with GCC 11.2.1. GCC 16.2.1 therefore needs qualification, not an assumption of support.
- Kamino-3: `C:\Program Files\Nuke17.1v2`, `cmake/NukeConfig.cmake`, and `DDImage.lib`; VS2022 `vc143` 14.44.35207 and CMake 3.31.6. Nuke 17.1v2 is also available on Mustafar, making v2 the ideal same-release Linux/Windows check.
- No standard Nuke 17.0 host/SDK exists in the inspected local Linux, Mustafar, or Kamino install roots. `/usr/local/Nuke/17.0` contains only site BorisFX plug-ins. Later verified evidence may change this inventory.
- After Effects 26.5 is installed on Kamino-3 Windows; the designated AE SDK was not found. SDK acquisition and redistribution terms are a bounded prerequisite. No agent accepts Adobe or other agreements on the user's behalf.

## 3. Implementation contract

### 3.1 New file surface

M1 uses only this new subtree; existing `src/`, `vendor/`, and editor-workflow files are out of scope:

```text
plugins/motion_alignment/
  CMakeLists.txt
  cmake/Dependencies.cmake
  cmake/Nuke.cmake
  engine/MotionAlignment.h
  engine/Analysis.cpp
  engine/Reconstruction.cpp
  engine/Persistence.cpp
  engine/Cache.h
  cli/MotionAlignCli.cpp
  nuke/MotionAlignNuke.cpp
  nuke/Plugin.cpp
```

M2 may add only `nuke/Nuke170Compat.h` and minor-specific CMake branches after T16. M3 may add only `cmake/AfterEffects.cmake`, `after_effects/MotionAlignAE.cpp`, `after_effects/MotionAlignAE.h`, `after_effects/MotionAlignPiPL.r`, and `after_effects/MotionAlignAE.rc`. M4 file names must be resolved by T25 before implementation.

`MotionAlignment.h` defines locale-independent clip/geometry metadata, premultiplied linear RGBA frame views with explicit strides, immutable `AnalysisResult`, per-frame `Decision`, cancellation/progress callbacks, and bounded `AnalysisLimits`. Analysis accepts Source and Target frames. `reconstruct` accepts only Source donor views, a decision, and Target **metadata**. `assessResiduals` is a separate analysis/audit API that may read Target pixels but is never called to produce output pixels.

### 3.2 Deterministic analysis pipeline

1. **Normalize metadata, not editorial content.** Record each input's first/last frame, fps as an exact rational, pixel aspect, bbox/format, proxy scale, view, color interpretation, and content/topology identity. Convert host rows to canonical premultiplied linear RGBA. Analysis proxies are 640×360 grayscale area-resampled; the independent fine pass is 960×540. Full-resolution render buffers remain native precision.
2. **Stream descriptors.** Compute Target and Target-shot-local mean-subtracted motion, innovation, and detail fields with the accepted Gaussian sigmas (1.3/1.4) and clipping limits (22/7/12). Use the two disjoint interleaved samples from `match_frames.py`; normalize each row and combine fields as `.40/.40/.20` per sample, then average samples.
3. **Evaluate every pair in bounded tiles.** For 32×32 Target/Source tiles (or a smaller final tile), evaluate every initial pair in deterministic row-major order. Maintain best/runner-up, reciprocal best, both sample winners, and ordered top-five correlation/appearance candidates. Recompute a needed interval tile rather than retaining the full matrix. No Source frame is omitted by cadence, cuts, early termination, or a top-K prefilter. Persist a counter proving `N_target × N_source` initial comparisons; interval rechecks are additional counters.
4. **Select anchors and recheck intervals.** Apply reciprocal agreement, both-sample agreement, margin `>.02`, score `>.35`, the maximum-support strictly increasing chain, then forward and backward interval sweeps with the accepted local uniqueness and `.025`/`.015` margins. Use stable earlier-index tie-breaking. Do not impose a cadence or one-to-one requirement on holds.
5. **Run the independent fine check.** At 960×540, compare high-pass clipped detail against the selected donor and Source candidates ±3 frames. A selected candidate not ranked first becomes `fine-check rejected`, never a verified match. Fallback display donors remain explicitly unverified.
6. **Fit fractional exposure.** For each Source frame, use top-five similarity and top-five low-resolution appearance candidates plus adjacent Target intervals. Fit `alpha` by least squares against Target `i → i+1`, clamp to `[0,1]`, and minimize the accepted capped residual. Stable candidate order and arithmetic order are versioned. Exposure is an estimate, not proof that a Target instant existed in Source.
7. **Match shots before repair.** Detect Target and Source transitions independently and establish ordered shot correspondence. A count/order mismatch sets `shot mismatch` on affected frames and disables automatic cross-boundary reconstruction. It does not abort unrelated unambiguous shots.
8. **Choose generated-only reconstruction for every Target frame.** Preserve a verified direct match when its general residual/status gates pass. Otherwise evaluate same-shot direct, one-warp, and eligible two-warp candidates using Target-guided DIS MEDIUM at analysis resolution, the accepted `1.01` one-warp and `1.02` two-warp penalties, stable candidate ordering, and motion-weighted feature error. Upscale flow with independent X/Y geometry ratios; remap with linear interpolation and `BORDER_REFLECT_101` semantics. Warp both donors into Target coordinates before blending.
9. **Assess every frame.** Store spatial detail and adjacent-frame temporal residuals, transition positions, method, donor(s), exposure/blend weight, match/fine status, shot identity, and review state for every Target frame, including unchanged direct matches, cuts, and holds. T01 defines numeric residual/review thresholds from all-frame evidence before implementation.

### 3.3 Cuts, holds, mixed frames, and safe fallback

- **Cut:** Target cut positions are preserved exactly. Automatic donors cannot cross the matched Source shot boundary. Target 533/G508 and Target 534/new-shot behavior is checked only during the blind post-check.
- **Hold:** repeated Target or Source frames may map many-to-one or one-to-many. Stable earliest-index ties are allowed; uniqueness/cadence is not forced. Residuals are still assessed on every held frame.
- **Mixed:** a frame fitting an inter-shot mixture is marked `mixed`; it is not promoted to a direct match and is not reconstructed by blending across shots. A same-shot candidate may be reviewed/manual. Shot-count or correspondence ambiguity remains `shot mismatch`.
- **Safe fallback:** if no verified automatic decision exists, use the nearest deterministic unverified Source donor within the matched shot, or the current Source frame when no shot correspondence exists. Mark it `unresolved`/`shot mismatch`, retain generated-only pixels, and require review. Never use Target imagery as a fallback and never silently label a fallback as a match.
- **Manual:** apply the slip to the stored automatic donor(s), clamp within the matched shot, preserve automatic warp/blend weights, and flag the override. Return-to-auto restores the exact stored automatic decision. Manual edits invalidate only affected output frames, not the all-pairs analysis.

### 3.4 Precision, alpha, geometry, and channels

- Engine arithmetic uses f32 pixels and f64 time/geometry/exposure. Compile with strict floating behavior: `/fp:strict` on MSVC and `-fno-fast-math -ffp-contract=off` on GCC. Disable OpenCL and variable parallel reduction order in the pinned OpenCV build; M1 uses deterministic single-thread engine scheduling while allowing independent host render instances concurrently.
- Nuke reads/writes native float rows. AE converts 8-bpc `[0,255]`, 16-bpc `[0,32768]`, and 32-bpc float nominal `1.0` correctly; 32-bpc negative and overbright Source values are preserved, while only final 8/16-bpc host writes clamp to their legal ranges.
- The canonical pixel form is premultiplied linear RGBA. Convert from straight host buffers where required, warp RGB and alpha with identical geometry, blend premultiplied values, and convert back only at the host boundary. Zero-alpha RGB is preserved where the host representation permits; no Target alpha is substituted.
- M1/M2 output channels are Source-derived RGBA/float channels only. Deep, motion-vector, arbitrary auxiliary, and host color-management parity are not claimed. Target supplies metadata/geometry, never pixel channels.
- Output bbox/format is Target's. Map Source and Target through explicit full-size format, bbox origin, proxy scale, pixel aspect, and pixel-center conventions. Incompatible aspect geometry is a visible analysis error, not a silent stretch/crop. Donor sampling uses Target coordinates and required one-pixel filter aprons; `_request` declares the complete donor bbox needed for random warp access.

### 3.5 Persistence, invalidation, concurrency, and bounded memory

- `Persistence.cpp` implements a versioned ASCII `MA1` record using classic-locale `std::to_chars` round-trip numbers. It stores algorithm/OpenCV versions, input identities and ranges, fps/time origins, geometry/color interpretation, compact candidates, shot mapping, and per-frame automatic decisions/residuals. It does not store the full all-pairs matrix, wall-clock time, host pointers, or machine-specific cache paths.
- Nuke stores the complete record in a hidden multiline knob and manual/review values in native keyable knobs so `.nk` save/reopen is sufficient. AE stores the same bytes in sequence data plus native params. Shiftloom persists the same bytes in the shot/generation provenance.
- Input content/topology, frame range, fps/time origin, geometry/proxy/view, color interpretation, algorithm version, or relevant setting changes invalidate the affected analysis key and Nuke/AE host caches. Manual/review edits affect only their frames. A newly completed analysis replaces the old one atomically; abort/failure leaves the old one intact.
- Analysis workers own immutable frame copies and never call host APIs. Host frame checkout and knob/parameter writes occur only in documented legal host callbacks. Rendering takes an immutable snapshot; `engine()`/Smart Render has no global mutable job state and is safe for concurrent and out-of-order frames.
- Reuse EffectCraft's full-content comparison, immutable shared values, and poison-tolerant locking where useful, but not FNV as proof of identity and not an unbounded cache. Cache keys compare the complete serialized content.
- Bounded limits: at most 16 proxy frames per input, 32×32 score tiles, two full-resolution Source donors plus one output per render instance, and two immutable parsed analysis entries per process. Descriptor storage is streamed/compact. T01 records a byte-budget formula; T08 and T09 report peak working memory. The complete full matrix and complete full-resolution clips are never resident.
- There is no shared farm cache or implicit disk cache. Separate processes/farm workers receive the persisted analysis and inputs and produce identical results independently.

### 3.6 Native host contracts

**Nuke 17.1/17.0:** a native C++ `Iop` with two node inputs, input 0 Source/generated and input 1 Target/original. Use `inputs(2)` and explicit min/max/test-input semantics. `Iop, Executable` supplies `beginExecuting()`, `execute()`, `endExecuting()`, `executable()`, `getFrameProgress()`, and `getFrameProgressMessage()` for full-clip analysis; the Analyze command invokes the host's `nuke.execute`/render-panel path and Abort also honors `aborted()`/`cancelled()`. Host checkout stays in execution/render callbacks; computation uses owned copies.

The verified 17.1 headers provide `split_input(int)`, `inputContext(int,int,OutputContext&)`, `inputAt(int,const OutputContext&,GenerateType)`, `OutputContext(const OutputContext&,double,int)`, `setFrame`, `_validate(bool)`, `_request(int,int,int,int,ChannelMask,int)`, `request(...)`, `engine(int,int,int,ChannelMask,Row&)`, `Row::get`/`writable`, `append(Hash&)`, `enableVaryingOutputHash()`, `cache()`/`cached(bool)`, and `_close()`/invalidation. T03 must produce the exact per-minor call sequence before implementation: two-donor time contexts and flattened input indices, Target and Source time origins, full random-access donor bbox plus filter apron, Target metadata bbox, varying output hash, host-cache key, and no writes from `engine()`. `isExecuteThreadSafe()` is false unless the reviewed contract proves every used callback safe. `set_out_channels` is limited to supported Source-derived RGBA.

**After Effects 26.5:** native SmartFX `.aex`/PiPL only. The effect sits on the Target layer; a Source layer picker selects the generated raw auxiliary layer or precomp, avoiding unintended time/effect evaluation. The plug-in never changes Target layer duration. T21 must identify the exact SDK-legal full-analysis checkout/schedule context before implementation. Full-clip host calls occur only there; workers compute on owned frames. Smart Pre-Render declares the current Target and one/two Source donor checkouts; Smart Render performs no undeclared arbitrary-time checkout. Sequence data is immutable per render, MFR has no shared mutable render state, and abort/progress/invalidation use the exact SDK callbacks. If a legal asynchronous full-analysis path cannot be established, AE is BLOCKED without affecting Nuke 17.1.

## 4. Build and real-host matrix

Every Nuke row has its own binary, build evidence, and real-host evidence. A matching ABI tag is not runtime evidence.

| Row | Host/binary | Available evidence | Build command after prerequisites | Required real-host result |
|---|---|---|---|---|
| N17.1-Linux | Native `.so` for Nuke 17.1 | Local v1; Mustafar v1/v2/v3; `DDImage_ABI_17_1_1`, `Ndk_ABI_17_1_1` | `cmake -S plugins/motion_alignment -B build/ma-n171-linux -DNUKE_ROOT=/opt/Nuke17.1v1 -DOpenCV_ROOT="$OPENCV_ROOT" -DCMAKE_CXX_COMPILER="$NUKE_CXX" -DCMAKE_BUILD_TYPE=Release && cmake --build build/ma-n171-linux --target ShiftloomMotionAlignNuke17_1 -j2` | M1 primary on v2 Mustafar and v1 local; v3 scoped. Analyze/abort/reopen/manual/concurrent/out-of-order, bbox/alpha/HDR, generated-only pixels, same map. |
| N17.1-Windows | Native `.dll` for Nuke 17.1 | Kamino-3 v2; VS2022 vc143 14.44.35207; CMake 3.31.6 | `cmake -S plugins/motion_alignment -B build/ma-n171-win -G "Visual Studio 17 2022" -A x64 -DNUKE_ROOT="C:/Program Files/Nuke17.1v2" -DOpenCV_ROOT="$OPENCV_ROOT" && cmake --build build/ma-n171-win --config Release --target ShiftloomMotionAlignNuke17_1` | M1 primary on v2 Kamino-3, compared with Mustafar v2. Same acceptance as Linux plus DLL dependency isolation. |
| N17.0-Linux | Separate native `.so` for Nuke 17.0 | No standard 17.0 host/SDK in inspected roots | Same CLI shape with `NUKE_ROOT="$NUKE170_LINUX_ROOT"` and separate `build/ma-n170-linux` | BLOCKED until real 17.0 SDK/host is supplied and exact minor API is reviewed; then full matrix behavior. |
| N17.0-Windows | Separate native `.dll` for Nuke 17.0 | No standard 17.0 install on Kamino-3 | Same generator with `NUKE_ROOT="$NUKE170_WIN_ROOT"` and separate `build/ma-n170-win` | BLOCKED independently of Linux until real 17.0 SDK/host is supplied and checked. |
| AE26.5-Windows | Native SmartFX `.aex` + PiPL | AE 26.5 installed; designated SDK not found | `cmake -S plugins/motion_alignment -B build/ma-ae265-win -G "Visual Studio 17 2022" -A x64 -DAE_SDK_ROOT="$AE_SDK_ROOT" -DOpenCV_ROOT="$OPENCV_ROOT" && cmake --build build/ma-ae265-win --config Release --target ShiftloomMotionAlignAE` | BLOCKED until T21. Then 8/16/32-bpc, 32768 white, float/HDR, alpha, legal checkout, pre-render declarations, MFR/abort/reopen/manual. |
| AE-Linux | None | After Effects Linux host does not exist | Not applicable | Not a feature blocker and never marked as a missing Linux deliverable. |

Offline engine build used by T07–T12:

```sh
cmake -S plugins/motion_alignment -B build/ma-cli -DSHIFTLOOM_MA_BUILD_CLI=ON -DOpenCV_ROOT="$OPENCV_ROOT" -DCMAKE_BUILD_TYPE=Release
cmake --build build/ma-cli --target shiftloom_motion_align -j2
```

Dependency packaging: T02 pins one OpenCV version and configuration per OS. Each plug-in carries private dependencies or statically links them with only the host entry points exported. Linux uses `$ORIGIN`-relative private lookup and an export map; Windows uses a private side-by-side folder and explicit exports. No global `LD_LIBRARY_PATH`, PATH mutation, host SDK redistribution, or OpenCV symbol interposition. Include OpenCV/EffectCraft and transitive notices. T02/T06 must identify and eliminate Nuke/AE/other-plug-in ABI collisions.

## 5. Ordered execution steps and gates

The numbers below are the exact execution order. A task starts only after its named predecessors and gates are complete. Research T01–T03 does not authorize implementation.

1. **Evidence/debug gate:** T01 algorithm and acceptance contract.
2. **Evidence/reuse gate:** T02 reuse, OpenCV, ABI, and license contract.
3. **Evidence/host gate:** T03 Nuke 17.1 exact API/async/minor contract.
4. **Solution review gate:** T04 independent review of r1 and T01–T03.
5. **User approval gate:** T05 explicit approval of this exact revision.
6. **Bounded prerequisite gate:** T06 dependency/toolchain qualification.
7. **Implementation gate:** T07 shared schema/persistence/CLI boundary.
8. **Implementation gate:** T08 deterministic analysis and residuals.
9. **Implementation gate:** T09 generated-only reconstruction/manual behavior.
10. **Implementation gate:** T10 native Nuke 17.1 adapters and both platform builds.
11. **Independent final review gate:** T11 exact M1 diff/commit review.
12. **Verification gate:** T12 offline representative evidence.
13. **Verification gate:** T13 Nuke 17.1 Linux real hosts.
14. **Verification gate:** T14 Nuke 17.1 Windows real host.
15. **Integration gate:** T15 M1 blind post-check and completion assessment.
16. **Bounded downstream prerequisite:** T16 Nuke 17.0 SDK/minor contracts.
17. **Implementation gate:** T17 Nuke 17.0 adapters/builds.
18. **Independent final review gate:** T18 exact M2 diff review.
19. **Verification gate:** T19 Nuke 17.0 Linux.
20. **Verification gate:** T20 Nuke 17.0 Windows.
21. **Bounded downstream prerequisite:** T21 AE SDK/terms/API/legal-context contract.
22. **Implementation gate:** T22 native AE 26.5 SmartFX.
23. **Independent final review gate:** T23 exact M3 diff review.
24. **Verification gate:** T24 AE 26.5 Windows.
25. **Bounded downstream prerequisite:** T25 Shiftloom integration and UI-approval contract.
26. **Implementation gate:** T26 Shiftloom standalone/compositor adapters.
27. **Independent final review gate:** T27 exact M4 diff review.
28. **Verification gate:** T28 Shiftloom standalone/compositor.
29. **Overall integration gate:** T29 per-row completion and blocker report.

No tests are authored during implementation. T12–T28 are live verification using real inputs and actual execution paths. Regression tests are later work only after the corresponding feature is complete and verified.

## 6. Bounded task checklist

### Evidence, solution review, and approval

- [ ] **T01: Freeze the algorithm and acceptance contract.**
  - **Purpose/owner:** Researcher (evidence only) produces one unambiguous engine contract; expected behavior is the accepted algorithm generalized without fixture constants.
  - **Scope/inputs/order:** Read only the seven evidence files in §2.1 and this plan. Produce `docs/implementation/motion-alignment-engine-contract-r1.md`. First task; no implementation or media reproduction.
  - **Actions:** Enumerate descriptor constants, stable ties, every-pair counters, fine/interval gates, exposure formula, DIS direction/remap/border, shot/cut/hold/mixed rules, residual formulas, memory byte formula, and numeric general residual/review thresholds derived from all 747 rows. Separate accepted YUV420 evidence from host requirements. Define the blind post-check protocol for 44 frames including nine earlier accepted.
  - **Verification owner:** Independent Reviewer checks every constant against the named source lines and checks that no reported index drives analysis/tuning.
  - **PASS/DONE:** Contract covers every Target frame, all-pairs 532,611 initial comparisons, all four method classes, shot mismatch, safe fallback, and numeric acceptance rules; no unresolved algorithm unknown remains for an implementer.
  - **FAIL/stop/escalation:** Any unbounded “tune later,” hardcoded reported frame, direct-existence requirement, or missing threshold returns to Researcher; disagreement is escalated to the independent reviewer, not discovered during implementation.
  - **Next gate:** T02.

- [ ] **T02: Decide reuse, pinned dependencies, ABI isolation, and notices.**
  - **Purpose/owner:** Researcher produces a component-by-component reuse/dependency decision; expected behavior is DIS parity with legal, collision-isolated packaging.
  - **Scope/inputs/order:** Only the vendored/pinned files in §2.2, official OpenCV package metadata for one selected version, and T01. Produce `docs/research/motion-alignment-reuse-r1.md`. No broad filesystem search and no agreement acceptance.
  - **Actions:** Record exact revisions/licenses/notices; choose reuse or small new implementation for content cache, bilinear remap, and persistence. Compare block flow versus DIS and state that no substitution occurs without deterministic quality/parity evidence. Pin OpenCV version/build options, strict floating/CPU dispatch/no-OpenCL settings, private Linux/Windows packaging, export lists, and all redistributed notices.
  - **Verification owner:** Independent Reviewer validates source/API/license evidence and the isolation design.
  - **PASS/DONE:** Every selected component has exact source/version/license, integration surface, and parity requirement; OpenCV configuration is reproducible and no host SDK files are redistributed.
  - **FAIL/stop/escalation:** Missing license, unpinned dependency, unverified DIS replacement, or unresolved global symbol collision blocks only the affected package decision and returns for bounded research.
  - **Next gate:** T03.

- [ ] **T03: Freeze the Nuke 17.1 host contract.**
  - **Purpose/owner:** Researcher produces exact 17.1 API and execution semantics; expected behavior is legal full analysis and deterministic temporal rendering on both OSes.
  - **Scope/inputs/order:** Local `/opt/Nuke17.1v1/include/DDImage/{Iop.h,Op.h,Execute.h,Executable.h,OutputContext.h,Row.h,Knobs.h}`, `include/ndk/ndkVersionNumbers.h`, `cmake/NukeConfig.cmake`, `Documentation/NDKDevGuide/split-and-execute/`, `Documentation/NDKDevGuide/appendixa/{linux.html,windows.html}`, `NormaliseExecute.cpp`, Mustafar/Kamino inventory, and T01–T02. Produce `docs/implementation/motion-alignment-nuke17.1-contract-r1.md`. No host launches.
  - **Actions:** Give exact signatures/callback order for two-input `Iop`+`Executable`; Source/Target indices; `split_input` and flattened donor indices; `inputContext`/`inputAt`/`Execute` selection; `_validate`, `_request`, `engine`, donor bbox/apron/channels, `append(Hash)`, `input_frame`/varying hash, abort/progress, cache lifetime, `_close`, save/reopen, and worker/host-thread boundary. List verified v1 evidence and required v2/v3 runtime checks; do not infer runtime equivalence from ABI tags.
  - **Verification owner:** Independent Reviewer traces each call to an installed header/example and checks generated-only output and concurrent/out-of-order safety.
  - **PASS/DONE:** Contract contains copyable per-minor call sequences, time/geometry origins, cache/invalidation rules, and legal asynchronous analysis/progress/abort with no unknown left for T10.
  - **FAIL/stop/escalation:** Any ambiguous donor-time request, worker host call, bbox or hash behavior stops Nuke adapter dispatch and returns to bounded NDK research; it does not block offline T01/T02 conclusions.
  - **Next gate:** T04.

- [ ] **T04: Independently review the complete solution.**
  - **Purpose/owner:** Independent Reviewer, never the planner or an implementer, reviews r1 and T01–T03 deliverables against all applicable project gates.
  - **Scope/inputs/order:** Exact r1 file, three prerequisite deliverables, accepted evidence, and named host/reuse sources. No code implementation.
  - **Actions:** Check ordered gates, bounded tasks, Source/Target semantics, Nuke 17.1 priority, all matrix rows, controls, persistence/cancel/concurrency/memory, no Target output, no UI design, licensing, and DONE/FAIL observability. Record findings in `docs/reviews/motion-alignment-plugins-plan-r1-review.md`.
  - **Verification owner:** The same assigned independent Reviewer owns this review; Orchestrator only tracks evidence.
  - **PASS/DONE:** Every acceptance-blocking finding is resolved in a reviewed revision and the exact revision is explicitly identified as solution-review passed.
  - **FAIL/stop/escalation:** Findings return to the Planner for a new revision; T05 cannot use an older general “continue,” a passing build, or a reviewer verdict as user approval.
  - **Next gate:** T05.

- [ ] **T05: Obtain explicit user approval before feature implementation.**
  - **Purpose/owner:** Orchestrator presents the exact solution-reviewed revision and records only the user's explicit decision.
  - **Scope/inputs/order:** T04-passed revision and its review. No technical work.
  - **Actions:** Identify the revision and M1-first scope, downstream blockers, and requested approval; record the user's response and revision identifier.
  - **Verification owner:** Orchestrator verifies the approval is explicit and specific, not inferred.
  - **PASS/DONE:** The user explicitly approves this exact plan revision for implementation.
  - **FAIL/stop/escalation:** No response, a general continue, requested changes, or a different revision leaves implementation blocked; revise/review as needed.
  - **Next gate:** T06. This task is currently **PENDING; no USER APPROVED status is recorded**.

### Milestone 1 — shared engine and Nuke 17.1

- [ ] **T06: Provision and qualify M1 dependencies/toolchains.**
  - **Purpose/owner:** Implementer (environment-only bounded prerequisite) establishes reproducible builds; expected behavior is private OpenCV and compatible Nuke 17.1 compilers.
  - **Scope/inputs/order:** T02 package selection, T03 contract, T05 approval; only `build/ma-*` artifacts and dependency manifest under `plugins/motion_alignment/cmake/`. No algorithm code.
  - **Actions:** Record compiler/CMake/OpenCV versions and hashes. For Linux, compile an unmodified documented single-file NDK example with C++17, `_GLIBCXX_USE_CXX11_ABI=1`, and system GCC 16.2.1; inspect unresolved NDK symbols. If it does not compile/link cleanly, provision GCC 11.2.1 or stop the Linux row as blocked. Confirm VS2022 vc143/CMake on Kamino-3. Verify private dependency lookup/export maps and notices without launching hosts.
  - **Verification owner:** Independent Reviewer checks logs, dependency manifests, and ABI evidence; real load remains T13/T14.
  - **PASS/DONE:** Both platform dependency sets reproduce, Linux probe links with the new C++ ABI or the Linux blocker is explicitly recorded, Windows toolchain matches inventory, and no global dependency installation is needed.
  - **FAIL/stop/escalation:** Unresolved compiler/stdlib/OpenCV collision blocks only the affected platform row; no acceptance of vendor agreements and no substitution of untested dependencies.
  - **Next gate:** T07 when at least the shared CLI dependency is ready; individual host blockers remain visible in T13/T14.

- [ ] **T07: Implement shared state, persistence, and CLI I/O.**
  - **Purpose/owner:** Implementer A creates the versioned state boundary; expected behavior is portable complete analysis persistence and bounded host-independent frame input.
  - **Scope/inputs/order:** Only `engine/MotionAlignment.h`, `engine/Persistence.cpp`, `engine/Cache.h`, `cli/MotionAlignCli.cpp`, and base CMake files. Inputs T01/T02/T06; no Nuke/AE/current editor files.
  - **Actions:** Implement metadata/frame views, decisions/flags, cancellation/progress, `MA1` round-trip with length/range checks, atomic replacement, full-content cache keys, two-entry immutable cache, bounded proxy/two-donor limits, and CLI `analyze`, `render`, `audit` command parsing. Reject malformed/truncated/NaN metadata safely. Do not implement analysis/reconstruction beyond declared interfaces and do not write tests.
  - **Verification owner:** Implementer A compiles with the §4 offline command; Independent Reviewer later checks exact diff.
  - **PASS/DONE:** Build succeeds; CLI round-trip of a representative small valid record preserves all values, invalid input fails without replacing prior state, and public reconstruction has no Target-pixel argument.
  - **FAIL/stop/escalation:** Any API admitting Target pixels into reconstruction, unbounded persisted matrix/cache, locale-dependent output, or introduced compile error stops and returns to Implementer A; new unknowns go to separate bounded research.
  - **Next gate:** T08.

- [ ] **T08: Implement deterministic all-pairs analysis, exposure, and every-frame residuals.**
  - **Purpose/owner:** Implementer A implements only automatic analysis; expected behavior is complete candidate evidence and a decision/audit record for every Target frame.
  - **Scope/inputs/order:** `engine/Analysis.cpp` and only necessary declarations in `engine/MotionAlignment.h`; T01 contract and T07 interfaces. No host adapters or UI.
  - **Actions:** Implement streamed descriptors, 32×32 full-pair coverage, reciprocal/two-sample anchors, chain, bidirectional rechecks, fine pass, exposure fitting, shot correspondence, all-frame residual/cut/hold/mixed flags, stable ordering, progress and frequent cancellation. Instrument initial/recheck comparison counts and peak memory. Keep the 44-frame list out of code and artifacts except the later blind report.
  - **Verification owner:** Implementer A builds and runs the CLI on representative input as live behavior, not a new test suite; Independent Reviewer owns later algorithm/diff review.
  - **PASS/DONE:** Build succeeds; all Target frames have records, initial comparison counter equals `N×M`, repeat runs produce byte-identical `MA1`, abort preserves previous state, and working memory stays within the T01 formula without candidate omission.
  - **FAIL/stop/escalation:** Missing pairs, cadence assumption, reported-index branching, nondeterministic bytes, residual omissions, memory overrun, or compile failure stops integration. A new algorithm cause goes to a separate debugging task from existing evidence.
  - **Next gate:** T09.

- [ ] **T09: Implement generated-only reconstruction and manual semantics.**
  - **Purpose/owner:** Implementer A implements pixel production; expected behavior is Target-timed/geometric output using only Source donor pixels.
  - **Scope/inputs/order:** `engine/Reconstruction.cpp` plus approved declarations; T07/T08 and T01. No Target pixel parameter may be added.
  - **Actions:** Implement direct, DIS MEDIUM single warp, two-warp exposure blend, flow scaling, linear remap/reflect101, strict premultiplied alpha, safe fallback, manual clamped slip, return-auto, and reviewed flags. Keep direct fallback unverified and all operations deterministic/cancellable.
  - **Verification owner:** Implementer A compiles and exercises representative cut/hold/mixed/alpha/HDR inputs through the CLI; Independent Reviewer later reviews evidence and exact diff.
  - **PASS/DONE:** Build succeeds; repeated output is deterministic, geometry/frame count match Target metadata, no Target sentinel appears, Source alpha/HDR values follow the precision contract, manual/return-auto restores exact auto state, and memory is bounded to two donors plus output.
  - **FAIL/stop/escalation:** Any Target pixel/alpha in output, cross-shot donor, wrong flow direction, premultiplication halo, HDR clamp in float, or nondeterminism stops integration for separate diagnosis/review.
  - **Next gate:** T10.

- [ ] **T10: Implement and build both native Nuke 17.1 adapters.**
  - **Purpose/owner:** Implementer B, separate from any debugging reviewer, connects the shared engine to real Nuke callers; expected behavior is the bounded native node on Linux and Windows.
  - **Scope/inputs/order:** Only `nuke/MotionAlignNuke.cpp`, `nuke/Plugin.cpp`, `cmake/Nuke.cmake`, and approved shared declarations; T03 exact contract and T07–T09. Do not edit existing application/vendor files.
  - **Actions:** Implement two-input `Iop`+`Executable`, Analyze/Abort, native keyable manual/review controls/readout, persisted hidden analysis, legal checkout/worker handoff, per-minor time requests/bbox/apron/channels, hash/cache invalidation, immutable concurrent render snapshots, and Source-only RGBA output. Add Linux `.so` and Windows `.dll` private packaging. Build with both §4 Nuke 17.1 commands and fix introduced errors; write no tests and do not launch hosts in this task.
  - **Verification owner:** Implementer B owns build evidence; Independent Reviewer owns T11 exact-diff acceptance and verification workers own T13/T14 runtime evidence.
  - **PASS/DONE:** Both platform targets compile/link, exported symbols/dependencies match T02/T03, all controls have real handlers, and no host API occurs on engine workers or undeclared Target pixels in render. Report each platform separately if one is blocked.
  - **FAIL/stop/escalation:** Stub/disabled Analyze or Abort, missing persistence, host-thread violation, wrong input order, missing request/hash, unresolved symbol collision, or either build failure leaves that row INCOMPLETE; no source-only DONE claim.
  - **Next gate:** T11.

- [ ] **T11: Independently review the exact M1 final diff.**
  - **Purpose/owner:** Independent Reviewer who did not implement M1 reviews Implementer A/B's exact commits and file list.
  - **Scope/inputs/order:** T07–T10 commits only, T01–T03 contracts, build logs, and this plan. No unrelated editor changes.
  - **Actions:** Check every M1 DONE condition, algorithm constants, generated-only API, memory/cancel/persistence, NDK call sequence, controls, packaging/notices, and both build matrices. Record verdict and commit hashes in `docs/reviews/motion-alignment-m1-final-review.md`.
  - **Verification owner:** Independent Reviewer.
  - **PASS/DONE:** All acceptance-blocking findings are resolved in a new exact commit and that final commit is reviewed; builds remain green. Runtime behavior is not inferred from source review.
  - **FAIL/stop/escalation:** Any required stub, unreviewed change, build gap, or contract violation keeps M1 INCOMPLETE and returns only the finding to its Implementer; new causes receive separate debugging.
  - **Next gate:** T12.

- [ ] **T12: Verify the offline engine on accepted and representative inputs.**
  - **Purpose/owner:** Verification worker (Implementer role, not T11 reviewer) observes the actual CLI; expected behavior is accepted matching/reconstruction without fixture-specific logic.
  - **Scope/inputs/order:** T11-passed binary, orchestrator-supplied Target/Source media paths, accepted CSV/known-answer evidence, cut/hold/mixed/shot-mismatch and alpha/HDR representative media. No host launch and no new test code.
  - **Actions:** Run `shiftloom_motion_align analyze --generated "$GENERATED_MEDIA" --target "$TARGET_MEDIA" --out work/ma-r1/analysis.ma1`, `... render --analysis work/ma-r1/analysis.ma1 --out work/ma-r1/rendered`, and `... audit --analysis ... --rendered ... --report work/ma-r1/audit.csv`. Record commands, hashes, pair counts, peak memory, all-frame residuals, method counts, transitions, cancel/repeat determinism. Check YUV420 reference accounting 640/14/61/32 only on the matching finite decode path; do not claim host alpha/HDR parity from it. Keep the 44-index reveal sealed until T15.
  - **Verification owner:** Verification worker records evidence; Independent Reviewer checks results without rerunning already-evidenced failures.
  - **PASS/DONE:** 532,611 initial pairs, 747 audit rows, deterministic repeat, all representative edge cases safe, reference method accounting matches on the equivalent YUV420 path, and T01 residual thresholds pass. Any count difference is diagnosed from artifacts, not waived.
  - **FAIL/stop/escalation:** Missing pair/frame, wrong accepted map/count on equivalent input, unsafe cut/hold/mixed behavior, target-pixel detection, or threshold failure leaves M1 verification failed and opens separate debugging from this new evidence.
  - **Next gate:** T13.

- [ ] **T13: Verify Nuke 17.1 Linux binaries in real hosts.**
  - **Purpose/owner:** Verification worker with Agent Desktop performs new native-host observations; expected behavior is the complete Linux row, not merely loading a library.
  - **Scope/inputs/order:** T12-passed binary, local `/opt/Nuke17.1v1` and Mustafar v1/v2/v3 as available, T13 build/package, representative media, and §7 safety procedures copied in full into the delegation prompt. No crash reproduction and no unrelated tests.
  - **Actions:** Load the native node with Source/Target correctly connected; run Analyze and observe overall progress, then Abort in a second new run with prior analysis intact; save/reopen; exercise manual slip/zero/return-auto/review; render out-of-order and concurrently; vary Target time origin/bbox/PAR and Source content to check invalidation; use distinct Target sentinel pixels, Source alpha/HDR, and two isolated processes. Record v1 local/Mustafar, v2 Mustafar primary, and v3 scoped results separately with actual versions and commands.
  - **Verification owner:** Verification worker records fresh screenshots/host logs/output hashes; Independent Reviewer evaluates them.
  - **PASS/DONE:** All available 17.1 Linux rows pass T01 residual and native behavior gates, v2 output matches Windows-ready shared artifacts, no Target imagery appears, and any unavailable minor is explicitly BLOCKED rather than inferred from its ABI tag.
  - **FAIL/stop/escalation:** Load/render error, host-cache staleness, wrong donor/time/bbox/alpha/HDR, nondeterminism, or unsafe job handling keeps only the affected minor INCOMPLETE and triggers separate debugging from collected evidence. Never close the app with work active.
  - **Next gate:** T14.

- [ ] **T14: Verify the Nuke 17.1 Windows binary in the real host.**
  - **Purpose/owner:** Verification worker with Agent Desktop on Kamino-3 observes native 17.1v2; expected behavior is Windows parity with Linux and the shared engine.
  - **Scope/inputs/order:** T13 evidence, Kamino-3 `C:\Program Files\Nuke17.1v2`, Windows package, representative media, and §7 procedures copied in full. No Linux AE assumption or Nuke 17.0 substitution.
  - **Actions:** Repeat the T13 native behavior matrix, DLL dependency isolation, save/reopen, MFR-like concurrent/out-of-order rendering, source/target sentinel, alpha/HDR, manual/review/cancel, and two-process determinism. Compare persisted `MA1` and output hashes with Mustafar 17.1v2.
  - **Verification owner:** Verification worker; Independent Reviewer compares same-release cross-platform evidence.
  - **PASS/DONE:** Nuke 17.1v2 Windows passes all native gates and matches Mustafar v2 decisions/output under the T01 precision contract; dependency conflicts are absent.
  - **FAIL/stop/escalation:** Any Windows-specific load/ABI/dependency/render mismatch keeps this row INCOMPLETE without voiding Linux evidence; collect data once and assign separate debugging.
  - **Next gate:** T15.

- [ ] **T15: Assess M1 completion and run the blind reported-frame post-check.**
  - **Purpose/owner:** Independent Reviewer integrates evidence, not code; expected behavior is an honest M1 DONE or explicit remaining gate.
  - **Scope/inputs/order:** T11–T14 exact commits/logs/artifacts and the sealed 44-frame list, revealed only now.
  - **Actions:** First freeze general all-frame residuals and visual results. Then blind-review the 44 frames, including nine earlier accepted, without retuning to their indices. Confirm Target 533/G508 and Target 534/new-shot in accepted evidence. Record per-frame outcomes and all host rows in `docs/verification/motion-alignment-m1.md`.
  - **Verification owner:** Independent Reviewer; Orchestrator records blockers and integration status only.
  - **PASS/DONE:** T01 blind/residual criteria pass, no acceptance-blocking regression remains, exact final commits are reviewed, both 17.1 platform rows pass, and no FAIL/BLOCKED/INCOMPLETE item is hidden. M1 DONE is explicitly distinguished from overall feature completion.
  - **FAIL/stop/escalation:** A blind or native failure keeps M1 uncompleted and starts separate diagnosis from existing artifacts; no retuning solely to reported frames and no inferred user approval.
  - **Next gate:** T16 for downstream scope, whether or not later-host dependencies are available; M1 status remains independent.

### Milestone 2 — Nuke 17.0 downstream

- [ ] **T16: Resolve Nuke 17.0 SDKs and exact minor contracts independently.**
  - **Purpose/owner:** Researcher establishes real 17.0 host/SDK evidence for each OS; expected behavior is a buildable reviewed 17.0 adaptation or two explicit blockers.
  - **Scope/inputs/order:** User/orchestrator-supplied `NUKE170_LINUX_ROOT` and `NUKE170_WIN_ROOT`, their named `Iop.h/Op.h/Execute.h/OutputContext.h`, CMake files, version headers, and T03/T15. No system-wide search or agreement acceptance.
  - **Actions:** Inventory each root separately; diff only the used APIs/ABI/version macros; update bounded per-minor call/build contracts and private packaging. Record absent Linux and Windows dependencies individually.
  - **Verification owner:** Independent Reviewer checks actual 17.0 evidence and M1 API compatibility decisions.
  - **PASS/DONE:** Each available row has real SDK/host, exact used-signature diff, compiler/ABI, and build command; each missing row is named BLOCKED and does not block M1 or the other OS.
  - **FAIL/stop/escalation:** No verified 17.0 root means no 17.0 implementation claim for that row; request the specific dependency through the Orchestrator.
  - **Next gate:** T17 only for resolved rows.

- [ ] **T17: Implement and build the reviewed Nuke 17.0 adaptations.**
  - **Purpose/owner:** Implementer B adds only minor-specific compatibility; expected behavior is separate real 17.0 binaries using the same engine.
  - **Scope/inputs/order:** `nuke/Nuke170Compat.h`, minimal approved branches in `nuke/MotionAlignNuke.cpp`/`cmake/Nuke.cmake`; T16-resolved rows only. No algorithm change.
  - **Actions:** Apply the reviewed API differences, preserve Source/Target and persistence semantics, and run the separate 17.0 Linux/Windows build commands. Commit only owned paths.
  - **Verification owner:** Implementer B supplies per-row build logs; Independent Reviewer uses T18.
  - **PASS/DONE:** Each resolved 17.0 target compiles/links with its own SDK and correct ABI, with no M1 regression in shared code.
  - **FAIL/stop/escalation:** Missing SDK or new unknown API leaves that row BLOCKED/INCOMPLETE; no “17.x compatible” aggregate claim.
  - **Next gate:** T18.

- [ ] **T18: Independently review the exact M2 diff.**
  - **Purpose/owner:** Independent Reviewer, not Implementer B, reviews only the final 17.0 commits and builds.
  - **Scope/inputs/order:** T17 exact diff, T16 contracts, M1 reviewed baseline.
  - **Actions:** Check per-minor signatures, requests/hash/bbox, packaging, unchanged engine determinism, and both platform build evidence.
  - **Verification owner:** Independent Reviewer.
  - **PASS/DONE:** Exact final commits have no acceptance-blocking finding; unresolved rows remain explicitly blocked.
  - **FAIL/stop/escalation:** Findings return to bounded implementation/re-review; no runtime approval is inferred.
  - **Next gate:** T19.

- [ ] **T19: Verify Nuke 17.0 Linux in its real host.**
  - **Purpose/owner:** Verification worker observes the actual 17.0 Linux binary; expected behavior is the complete native row.
  - **Scope/inputs/order:** T18-passed `.so`, real 17.0 host, representative media, §7 procedures copied in full.
  - **Actions:** Run the T13 native matrix and compare analysis/output with 17.1; record exact minor and any missing host separately.
  - **Verification owner:** Verification worker and Independent Reviewer.
  - **PASS/DONE:** Real 17.0 Linux load/analyze/render/persist/manual/concurrency/geometry/alpha/HDR/determinism all pass.
  - **FAIL/stop/escalation:** No real host or any failure leaves N17.0-Linux BLOCKED/INCOMPLETE; no substitution of 17.1 evidence.
  - **Next gate:** T20.

- [ ] **T20: Verify Nuke 17.0 Windows in its real host.**
  - **Purpose/owner:** Verification worker observes the actual 17.0 Windows binary independently of Linux.
  - **Scope/inputs/order:** T18-passed `.dll`, real 17.0 Windows host, representative media, §7 procedures copied in full.
  - **Actions:** Run the T14 native matrix and cross-version comparison; record exact host/minor/dependency evidence.
  - **Verification owner:** Verification worker and Independent Reviewer.
  - **PASS/DONE:** Real 17.0 Windows behavior and shared-engine determinism pass.
  - **FAIL/stop/escalation:** No real host or any failure leaves N17.0-Windows BLOCKED/INCOMPLETE and does not erase other rows' passes.
  - **Next gate:** T21.

### Milestone 3 — After Effects 26.5 Windows downstream

- [ ] **T21: Acquire and freeze the AE SDK, terms, and legal execution contract.**
  - **Purpose/owner:** Researcher with Orchestrator/user for acquisition establishes an inspectable designated SDK and exact SmartFX contract; expected behavior is legal native AE integration without hidden host calls.
  - **Scope/inputs/order:** User-supplied `AE_SDK_ROOT`, its documented SmartFX/PiPL headers/examples, T01/T15, and AE 26.5 inventory. No acceptance of agreements by an agent and no OpenFX substitution.
  - **Actions:** Record SDK version/license/redistribution terms and required notices. Identify exact command/callback signatures for params/Source picker, sequence data, arbitrary-time Source checkout, full-analysis scheduling outside Smart Render, pre-render request declarations, 8/16/32 worlds, premultiplication, MFR, progress/abort, invalidation, and project reopen. Specify raw auxiliary/precomp evaluation and unchanged Target duration. Produce `docs/implementation/motion-alignment-ae26.5-contract-r1.md`.
  - **Verification owner:** Independent Reviewer traces the design to the acquired SDK; user alone accepts any required agreement.
  - **PASS/DONE:** A legal asynchronous full-analysis path and exact render/checkout contract are proven from SDK evidence, with no unknown left for T22; packaging redistributes no prohibited SDK material.
  - **FAIL/stop/escalation:** Missing SDK/terms or no legal full-analysis checkout path leaves AE BLOCKED and does not block Nuke milestones; do not implement speculative AE code.
  - **Next gate:** T22.

- [ ] **T22: Implement and build native AE 26.5 SmartFX.**
  - **Purpose/owner:** Implementer C connects the same engine to AE; expected behavior is a real `.aex` on Target with generated Source selection and native precision.
  - **Scope/inputs/order:** Only `after_effects/MotionAlignAE.{h,cpp}`, `MotionAlignPiPL.r`, `MotionAlignAE.rc`, `cmake/AfterEffects.cmake`, and approved shared declarations; T21 contract. No OpenFX or Linux AE files.
  - **Actions:** Implement PiPL/entry point, Target effect and Source picker, legal full analysis/Abort, sequence persistence, native params for manual/review, pre-render donor declarations, Smart Render from immutable snapshots, 8/16/32 conversion including 32768 white and float/HDR, premultiplied alpha, MFR-safe invalidation/cancel, and private OpenCV packaging. Build with the §4 AE command; write no tests and do not launch AE here.
  - **Verification owner:** Implementer C supplies build evidence; Independent Reviewer owns T23 and verification worker T24.
  - **PASS/DONE:** Native `.aex` builds, every control is connected, no layer-duration mutation or undeclared checkout exists, and shared-engine decisions are unchanged.
  - **FAIL/stop/escalation:** Missing handler, OpenFX code, worker host call, wrong 16-bpc scaling, float clamp, MFR shared mutation, or build failure leaves AE INCOMPLETE.
  - **Next gate:** T23.

- [ ] **T23: Independently review the exact M3 diff.**
  - **Purpose/owner:** Independent Reviewer, not Implementer C, reviews the final AE commit and build.
  - **Scope/inputs/order:** T22 exact files/commit, T21 contract, shared engine baseline.
  - **Actions:** Check every AE DONE condition, SDK legality, PiPL/native packaging, precision/alpha, checkout declarations, MFR/cancel/persistence, and no Target output.
  - **Verification owner:** Independent Reviewer.
  - **PASS/DONE:** Exact final diff has no acceptance-blocking finding and builds; runtime remains to be observed.
  - **FAIL/stop/escalation:** Findings keep AE unreviewed and return for bounded repair/re-review.
  - **Next gate:** T24.

- [ ] **T24: Verify AE 26.5 on Kamino-3 Windows.**
  - **Purpose/owner:** Verification worker with Agent Desktop observes actual SmartFX behavior; expected behavior is the complete AE row.
  - **Scope/inputs/order:** T23-passed `.aex`, AE 26.5, representative Target layer and raw/precomp Source layers, §7 procedures copied in full.
  - **Actions:** Verify unchanged Target duration, Source picker behavior, asynchronous Analyze/progress/Abort, save/reopen, manual/return-auto/review, legal pre-render checkouts, MFR concurrent/out-of-order frames, invalidation, 8/16/32 including 32768 and float HDR, alpha/premult, generated-only sentinel, and shared-engine decisions.
  - **Verification owner:** Verification worker records fresh UI and output evidence; Independent Reviewer assesses it.
  - **PASS/DONE:** All AE acceptance conditions pass with actual 26.5 evidence and no host/thread/precision defect.
  - **FAIL/stop/escalation:** Any unavailable legal context, MFR error, precision/alpha failure, Target pixel leak, or crash evidence leaves AE INCOMPLETE and triggers repair from collected data without crash reproduction.
  - **Next gate:** T25.

### Milestone 4 — Shiftloom standalone and compositor downstream

- [ ] **T25: Freeze Shiftloom integration files and applicable UI approval.**
  - **Purpose/owner:** Planner/Researcher prepares only integration boundaries; Orchestrator verifies applicable explicit UI approval. Expected behavior is the same two-input contract in standalone and compositor, with no unapproved UI design.
  - **Scope/inputs/order:** `docs/design/revision-02-requirements.md`, existing approved workspace/bin/compositor integration documents and exact existing symbols identified by a bounded project-only source map, plus T01 and M1 engine API. Produce `docs/implementation/motion-alignment-shiftloom-contract-r1.md`.
  - **Actions:** Name exact standalone bin/version selectors, generation provenance/storage APIs, compositor node Source/Target ports, export-to-bin function, undo/persistence/invalidation call sites, files and build commands. Source accepts bin assets or generation versions; Target is original; export creates a new independent bin asset and preserves both inputs. Confirm the approved control proposal or stop for UI/UX design and explicit user approval; this task creates no layout.
  - **Verification owner:** Independent Reviewer verifies symbols/scope and Orchestrator verifies any required explicit approval.
  - **PASS/DONE:** Exact files/APIs/data flow/persistence/export/cancel commands and approved controls are stated, with no implementer discovery or two-surface ambiguity.
  - **FAIL/stop/escalation:** Missing UI approval or unresolved integration symbol blocks M4 only; no UI implementation or inferred approval.
  - **Next gate:** T26.

- [ ] **T26: Implement Shiftloom standalone and compositor adapters.**
  - **Purpose/owner:** Implementer D connects the unchanged engine to the two reviewed call sites; expected behavior is bin/version input selection and independent bin export with aligned compositor output.
  - **Scope/inputs/order:** Only T25-named files and commands; no editor workflow files outside the reviewed integration scope and no shared algorithm changes.
  - **Actions:** Wire Source bin/generation-version and Target original selection, asynchronous analysis/progress/cancel through existing job infrastructure, per-frame manual/review persistence, compositor two-input evaluation, and export as a new bin asset with immutable provenance. Preserve originals, generation versions, undo/redo, and project reopen. Compile with T25's exact commands and write no tests.
  - **Verification owner:** Implementer D supplies build evidence; Independent Reviewer owns T27 and verification worker T28.
  - **PASS/DONE:** Both surfaces invoke the same engine, controls have real behavior, export appears in the bin with Target timing/geometry and generated-only pixels, and existing assets are unchanged.
  - **FAIL/stop/escalation:** Scope growth, stub handler, altered original, missing persistence/undo/export, or build failure leaves M4 INCOMPLETE.
  - **Next gate:** T27.

- [ ] **T27: Independently review the exact M4 diff.**
  - **Purpose/owner:** Independent Reviewer, not Implementer D, reviews the final standalone/compositor commits.
  - **Scope/inputs/order:** T26 exact files/builds and T25 contract/approval.
  - **Actions:** Check actual callers, both input surfaces, engine identity, persistence/undo/cancel, original-media preservation, export-to-bin, and no unapproved UI.
  - **Verification owner:** Independent Reviewer.
  - **PASS/DONE:** Exact final diff and builds have no acceptance-blocking finding; runtime is not inferred.
  - **FAIL/stop/escalation:** Findings return for bounded repair/re-review and keep M4 incomplete.
  - **Next gate:** T28.

- [ ] **T28: Verify Shiftloom standalone and compositor through the real UI.**
  - **Purpose/owner:** Verification worker with Agent Desktop observes actual workspace and compositor behavior; expected behavior is end-to-end input-to-bin export.
  - **Scope/inputs/order:** T27-passed application, representative bin/original/generation versions, T25 contract, and the project's complete Agent Desktop UI/dialog/mouse/exit procedures copied in full into the delegation prompt. SAM remains available at normal startup; do not close the app during any ComfyUI generation or active task.
  - **Actions:** Select bin and generation-version Sources with original Target, Analyze/Abort with overall progress, save/autosave/reopen, manual/return-auto/review and undo/redo, render compositor out-of-order, and export to bin. Verify Target timing/geometry/fps/count, generated-only pixels, original/version preservation, no duplicate job submission, and same decisions as the Nuke/shared-engine baseline.
  - **Verification owner:** Verification worker supplies fresh accessible-state and output evidence; Independent Reviewer assesses it.
  - **PASS/DONE:** Both surfaces meet T25/T26 behavior with real UI and media evidence and all selected invariants pass.
  - **FAIL/stop/escalation:** Any missing gate, duplicate submission, media mutation, persistence/geometry error, or inaccessible required control leaves M4 INCOMPLETE/UNVERIFIED and names the limitation.
  - **Next gate:** T29.

### Overall integration

- [ ] **T29: Report overall feature completion without hiding individual blockers.**
  - **Purpose/owner:** Independent Reviewer supplies the final evidence verdict; Orchestrator records status only.
  - **Scope/inputs/order:** T15, T18–T24, and T27–T28 exact commits, commands, outputs, blockers, and this approved revision.
  - **Actions:** Produce `docs/verification/motion-alignment-overall.md` with separate N17.1-Linux, N17.1-Windows, N17.0-Linux, N17.0-Windows, AE26.5-Windows, and Shiftloom rows; note AE-Linux as nonexistent, not missing. Distinguish worker portion, REVIEW APPROVED, runtime verification, and any user approval.
  - **Verification owner:** Independent Reviewer checks that every required task and review is complete and no FAIL/BLOCKED/INCOMPLETE remains for a DONE claim.
  - **PASS/DONE:** Overall feature DONE only when every applicable task is DONE, exact final diffs are independently reviewed, all real-host/live gates pass, and no acceptance blocker remains. Missing dependencies stay attached to their individual rows and never prevent an accurate M1 DONE.
  - **FAIL/stop/escalation:** Any absent SDK/host, prohibited check, missing evidence, or unresolved finding yields overall INCOMPLETE with the missing gate named; no aggregate “all hosts” claim and no inferred USER APPROVED.
  - **Next gate:** Later regression-test planning only after the relevant feature is complete and verified; publishing/release requires separate explicit user approval.

## 7. Mandatory live-verification delegation and application-safety procedures

No testing agent is launched by this planning task. Before any T13/T14/T19/T20/T24/T28 delegation, the Orchestrator must include the following procedures **in full in that agent's own prompt**. A link to this section or another document does not satisfy the rule. If any procedure is missing, all testing stops and the testing agent reports the omission instead of starting.

1. **Observe before acting.** Use Agent Desktop and its bundled computer-use skills, never Orca or Paseo. Keep `agent-desktop-accessibility.service` active on Linux. Take a fresh screenshot/accessibility observation before each dialog or coordinate action. Prefer stable accessible names/roles and keyboard navigation. For a control that cannot be operated otherwise, move the mouse to its freshly observed center, click once, then re-observe the actual control/value. Do not reuse stale coordinates, double-click blindly, or equate a click receipt with success. Record any pointer gesture the backend cannot perform and use the normal accessible keyboard/numeric alternative.
2. **Never close active work.** NEVER close, quit, kill, or crash Nuke, After Effects, or Shiftloom while any analysis/render/task is running or while any generation has been sent to ComfyUI. The app's job list showing nothing is not proof a ComfyUI generation finished. All tasks must have finished or stalled. Even for a stalled task, stop and ask the Orchestrator; the Orchestrator asks the user, and the app may close only after the user answers. Cancel only the verification job started by the agent, wait for cancellation to finish, and re-observe. Never use process kill, Task Manager, `pkill`, or forced window destruction as an exit procedure.
3. **Nuke dialog handling.** Close an ordinary properties/file/render dialog with **Cancel** or Escape unless the verification step explicitly requires **OK**. For an error dialog, record its text, click **OK** once to dismiss, and stop the affected check. For a file chooser, choose **Cancel** unless the task supplied the exact file to open/save. For a save prompt, choose **Save/Yes** only when persistence is being verified and the target is the task's disposable script; choose **No/Don't Save** only for a disposable fixture authorized by the brief; choose **Cancel** to abort exit if unsure. For a render/execute panel, use its Cancel control only for the agent's own job and wait until the host reports it stopped.
4. **After Effects dialog handling.** Close effect/precompose/file dialogs with **Cancel** or Escape unless the exact step requires **OK**. Record error text before dismissing with **OK**. In Render Queue, stop only the agent's own queued item using the normal Stop control and observe that rendering has ended. For Save Changes, choose **Yes** only for the task's disposable project when reopen verification requires it, **No** only for an authorized disposable fixture, and **Cancel** whenever the correct choice is uncertain. Do not accept SDK, license, firewall, or other agreements; stop and ask the Orchestrator.
5. **Shiftloom dialog handling.** Use the normal Cancel/close control for dialogs; accept OK/Save only for the exact disposable project operation being verified. Reject/discard only an authorized disposable fixture. Never approve a generation, license, deletion, cache clear, or project overwrite outside the brief. Any ComfyUI generation or other active task triggers rule 2.
6. **Exit Nuke.** After rule 2 is satisfied, use **File → Exit** (or Ctrl+Q), answer any save dialog using rule 3, and observe that the window closes normally. If Exit is unavailable, stop and report rather than killing the process.
7. **Exit After Effects.** After rule 2 is satisfied and Render Queue is idle, use **File → Exit** (or Ctrl+Q), answer Save Changes using rule 4, and observe normal closure. Do not force-close a hung AE; a stall requires Orchestrator/user direction.
8. **Exit Shiftloom.** After rule 2 is satisfied, use the application's normal File/quit command, answer its save/recovery prompt only as authorized for the disposable project, and observe normal closure. SAM-enabled normal startup is required for Shiftloom verification; do not relaunch with a SAM-disabling option.
9. **Unexpected state or crash.** Capture the existing dialog/log/crash evidence and stop. Do not reproduce an already-evidenced crash or failure. A repair check later is a new observation of changed behavior, not a repeated failure run.

## 8. Current blockers and readiness

- **M1 shared/Nuke 17.1:** no missing Nuke 17.0 or AE SDK may block it. Linux still requires T06 qualification of GCC 16.2.1 against the documented GCC 11.2.1-compatible C++17 new-ABI requirement; a real host load is T13, not assumed. v2 is the primary Mustafar/Kamino cross-platform check; v1/v3 runtime results remain separate.
- **Nuke 17.0 Linux:** BLOCKED on a verified standard host/SDK and compatible toolchain in T16/T19.
- **Nuke 17.0 Windows:** independently BLOCKED on a verified standard host/SDK in T16/T20.
- **AE 26.5 Windows:** BLOCKED on designated SDK acquisition, terms, and legal asynchronous SmartFX checkout contract in T21; no agent accepts agreements.
- **Shiftloom M4:** BLOCKED on T25 exact integration contract and any required explicit UI approval. No standalone UI layout is proposed here.
- **Overall:** these are individual blockers, not a reason to mislabel M1 or the whole feature. This document is ready for **independent plan review only**; implementation awaits T04 and explicit user approval in T05.
