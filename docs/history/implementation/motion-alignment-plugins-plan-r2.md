# Motion Alignment M1 — execution plan revision 2

**Status:** REJECTED-R1 REVISION; READY FOR INDEPENDENT REVIEW ONLY. No review approval or user approval is recorded.  
**Planner:** Kimi 3.1, Planner role only.  
**Scope:** M1 only — one deterministic shared engine and native Nuke 17.1 Linux/Windows plug-ins. No Nuke 17.0, After Effects, or Shiftloom implementation is approved or dispatched by this document.  
**Change control:** T05 independently reviews this exact revision and its prerequisite protocols; T06 obtains explicit user approval of that reviewed M1 scope and the exact control behavior in §3. Any new host, UI surface, estimator, dependency, acceptance weakening, or substantive task/DONE/FAIL change returns as r3 for independent review and explicit user approval.

## 0. Attachments and verified hashes

The following local files were read and their SHA-256 values verified with `sha256sum` for this revision. They are preserved unchanged.

| Attachment | SHA-256 |
|---|---|
| `docs/implementation/motion-alignment-plugins-plan-r1.md` | `4f478e55bbda93b2a0b40ff6d86e82dcf9afe242d6f2cd9c1cb27460eba81bfd` |
| `docs/implementation/motion-alignment-engine-contract-r1.md` | `e27fbd97da665ffef0390f9583559df302bf55599453870f0c964f370ba3e7c8` |
| `docs/research/motion-alignment-reuse-r1.md` | `4e025bfd529c5e9a2df1fa094e3365d3ba2fcfb4ce8f943a5df3bb50e31c27e7` |
| `docs/implementation/motion-alignment-nuke17.1-contract-r1.md` | `e4ff54f613c3bb21f3e26d813a5ff0750f2ff9ddfad919478ae1c4bb05ff0dee` |

Binding project/design inputs also read: the project `AGENTS.md` supplied with this task and `docs/design/revision-02-requirements.md`. The enumerated seven reviewer findings are the authoritative review input; the anticipated `docs/reviews/motion-alignment-plugins-plan-r1-review.md` file was not present and is not cited as evidence.

Additional bounded registration evidence, closing only the documentation portion of D-T03-2:

- `/opt/Nuke17.1v1/Documentation/NDKExamples/examples/NormaliseExecute.cpp` declares `static const Op::Description description`, a `Node*` factory, and initializes `description(CLASS, NormaliseExecuteCreate)`.
- `/opt/Nuke17.1v1/include/DDImage/Op.h` L2365–2369 declares `Description(const char* n, OpConstructor c, License* lic = nullptr)`.
- This does **not** prove that the new class loads or instantiates. Those remain T16/T17 runtime gates.

## 1. Seven reviewer findings — explicit dispositions

### Finding 1 — Scope and existing evidence

**Disposition: accepted.** The three evidence contracts now exist and are hashed above. R2 contains only M1 tasks and one M1 approval gate. Nuke 17.0, AE 26.5, and Shiftloom are brief deferred references in §12, not dependencies or hidden work items. R1 and all contracts remain untouched.

### Finding 2 — Blind decisions, calibration, and reported-frame leakage

**Disposition: accepted.** T03 pre-registers B3/B6 before calibration output is inspected. T10 implements a threshold-free blind core. T11 produces new all-frame calibration evidence without the 44 reports or the manually influenced accepted output. T12 integrates only the reviewed frozen thresholds. T15 freezes the final blind **532,611 initial visual comparisons and 747 decisions** before any report is revealed. T21 alone opens the 44-report post-check, including the nine false-confidence cases. No legacy method count is a target, no report-derived per-index flag exists, and no manually influenced output is a calibration input.

Numerical residuals, adjacent-frame visual judgment, and rendered provenance are separate T21 checks. Target 533 using generated G508 and Target 534 beginning the new shot are rendered post-check facts, not tuning labels. T22 is the held-out/generalization gate; unavailable held-out media leaves it BLOCKED and prevents M1 DONE.

### Finding 3 — Warp determinism, persistence, and memory

**Disposition: accepted.** R2 selects deterministic **regeneration**, not persisted full flow fields. MA1 stores donor indices, blend weights, algorithm/OpenCV identities, geometry, and decisions; it does not store full-resolution or proxy flow fields. For a warped render, the adapter checks out the current Target and selected Source donor(s), regenerates each field with the pinned DIS MEDIUM operation, then calls a generated-only reconstruction function that has no Target-pixel parameter. Exact pixels after save/reopen and in a separate same-platform process are T15–T17 gates, not assumptions.

T02 freezes a single payload/scratch formula covering MA1, analysis caches, regeneration buffers, OpenCV scratch, host-owned request caches, and the actual concurrent render count. Slip and return-auto must reproduce exact stored automatic pixels; neighboring frames must remain unchanged.

### Finding 4 — Documented NDK mechanisms versus runtime behavior

**Disposition: accepted.** §5 separates installed-header/example facts from unproved behavior. T08 is only a compile/link qualification and cannot mark D1/D-T03-1 runtime-qualified. T16/T17 independently test node registration, full-analysis progress/abort, publication, supersession, deletion, saving, and input mutation. They also test donor requests, view, proxy, bbox, nonzero origins, PAR, channels, hashes, and partial regions. D-T03-3 through D-T03-6 cannot be marked DONE from source inspection.

### Finding 5 — Host proxy conversion and FFmpeg boundary

**Disposition: accepted.** T01 freezes the exact conversion and unsupported-state contract: Nuke working-space float rows, premultiplied linear RGBA, Rec.709 luma, ×255 scale, area resampling, transparent/negative/HDR behavior, nonzero origins, proxy/view geometry, and observable errors. No display/view transform is silently applied. FFmpeg/YUV420 evidence calibrates only its own decode path; it is not proof of host color, alpha, HDR, or score parity. B4 remains a real-RGBA post-change verification gate.

### Finding 6 — Complete native review/correction workflow

**Disposition: accepted.** §3 defines Analyze, Abort, Find next flagged, Revisit, Before/After comparison, Target comparison through Nuke's normal viewer input, zero/nonzero single-frame slip, reviewed state, return to auto, and save/reopen behavior. T06 submits these exact semantics for user approval. T13 implements them and T16/T17 verify adjacent-frame preservation and persistence. This is control behavior only, not Shiftloom design or new UI layout work.

### Finding 7 — Buildable order, ownership, packaging review, and primary host evidence

**Disposition: accepted.** §8 is an acyclic numbered order. Every task has one owner/sole check-off, explicit inputs, actions, verifier, evidence, DONE, FAIL, and next gate. T10 needs only the shared dependency, not the NDK probes. T11 needs T10's blind core, avoiding the r1 calibration/implementation cycle. T14 independently reviews the exact complete diff, including CMake, export maps, `.def`, manifests, and notices. T16 Mustafar 17.1v2 and T17 Kamino-3 17.1v2 are independent host checks with Linux results sealed from the Windows worker. T18 cross-compares only afterward. T19 v1 and T20 v3 are separate compatibility rows.

## 2. M1 behavior and boundaries

- **Source** is always generated pixels, Nuke user input **1**. **Target** is always the original reference, Nuke user input **0**. This follows the T03 contract and supersedes r1's reversed input wording.
- Output has Target timing, fps, frame count, full-size format, bbox, nonzero origin, PAR, view, and proxy context. Only Source-derived RGBA pixels are output. Target pixels can generate analysis/warp data but are never sampled by the output compositor.
- The two user inputs become flattened op inputs as documented in T03: Target current frame; Source donor A; Source donor B. Direct renders need only donor A. Warped renders also need the current Target frame to regenerate flow. `_request` declares every pixel buffer actually consumed.
- Initial analysis evaluates every Target×Source pair at 640×360 with the two disjoint spatial samples. The 960×540 fine check and forward/backward interval rechecks remain independent. No cadence prefilter, reported list, or early candidate dropping is permitted.
- Shot/cut/hold/mixed behavior, stable ties, fractional exposure, DIS direction, `INTER_LINEAR` flow resize, `BORDER_REFLECT_101`, and premultiplied blending follow the hashed engine contract. B2 and B5 remain closed at contract level; T12 must spell `INTER_LINEAR` explicitly.
- There is no requirement that a Target instant existed as a direct Source frame. Acceptance uses frozen residuals and visual review. No legacy method counts are pass criteria.
- Original and generated media remain independent and unchanged. Analysis invalidation is internal effect state, not an editorial out-of-date classification or playback restriction.
- No implicit farm/shared cache. A different process receives inputs plus MA1/manual state and deterministically regenerates required scratch.

### Deferred references only

Nuke 17.0 Linux/Windows, native AE 26.5 Windows SmartFX, and Shiftloom standalone/compositor integration remain downstream of M1. R1 is historical scope evidence only. R2 supplies no tasks, approval, APIs, UI design, or completion claim for them.

## 3. Exact native control behavior submitted for approval

These are host-native knob/command semantics; no visual layout is proposed.

| Control/state | Exact behavior |
|---|---|
| **Analyze** | Captures immutable input identities, time/view/proxy/geometry keys, and a monotonically increasing job generation. Runs full-Target-range acquisition and analysis through `Iop, Executable`. Publishes overall percentage and one current-activity message. Publishes a complete new MA1 only on success. |
| **Abort** | Sets the active job's cooperative cancel token and honors Nuke `aborted()`/`cancelled()`. No partial MA1 or partial manual state is published; the previous complete analysis remains active. A newer Analyze supersedes the older token so an older completion cannot overwrite it. |
| **Find next flagged** | Searches strictly after the current Target frame for the first frame where `needs_review && !reviewed`; `needs_review` means unresolved, fine rejection, shot mismatch, mixed, clamped manual, or a frozen residual-gate failure. It changes only Nuke's current frame and one revisit navigation entry. If none exists, it leaves the frame unchanged and reports `No unreviewed flagged frames`; it does not wrap. |
| **Revisit** | Returns to the frame occupied immediately before the latest Find-next navigation and clears that one navigation entry. It changes no analysis, manual, reviewed, or output state. With no entry it is a no-op with an observable status. |
| **Before** | Review mode evaluates the stored automatic decision for the current frame, ignoring only its manual slip. It does not reanalyze or alter manual/reviewed state. Raw Source remains available through the normal Nuke viewer input. |
| **After** | Default review/final mode evaluates the current decision including manual slip. Switching Before/After changes no automatic or manual data. |
| **Compare Target** | The artist uses Nuke's normal viewer input selection to view the Target node/input. The plug-in has no Target-output mode and never emits Target pixels or alpha. |
| **Manual slip** | A keyable integer at the current Target frame. Zero and nonzero values are real overrides. It offsets the stored automatic donor(s), clamps within the matched Source shot, sets `clamped manual` when clamped, preserves automatic warp/blend weights, and affects only that frame. It never becomes a held offset on adjacent frames. |
| **Reviewed** | A keyable Boolean per Target frame, independent of `needs_review`. Set or clear only at the current frame. Clearing makes a still-flagged frame eligible for Find next again. |
| **Return to auto** | Deletes only the current frame's manual override, restores its exact stored automatic donors/method/weights and exact automatic pixels, and leaves its reviewed flag unchanged. It does not reanalyze or alter adjacent frames. |
| **Save/reopen** | Hidden MA1 plus keyable slip/reviewed/Before-After state is saved in `.nk`. A save during analysis contains the last complete published state, never a partial job. Save immediately after completion contains the new state. Reopen regenerates scratch deterministically without reanalysis when identities match. |

Unsupported/observable states are `geometry error`, `unsupported channel`, `unsupported color interpretation` when detectable under T01, `analysis required`, `identity changed`, `shot mismatch`, `unresolved`, `fine-check rejected`, `mixed`, and `clamped manual`. None silently emits Target imagery or labels an unverified fallback as a match.

## 4. Frozen proxy, geometry, and regeneration contract to be completed by T01/T02

### 4.1 Host-to-analysis conversion (B1)

T01 must turn the following into exact code-ready pseudocode and cite the NDK metadata source for each host value; it must not invent a color-management API:

1. Nuke supplies native float `Row` values in the script's working space. The effect uses those working-space RGB values directly, with no display transform, viewer LUT, gamma lift, exposure, or implicit FFmpeg conversion. Source and Target must be presented in the same Nuke working space. If T01 cannot ground detection of a conflicting declared interpretation, `unsupported color interpretation` detection is explicitly UNVERIFIED/BLOCKED rather than claimed.
2. Convert straight RGBA to premultiplied only when the adapter's documented host boundary requires it. Analysis luma is `Y = (0.2126 R + 0.7152 G + 0.0722 B) × 255` on premultiplied working-space values, stored as float32. Alpha is not an additional luma term. Transparent premultiplied pixels therefore contribute zero; zero-alpha RGB is not unpremultiplied or invented.
3. Negative and overbright values are not clamped, normalized, or tone-mapped before luma, blur, correlation, warp, or blend. Only an eventual limited host output conversion may clamp, which Nuke float output does not require.
4. Map each input's **full-size format**, not merely its data bbox, to 640×360 and 960×540 with pixel-center-aligned box/area resampling. Outside-bbox pixels are transparent black. PAR is ignored for the proxy as in FFmpeg `scale=…:flags=area`, but preserved in output metadata. Nonzero bbox/format origins are translated explicitly before and after sampling.
5. The supported display-aspect predicate must be an exact rational/integer comparison, not a tolerance invented later. Different dimensions with equivalent reduced aspect are supported; unequal PAR or display aspect is `geometry error`. Proxy and view come from the same `OutputContext` for Target and Source donors; donor requests use the render view and proxy-relative bbox.
6. Record the FFmpeg boundary: limited/full-range YUV, matrix, and default grayscale conversion are not equivalent to this host proxy. Descriptor-score parity is not required. Geometry/timing correctness and B4 real-RGBA behavior are required.

### 4.2 Warp regeneration and API separation

- MA1 persists no flow images. For each selected donor it persists donor frame identity, exposure/blend data, and the algorithm/OpenCV/geometry key needed to regenerate the field.
- `buildWarp(TargetReference, SourceDonor, Geometry) -> WarpField` may read Target pixels only for flow. `reconstruct(SourceDonorA, SourceDonorB, WarpFieldA, WarpFieldB, Blend, TargetMetadata) -> Output` has no Target pixel argument. This preserves generated-only output structurally.
- Direct output skips flow and Target-pixel checkout. One/two-warp output checks out the current Target full proxy source and donor full bboxes plus one-pixel apron. `_request` includes Target only for those warp cases.
- Reopen, separate process, and return-auto use the same persisted decisions and regenerate identical same-platform fields/pixels. Any mismatch is a FAIL, not a reason to persist a hidden farm cache.

### 4.3 Memory formula and concurrency (T02 acceptance artifact)

Let `P = full_width × full_height` at the current proxy, `Q = 640 × 360`, `F = 960 × 540`, `N = Target + Source frame count`, `R = actually concurrent render instances`, `M = serialized MA1 bytes`, `C_cv = measured OpenCV-internal scratch per active render`, and `H = measured host-owned request/output cache bytes`. Host cache memory is reported, never mislabeled as engine scratch.

- Persistent payload per process: at most **2M** for the two immutable parsed MA1 entries, plus native keyable per-frame slip/review state. No flow fields, full all-pairs matrix, or full-resolution clip is persisted.
- Analysis descriptor bounds: at most 16 initial proxy frames/input; fine data only for the current ±3 candidate window; 48×27 appearance descriptors use `5,184N` bytes; correlation uses 32×32 tiles. Initial field arrays use `259,200` bytes per cached frame/input from the hashed contract.
- Analysis proxy storage bounds: initial raw proxies `2 × 16 × Q × 4 = 29,491,200` bytes; initial field arrays `2 × 16 × 259,200 = 8,294,400` bytes; fine raw proxies `2 × 7 × F × 4 = 29,030,400` bytes; fine band arrays `2 × 7 × (F/9) × 4 = 3,225,600` bytes. Appearance storage is `5,184N`. Tiles and per-row summaries are bounded independently of `N²`.
- Regeneration scratch per active render: at most six RGBAf full frames (current Target, two Source donors, two warped donors, one output) = `96P` bytes; two full-resolution two-channel float flow fields = `16P` bytes; two proxy RGB/luma planes and two proxy flow fields = `8Q + 16Q = 24Q = 5,529,600` bytes. Thus engine render scratch is bounded by `R × (112P + 5,529,600 + C_cv)` bytes. Unused second-donor/flow buffers are not allocated for direct/single-warp output.
- Analysis residual evaluation uses a bounded previous/current/next ring, never the complete rendered clip. T02 adds its exact `960×540` ring bytes to the analysis formula. Total observed process memory is reported as `2M + bounded_analysis + bounded_render + H`, with `R` recorded. T02 must include host cache duplication for Target plus one/two Source donors and partial-region expansion; no fixed 2-donor claim may hide concurrent copies.
- T02 produces `docs/implementation/motion-alignment-memory-contract-r2.md` with this formula completed, allocator ownership, and a measurement method. An unknown `C_cv` or `H` is a measurement requirement, not permission to write an unbounded implementation.

## 5. NDK facts and runtime obligations

### Documented/installed evidence

The hashed T03 contract and the registration example above establish the two-input `Iop`, `split_input`/`inputContext`, `OutputContext` frame/view/proxy handling, `Execute`/`Executable`, full-bbox `request`, `Row::get`/`writable`, progress and cooperative abort entry points, hash hooks, and static `Op::Description` registration form. `isExecuteThreadSafe()` returns false in M1 unless later runtime evidence and a new review justify otherwise.

### Runtime-only matrix

The following are not DONE from headers:

- Analyze advances overall progress/current activity; Abort returns within one analysis-frame pass and preserves the previous record.
- Publication from `endExecuting` reaches knobs/hash without deadlock or partial state; save immediately afterward reopens the new record.
- Starting B while A runs supersedes A; A cannot overwrite B. Aborting B leaves the preceding complete record. Deleting the node mid-job either discards or aborts safely without a later publish. Saving mid-job reopens the previous complete state.
- Mutating Target/Source content, topology, range, fps/time origin, view/proxy, PAR/format/bbox, or working-space declaration during analysis causes an identity mismatch and discards the result. Mutation after publish invalidates the appropriate output cache. Unrelated manual/review edits remain frame-local.
- Two-donor times, flattened input indices, full donor bbox+apron, current Target for regeneration, channels, view/proxy, nonzero origins, partial output regions, and out-of-order/concurrent renders are correct. A partial region matches the corresponding pixels of the full-region render under the T04 comparison rule.
- Zero/nonzero slip at F leaves F−1/F+1 hashes, cache entries, and pixels unchanged. Return-auto restores exact automatic pixels. Save/reopen and a fresh process reproduce exact same-platform output.

## 6. Remaining B/D/D-T03 gap map

| Gap | Bounded resolution and owner | Evidence/gate | Scope-change rule |
|---|---|---|---|
| B1 | T01 Researcher writes code-ready proxy/geometry/color/unsupported-state addendum | T05 review; B4 observed T15–T17 | New color transform or host setting requires r3 review/approval |
| B2 | Closed in hashed engine contract; no new research | T10 implementation and T14 diff review | Changing cut statistic requires r3 |
| B3 | T03 pre-registered protocol; T11 Researcher calibration on T10 blind core | Frozen numeric thresholds reviewed before T12; final blind freeze T15 | Any post-report retune or protocol deviation requires new calibration and r3 |
| B4 | Post-change real RGBA/proxy/warp/alpha/HDR verification | T15 offline and T16/T17 native; held-out T22 | Threshold change requires new T03/T11 cycle and r3 |
| B5 | Closed at contract level; explicit `INTER_LINEAR` in implementation | T12 code, T14 exact diff | Different interpolation requires parity evidence and r3 |
| B6 | T03 pre-registers held-out manifest and unavailability handling; T22 executes | Different media pair, no retune; unavailable = BLOCKED | No generalization claim or M1 DONE while blocked |
| D1 / D-T03-1 | T08 Implementer compile/link probe only; T16 real Mustafar load | Compile log plus independent runtime node creation/render | GCC 11.2.1 provisioning is allowed; a different ABI claim/toolchain family needs r3 |
| D2 | T07 Implementer selects actual supported CPU flags from pinned OpenCV source | Configure summary and dependency manifest; T14 review | Any dispatch/version change returns for review; new dependency needs r3 |
| D3 | T09 Implementer records Kamino CRT and redistribution mechanism | `dumpbin` evidence and notices; T17 load | Assuming Nuke supplies CRT is FAIL; new redist terms require user handling |
| D4 | T04 Researcher derives numeric cross-platform/partial-region comparison before outputs | T05 approved protocol; T18 comparison | No threshold may be chosen from observed Windows/Linux differences; inability = BLOCKED |
| D5 | T09 Implementer selects grounded Windows private-DLL mechanism or named static fallback | Dependency/build evidence; T17 real load | Global PATH/`SetDllDirectory` host mutation is prohibited; different packaging scope returns for review |
| D6 | T07 Implementer records actual bundled third-party set and notices | Configure summary, manifest, T14 package review | New bundled code/notice obligation returns for review |
| D7 | OpenCV remains pinned 4.12.0; no M1 upgrade task | T07 source hash | Any version float/upgrade requires r3 |
| D-T03-2 | Documentation form now cited in §0; T08 compiles example; T16/T17 instantiate new node | Fresh real-node creation | Registration rewrite beyond documented form returns to bounded research |
| D-T03-3 | Post-change Analyze/Abort/publication/edit-race verification | T16 and independently T17 | No responsive/abort claim without recorded observation |
| D-T03-4 | Post-change single-frame cache isolation | T16 and independently T17 | Neighbor invalidation is FAIL, not accepted host overhead |
| D-T03-5 | Post-change node-deletion observation | T16 and independently T17 | No crash reproduction; one new observation only |
| D-T03-6 | Post-change publication-versus-save observation | T16 and independently T17 | Stale/partial reopen is FAIL |

A blocked or failed prerequisite is never checked DONE. Later independent rows may continue collecting evidence when their own inputs are ready, but final T23 must retain every BLOCKED/FAIL/UNVERIFIED item and cannot declare M1 DONE.

## 7. Allowed implementation and package surface

Only new files under `plugins/motion_alignment/` are in M1 implementation scope. Existing application, editor workflow, r1, contract, and vendored files are not editable.

```text
plugins/motion_alignment/
  CMakeLists.txt
  cmake/Dependencies.cmake
  cmake/Nuke.cmake
  cmake/OpenCV-4.12.0-<platform>.cmake
  engine/MotionAlignment.h
  engine/Analysis.cpp
  engine/Reconstruction.cpp
  engine/Persistence.cpp
  engine/Cache.h
  engine/CalibratedThresholds.h
  cli/MotionAlignCli.cpp
  nuke/MotionAlignNuke.cpp
  nuke/Plugin.cpp
  packaging/dependency-manifest.json
  packaging/linux/ShiftloomMotionAlignNuke17_1.map
  packaging/linux/NOTICE
  packaging/linux/LICENSE.opencv
  packaging/windows/ShiftloomMotionAlignNuke17_1.def
  packaging/windows/NOTICE
  packaging/windows/LICENSE.opencv
```

The CLI consumes a versioned raw-float-RGBA frame manifest; it does not assume OpenCV video decoding, which is disabled in the pinned dependency. The T11 calibration runner uses this manifest from the authorized FFmpeg prototype decode and never imports the prototype's manual ID list. Package manifests include actual source hashes, compiler/CMake versions, CPU flags, third-party set, CRT/DLL mechanism, and install layout. T14 reviews every file above, not merely `.cpp` files.

## 8. Numbered ordered gates and bounded tasks

Execution follows these numbers exactly. Research and protocol tasks do not authorize implementation. A failure stops its dependent behavior, but an independent platform/evidence row may continue as explicitly stated so blockers are not hidden.

### Documentation, review, and approval gates

- [ ] **T01: Freeze host proxy, geometry, and unsupported-state semantics.**
  - **Owner and sole check-off:** Researcher.
  - **Inputs/order:** Hashed engine contract §§1/11/12, hashed T03 contract §§3/4/7, and §4.1 of this revision; no media or host launch.
  - **Actions:** Produce `docs/implementation/motion-alignment-host-proxy-contract-r2.md` with code-ready pseudocode, exact aspect predicate, origin/proxy/view mapping, and cited host metadata sources. Resolve whether conflicting declared color interpretation is detectable; otherwise mark that specific detection BLOCKED.
  - **Verifier:** Independent Reviewer checks every operation against B1/T03 evidence and rejects speculative color APIs or ungrounded tolerances.
  - **Evidence/deliverable:** The addendum and review findings; no changes to r1 contracts.
  - **DONE:** Every conversion/geometry/unsupported step is exact and no host parity with FFmpeg is claimed.
  - **FAIL/stop:** Ambiguous working space, silent clamp/crop/stretch, unsupported-state concealment, or invented API blocks T05; new color-management scope escalates to r3.
  - **Next gate:** T02.

- [ ] **T02: Freeze regeneration, persistence, and total memory accounting.**
  - **Owner and sole check-off:** Researcher.
  - **Inputs/order:** T01, engine contract §§9–10, T03 request/cache evidence, and §4.2–§4.3.
  - **Actions:** Produce `docs/implementation/motion-alignment-memory-contract-r2.md`; complete residual-ring bytes, ownership/lifetimes, `C_cv`/`H` measurement, concurrency multiplier, Target regeneration checkout, and exact automatic-state restoration semantics.
  - **Verifier:** Independent Reviewer independently recalculates each fixed byte count and checks two-MA1, direct/single/two-warp, partial-region, and R-concurrent cases.
  - **Evidence/deliverable:** Formula, worked 1280×720 example with symbolic `C_cv/H` left as measurements, and API lifetime table. The example must not fabricate OpenCV/host memory values.
  - **DONE:** Persisted payload and all scratch/host categories reconcile; no flow payload or hidden cache is required for reopen.
  - **FAIL/stop:** Missing concurrent/host copies, unbounded full-clip storage, or unaccounted scratch blocks T05; adding a disk/farm cache requires r3.
  - **Next gate:** T03.

- [ ] **T03: Pre-register blind B3 calibration and B6 generalization protocols.**
  - **Owner and sole check-off:** Researcher.
  - **Inputs/order:** T02, engine contract §§7–8, authorized prototype code paths, and the sealed-report constraint. No residual output or 44-report membership is inspected.
  - **Actions:** Write `docs/implementation/motion-alignment-blind-protocol-r2.md` before T11 output exists. Pre-register exact aggregate residual-threshold derivation formulas, no-manual-input rules, 532,611/747 freeze order, nine-false-confidence handling, separate numerical/visual/rendered post-checks, and B6 different-media manifest/eligibility. Name the authorized media paths/resources or explicitly record held-out media unavailable.
  - **Verifier:** Independent Reviewer confirms formulas are fixed before data inspection and exclude legacy counts, manual labels, per-index flags, and accepted-output fitting.
  - **Evidence/deliverable:** Protocol, sealed-input inventory, and B6 availability statement.
  - **DONE:** Numeric B3 derivation and B6 pass/fail/unavailable rules are reproducible and require no later judgment to choose a threshold.
  - **FAIL/stop:** Any `e.g.` threshold choice, manual-output input, report leakage, missing exact derivation, or count target blocks T05. No suitable calibration path or unavailable B6 is recorded honestly; B6 unavailability need not block implementation but blocks final DONE.
  - **Next gate:** T04.

- [ ] **T04: Pre-register the D4 numerical comparison protocol.**
  - **Owner and sole check-off:** Researcher.
  - **Inputs/order:** T03, hashed reuse contract D4/§3.5, T02 memory/precision contract, and the pinned OpenCV arithmetic configuration. No Windows/Linux output differences are available or consulted.
  - **Actions:** Write `docs/implementation/motion-alignment-parity-protocol-r2.md`. Derive numeric tolerances from the frozen f32 operation graph/compiler assumptions, or record that a defensible tolerance cannot be derived. Define exact decision/donor/weight comparisons separately from pixel/residual and partial-region comparisons.
  - **Verifier:** Independent Reviewer checks the derivation and that no tolerance is selected from observed differences.
  - **Evidence/deliverable:** Numeric protocol with derivation, comparison commands/metrics, and explicit BLOCKED status if no defensible value exists.
  - **DONE:** Every T18 comparison has a pre-registered numeric criterion; exact decisions remain exact regardless of pixel tolerance.
  - **FAIL/stop:** Un-grounded constants, observed-max-as-tolerance, or missing partial-region rule blocks T05/T18 and final pixel-parity DONE.
  - **Next gate:** T05.

- [ ] **T05: Independently review r2 and all four prerequisite protocols.**
  - **Owner and sole check-off:** Independent Reviewer who did not author the plan or protocols.
  - **Inputs/order:** Exact r2, T01–T04 deliverables, hashed r1/contracts, and all seven findings/gap mappings.
  - **Actions:** Check all tasks for acyclic build order, one check-off owner, grounded APIs/commands/tolerances, complete controls, memory reconciliation, blind separation, and actual DONE/FAIL rules. Produce `docs/reviews/motion-alignment-plugins-plan-r2-review.md` with the exact r2 SHA-256.
  - **Verifier:** A second review round is required for any corrected revision; the Orchestrator only tracks the verdict.
  - **Evidence/deliverable:** Independent exact-revision verdict and resolved findings list.
  - **DONE:** No acceptance-blocking finding remains against the exact reviewed revision.
  - **FAIL/stop:** Any finding returns to Planner for r3; no implementation or user-approval inference.
  - **Next gate:** T06.

- [ ] **T06: Obtain explicit M1 user approval, including control behavior and evidence runs.**
  - **Owner and sole check-off:** Orchestrator.
  - **Inputs/order:** T05-passed r2 and protocols, §3 controls, B3/B6 resource requirements, and named build/runtime prerequisites.
  - **Actions:** Present only M1 and its exact controls/calibration/verification scope; record the user's explicit revision-specific response and any B6 media unavailability.
  - **Verifier:** Independent Reviewer confirms the recorded approval names the same revision and does not include deferred hosts or Shiftloom scope.
  - **Evidence/deliverable:** Approval record tied to the reviewed r2 hash; none exists at plan authoring time.
  - **DONE:** Explicit user approval authorizes M1 implementation and the bounded B3 evidence run.
  - **FAIL/stop:** Silence, general continue, requested changes, or deferred-scope ambiguity leaves implementation blocked and returns for r3 as needed.
  - **Next gate:** T07.

### Build prerequisites and implementation gates

- [ ] **T07: Configure and install the pinned shared OpenCV dependency.**
  - **Owner and sole check-off:** Implementer D (dependency qualification only).
  - **Inputs/order:** T06, user/orchestrator-supplied `OPENCV_4_12_0_SRC` and official tarball/tag hashes, hashed reuse contract, and actual pinned `CMakeLists.txt`/CPU-detection files.
  - **Actions:** Verify source hash; use actual supported flags only. For Linux, run the reuse-contract module/codec/parallel flags with `-DCPU_BASELINE=SSE2 -DCPU_DISPATCH="" -DBUILD_SHARED_LIBS=ON -DCMAKE_CXX_FLAGS="-fno-fast-math -ffp-contract=off"`, then `cmake --build build/opencv-4.12.0-linux -j2` and `cmake --install build/opencv-4.12.0-linux --prefix "$OPENCV_PREFIX"`. Record `OPENCV_CMAKE_DIR`. Never use r1's `REQUIRE_NONE_VARIANCE` placeholder. Repeat with `/fp:strict` on Windows during T09. Capture full configure summary and actual third-party set/notices.
  - **Verifier:** Independent Reviewer checks source hashes, supported CPU flags, disabled OpenCL/IPP/TBB/OpenMP/FFmpeg, and D2/D6 manifest.
  - **Evidence/deliverable:** Configure/build/install logs and `cmake/OpenCV-4.12.0-linux.cmake` plus dependency manifest input.
  - **DONE:** Reproducible core/imgproc/video shared install exists with identical documented CPU policy and no unlisted third-party content.
  - **FAIL/stop:** Hash mismatch, unsupported/default-undocumented dispatch, unexpected dependency, or failed build leaves this prerequisite not DONE; version change/new dependency requires r3.
  - **Next gate:** T08.

- [ ] **T08: Qualify Linux NDK compilation/linking only.**
  - **Owner and sole check-off:** Implementer D.
  - **Inputs/order:** T07, `/opt/Nuke17.1v1`, GCC/CMake inventory, and the actual `NormaliseExecute.cpp` registration example.
  - **Actions:** Run `c++ -std=c++17 -D_GLIBCXX_USE_CXX11_ABI=1 -fPIC -shared /opt/Nuke17.1v1/Documentation/NDKExamples/examples/NormaliseExecute.cpp -I/opt/Nuke17.1v1/include -L/opt/Nuke17.1v1 -lDDImage -o build/ma-qualification/NormaliseExecute.so`; record compiler version and `nm -D --undefined-only build/ma-qualification/NormaliseExecute.so`. Do not launch Nuke and do not mark runtime D1 complete.
  - **Verifier:** Independent Reviewer checks the exact command/log and unresolved symbols against `libDDImage.so`; T16 owns load/runtime.
  - **Evidence/deliverable:** Probe binary, command/version logs, undefined-symbol report, and explicit `D1 compile/link only` status.
  - **DONE:** The unmodified example compiles and links with C++17/new ABI and all expected NDK symbols resolve at link inspection. Runtime remains open.
  - **FAIL/stop:** Compile/link failure or unexpected `abi:cxx11` symbols leaves Linux BLOCKED, not DONE; provision documented GCC 11.2.1 or report the blocker. A different toolchain/ABI claim requires r3.
  - **Next gate:** T09.

- [ ] **T09: Qualify Windows OpenCV/CRT/private packaging prerequisites.**
  - **Owner and sole check-off:** Implementer D.
  - **Inputs/order:** T08 status (for order only, not Linux runtime proof), T07 source, Kamino-3 VS2022 vc143 14.44.35207/CMake 3.31.6, `C:\Program Files\Nuke17.1v2`, and actual CRT/redist terms.
  - **Actions:** Configure/build/install Windows OpenCV with the same SSE2/no-dispatch/module flags and `/fp:strict`; record actual installed CRT with `dumpbin /dependents` on produced DLLs. Select a documented private resolution mechanism or the reuse contract's named static fallback. Do not mutate global PATH or use process-global `SetDllDirectory`. Capture export/dependent audits and notices. No Nuke launch.
  - **Verifier:** Independent Reviewer checks D3/D5 evidence and prohibits presumed host CRT or entry-point-too-late DLL resolution claims.
  - **Evidence/deliverable:** Windows dependency manifest, build logs, CRT/DLL mechanism, `dumpbin` outputs.
  - **DONE:** Windows private package prerequisites are reproducible and all redistribution notices/mechanisms are named; runtime load remains T17.
  - **FAIL/stop:** Unresolved CRT/DLL search/terms or build failure leaves Windows BLOCKED. Static fallback is permitted by the hashed contract; different global installer/host mutation requires r3 and user handling.
  - **Next gate:** T10.

- [ ] **T10: Implement the threshold-free blind analysis core.**
  - **Owner and sole check-off:** Implementer A.
  - **Inputs/order:** T01/T02 specifications, T06 approval, and T07 shared OpenCV install. T08/T09 are independent NDK package prerequisites, not inputs to this CLI task.
  - **Actions:** Implement only `MotionAlignment.h`, `Analysis.cpp`, `Persistence.cpp`, `Cache.h`, and raw-manifest CLI analysis/audit paths. Compute all-pairs, fine/interval evidence, exposure, raw residuals, and per-frame automatic evidence without residual accept/reject thresholds or the 44 list. Implement MA1, two-entry full-content cache, counters, cancellation, raw float I/O, and memory instrumentation. Compile with `cmake -S plugins/motion_alignment -B build/ma-cli -DSHIFTLOOM_MA_BUILD_CLI=ON -DOpenCV_DIR="$OPENCV_CMAKE_DIR" -DCMAKE_BUILD_TYPE=Release && cmake --build build/ma-cli --target shiftloom_motion_align -j2`. Write no tests.
  - **Verifier:** Implementer A supplies build evidence; Independent Reviewer later checks exact diff and T11 checks protocol compliance.
  - **Evidence/deliverable:** Exact commit/file list, build log, raw-manifest schema, no-threshold statement, memory counters.
  - **DONE:** Build succeeds; core can emit blind raw residuals/decisions for every frame and proves `N_target×N_source` initial comparisons without requiring B3 thresholds.
  - **FAIL/stop:** Any manual list/legacy count, threshold guess, missing pair/frame, nondeterministic ordering, or build error stops T11; unknown algorithm behavior goes to separate debugging/research, not in-place discovery.
  - **Next gate:** T11.

- [ ] **T11: Execute B3 blind calibration and freeze thresholds.**
  - **Owner and sole check-off:** Researcher.
  - **Inputs/order:** T03 protocol, T10 core, authorized FFmpeg/prototype media resources, and no 44-report or accepted-output access.
  - **Actions:** Decode to raw manifest with the protocol's recorded FFmpeg version/filter; run `shiftloom_motion_align analyze --generated "$GENERATED_RAW" --target "$TARGET_RAW" --out work/ma-r2/blind.ma1` and `shiftloom_motion_align audit --analysis work/ma-r2/blind.ma1 --report work/ma-r2/blind-residuals.csv`. Apply only T03's pre-registered aggregate rule; freeze numeric thresholds before any per-index/report inspection. Record all 747 raw decisions and initial 532,611 comparisons as calibration evidence, separate from the later final T15 freeze.
  - **Verifier:** Independent Reviewer audits input hashes, commands, sealed-report custody, aggregate derivation, and absence of legacy-count/manual-output fitting.
  - **Evidence/deliverable:** `docs/verification/motion-alignment-b3-r2.md`, frozen threshold table, aggregate distributions, blind artifact hashes.
  - **DONE:** Numeric thresholds and derivation exactly match T03 and are independently reproduced from the blind aggregate artifact.
  - **FAIL/stop:** Any report/manual/contact, per-index tuning, count target, changed derivation, or missing 747/532611 coverage leaves B3 BLOCKED; T12 cannot invent thresholds.
  - **Next gate:** T12.

- [ ] **T12: Integrate frozen thresholds and generated-only reconstruction.**
  - **Owner and sole check-off:** Implementer A.
  - **Inputs/order:** T11 frozen table, T01/T02 contracts, T10 core; no post-check data.
  - **Actions:** Add only `CalibratedThresholds.h`, `Reconstruction.cpp`, and necessary approved CLI changes. Implement accepted-direct/review gates, direct/one-warp/two-warp output, deterministic DIS regeneration, explicit `INTER_LINEAR`, reflect101, premultiplied blend, fallback/manual slip/return-auto, and residual ring. Compile with T10's exact command. Do not alter frozen formulas or write tests.
  - **Verifier:** Independent Reviewer later checks threshold bytes against T11 and generated-only API; verification worker owns T15 behavior.
  - **Evidence/deliverable:** Exact commit, build log, threshold provenance, memory-instrumentation results.
  - **DONE:** Build succeeds; reconstruction has no Target-pixel parameter, regeneration follows T02, and no threshold differs from T11.
  - **FAIL/stop:** Target output, changed threshold/algorithm, missing slip/return-auto, unbounded memory, or compile error stops integration and returns for separate diagnosis/review.
  - **Next gate:** T13.

- [ ] **T13: Implement the complete Nuke 17.1 node and both packages.**
  - **Owner and sole check-off:** Implementer B.
  - **Inputs/order:** T12, T03 NDK contract/§0 registration evidence, T08 compile qualification, T09 Windows package qualification, and §3 approved controls.
  - **Actions:** Implement Target input 0/Source input 1, flattened donors, Target regeneration checkout, requests/hash/view/proxy/bbox/PAR/channels/partial regions, `Iop, Executable`, all §3 controls, publication/supersession/deletion/input identity handling, and native persistence. Complete all CMake/package/export/notice/manifest files in §7. Build Linux with `cmake -S plugins/motion_alignment -B build/ma-n171-linux -DCMAKE_PREFIX_PATH="/opt/Nuke17.1v1;$OPENCV_PREFIX" -DNUKE_ROOT=/opt/Nuke17.1v1 -DOpenCV_DIR="$OPENCV_CMAKE_DIR" -DCMAKE_CXX_COMPILER="$NUKE_CXX" -DCMAKE_BUILD_TYPE=Release && cmake --build build/ma-n171-linux --target ShiftloomMotionAlignNuke17_1 -j2`. Build Windows in PowerShell with `cmake -S plugins/motion_alignment -B build/ma-n171-win -G "Visual Studio 17 2022" -A x64 -DCMAKE_PREFIX_PATH="C:/Program Files/Nuke17.1v2;$env:OPENCV_PREFIX" -DNUKE_ROOT="C:/Program Files/Nuke17.1v2" -DOpenCV_DIR="$env:OPENCV_CMAKE_DIR" && cmake --build build/ma-n171-win --config Release --target ShiftloomMotionAlignNuke17_1`. Record actual commands and environment outputs. Do not launch hosts or write tests.
  - **Verifier:** Independent Reviewer owns T14 exact review; Implementer B supplies only build/package evidence.
  - **Evidence/deliverable:** Exact commit and complete file list, both build logs or individual blocker, exports/dependents/RUNPATH, notices and manifests.
  - **DONE:** Available platform targets compile/link; every control has a real handler; package surface is complete and no Target-output mode or worker host call exists. Individual unavailable build rows remain INCOMPLETE.
  - **FAIL/stop:** Stub control, reversed inputs, missing request/hash/persistence/package file, undeclared checkout, or introduced build error prevents T14 approval; no host behavior is claimed.
  - **Next gate:** T14.

- [ ] **T14: Independently review the exact complete M1 diff and packages.**
  - **Owner and sole check-off:** Independent Reviewer who did not implement M1.
  - **Inputs/order:** Exact T10/T12/T13 commits plus every T07–T09 manifest/package file and protocol; no uncommitted edits.
  - **Actions:** Review all source, CMake, raw schema, thresholds, Linux `.map`, Windows `.def`, dependency manifests, NOTICE/LICENSE files, and build evidence. Recheck all seven findings and B/D mappings. Produce `docs/reviews/motion-alignment-m1-r2-final-diff-review.md` with commit/file hashes.
  - **Verifier:** A separate verification worker supplies no source verdict; this Reviewer owns review approval only, not runtime approval.
  - **Evidence/deliverable:** Exact-diff verdict and resolved findings or bounded repair list.
  - **DONE:** No acceptance-blocking source/package/build finding remains in the exact final commits.
  - **FAIL/stop:** Any omitted packaging file, speculative API, ungrounded tolerance, unreviewed change, or unresolved build finding keeps M1 unreviewed and returns for bounded repair/re-review.
  - **Next gate:** T15.

### Blind offline and independent native verification gates

- [ ] **T15: Verify offline behavior and freeze final blind decisions before reports.**
  - **Owner and sole check-off:** Verification Worker A.
  - **Inputs/order:** T14-passed binary, T03/T04 protocols, T11 calibration, authorized raw media, real RGBA transparent/negative/HDR/nonzero-origin inputs, and §10 testing safety copied inline if an agent is delegated.
  - **Actions:** Run analyze/render/audit twice and in separate processes; record 532,611 initial comparisons and 747 final decisions, all residuals, method/donor/weight data, cancellation/old-state preservation, memory at measured R/C_cv/H, exact same-platform output hashes, slip zero/nonzero/return-auto, and generated-only sentinels. Freeze artifact hashes before T21. Do not consult legacy counts or the 44 reports.
  - **Verifier:** Independent Reviewer checks commands/artifacts and signs only the blind-freeze evidence, not M1 DONE.
  - **Evidence/deliverable:** `docs/verification/motion-alignment-offline-r2.md`, raw artifacts, memory table, frozen decision/output hashes.
  - **DONE:** All offline protocol criteria pass; B4 proxy/alpha/HDR cases are observed; exact reopen/process/slip/auto pixels pass and final blind decisions are frozen.
  - **FAIL/stop:** Missing coverage, report leakage, Target pixels, nondeterminism, memory overrun, or protocol failure blocks primary host promotion and triggers separate debugging from collected evidence.
  - **Next gate:** T16.

- [ ] **T16: Independently verify Nuke 17.1v2 on Mustafar Linux.**
  - **Owner and sole check-off:** Verification Worker B.
  - **Inputs/order:** T15-passed package, Mustafar `/opt/Nuke17.1v2`, T08 compile evidence, and §10 procedures copied in full into the testing prompt. Do not supply Windows results.
  - **Actions:** In fresh real Nuke 17.1v2, instantiate the node and execute §5's complete runtime matrix, §3's complete control workflow, generated-only/precision/geometry checks, exact save/reopen/separate-process output, and D1/D-T03-2 through D-T03-6. Include concurrent/out-of-order/partial-region and view/proxy/bbox/PAR/channel/hash checks; zero/nonzero F-only slips with F−1/F+1 hash/pixel preservation; A/B supersession, deletion, saving, and input mutation. Record v2-only artifacts and seal them for T18.
  - **Verifier:** Independent Reviewer examines fresh host logs/screenshots/output hashes; no already-evidenced failure is rerun.
  - **Evidence/deliverable:** `docs/verification/motion-alignment-mustafar-17.1v2-r2.md` and sealed MA1/output artifacts.
  - **DONE:** Every Mustafar v2 runtime gate has observed PASS, including load/render/abort/publication/races and exact same-platform determinism.
  - **FAIL/stop:** Any crash/hang/stale publish/neighbor invalidation/geometry or output mismatch leaves the named gates FAIL/BLOCKED, never DONE. T17 may still collect independent Windows evidence.
  - **Next gate:** T17.

- [ ] **T17: Independently verify Nuke 17.1v2 on Kamino-3 Windows.**
  - **Owner and sole check-off:** Verification Worker C.
  - **Inputs/order:** T15-passed Windows package, Kamino-3 `C:\Program Files\Nuke17.1v2`, T09 package evidence, and §10 procedures copied in full. Linux T16 artifacts remain sealed and are not supplied.
  - **Actions:** Independently execute the same fresh-node/runtime/control matrix as T16, plus CRT/private-DLL resolution and export isolation. Save/reopen and separate-process exact pixels are required. Seal Windows MA1/output artifacts for T18.
  - **Verifier:** Independent Reviewer checks that observations are genuinely Windows/native and not copied Linux expectations.
  - **Evidence/deliverable:** `docs/verification/motion-alignment-kamino-17.1v2-r2.md` and sealed artifacts.
  - **DONE:** Every Kamino v2 runtime and packaging gate has observed PASS.
  - **FAIL/stop:** Load/CRT/DLL/runtime/control/determinism failure leaves named Windows gates incomplete; T18 cannot claim cross-platform parity but v1/v3 rows may continue independently.
  - **Next gate:** T18.

- [ ] **T18: Cross-compare the sealed same-point-release v2 artifacts.**
  - **Owner and sole check-off:** Independent Reviewer.
  - **Inputs/order:** T16 and T17 sealed artifacts and T04 pre-registered D4 protocol; no retuning or new output generation.
  - **Actions:** Compare exact automatic decisions, donors, flags, blend weights, residuals/pixels/partial regions under T04. Record any platform difference and its affected behavior.
  - **Verifier:** A second independent evidence review round if any finding requires correction; no implementer self-comparison substitutes.
  - **Evidence/deliverable:** `docs/verification/motion-alignment-17.1v2-cross-platform-r2.md`.
  - **DONE:** Both primary hosts passed independently and every exact/D4 comparison passes the pre-registered criteria.
  - **FAIL/stop:** Missing primary evidence, undefined D4 tolerance, decision mismatch, or out-of-criteria pixels blocks parity and final DONE; never widen D4 from observed differences.
  - **Next gate:** T19.

- [ ] **T19: Verify Nuke 17.1v1 Linux as a separate compatibility row.**
  - **Owner and sole check-off:** Verification Worker B.
  - **Inputs/order:** T15-passed package, local/Mustafar v1 as available, and §10 procedures copied in full. Primary v2 parity status does not substitute for v1.
  - **Actions:** Run fresh-node registration, Analyze/Abort/publish/reopen, generated-only render, donor/view/proxy/bbox/PAR/channel/hash/partial-region, slip/neighbor/return-auto, concurrent/out-of-order, and exact same-process/reopen determinism. Record actual host release.
  - **Verifier:** Independent Reviewer compares v1 evidence against the same criteria without inferring ABI equivalence.
  - **Evidence/deliverable:** `docs/verification/motion-alignment-nuke-17.1v1-r2.md`.
  - **DONE:** Every v1 compatibility observation passes in a real v1 host.
  - **FAIL/stop:** Unavailable host or any mismatch leaves v1 BLOCKED/INCOMPLETE and final M1 not DONE; no substitution by v2.
  - **Next gate:** T20.

- [ ] **T20: Verify Nuke 17.1v3 Linux as a separate compatibility row.**
  - **Owner and sole check-off:** Verification Worker B.
  - **Inputs/order:** T15-passed package, Mustafar `/opt/Nuke17.1v3`, and §10 procedures copied in full. Primary/v1 evidence is not a substitute.
  - **Actions:** Execute the T19 compatibility matrix in a fresh real v3 host and record exact release/output evidence.
  - **Verifier:** Independent Reviewer examines v3-specific evidence.
  - **Evidence/deliverable:** `docs/verification/motion-alignment-nuke-17.1v3-r2.md`.
  - **DONE:** Every v3 compatibility observation passes in a real v3 host.
  - **FAIL/stop:** Unavailable host or any mismatch leaves v3 BLOCKED/INCOMPLETE and final M1 not DONE.
  - **Next gate:** T21.

### Post-freeze and completion gates

- [ ] **T21: Open the 44-report post-check without changing the frozen algorithm.**
  - **Owner and sole check-off:** Independent Reviewer.
  - **Inputs/order:** T15 frozen blind decisions, T16–T20 host evidence, and the now-revealed 44 reports including nine false-confidence cases.
  - **Actions:** Produce three separate result sets: (a) numerical spatial/temporal residuals under T03/T11 thresholds; (b) adjacent-frame visual motion judgment, including the nine false-confidence cases; (c) rendered provenance/geometry showing Target 533→generated G508 and Target 534 beginning the new shot. Record legacy method counts only if encountered as descriptive output, never as targets. Do not alter thresholds, flags, donors, or code.
  - **Verifier:** A separate independent evidence reviewer checks the three sets are not conflated and the freeze predates report access.
  - **Evidence/deliverable:** `docs/verification/motion-alignment-reported-postcheck-r2.md` with per-frame outcomes and rendered comparison evidence.
  - **DONE:** All three T03 pre-registered post-check criteria pass with no manually influenced or per-index-derived product change.
  - **FAIL/stop:** Any failed criterion remains a finding and triggers separate debugging/new calibration review; no retune in this task.
  - **Next gate:** T22 for independent held-out evidence even if T21 has a finding.

- [ ] **T22: Evaluate held-out/generalization performance on different media.**
  - **Owner and sole check-off:** Verification Worker A.
  - **Inputs/order:** T03 B6 manifest/protocol and the frozen T15 implementation; no 44-report-derived changes.
  - **Actions:** Run the frozen engine on the different held-out pair(s), record all decisions/residuals, adjacent-frame visual review, geometry/alpha/HDR behavior, and generalization outcome. If T03 recorded no eligible media, do not substitute calibration data; record BLOCKED.
  - **Verifier:** Independent Reviewer verifies media independence, frozen hashes, and no threshold/count retuning.
  - **Evidence/deliverable:** `docs/verification/motion-alignment-heldout-r2.md` or an explicit unavailable-media blocker.
  - **DONE:** Every pre-registered B6 criterion passes on genuinely different media with the frozen algorithm.
  - **FAIL/stop:** Unavailable held-out data, failed generalization, or any post-freeze tuning leaves B6 BLOCKED/FAIL and prevents M1 DONE.
  - **Next gate:** T23.

- [ ] **T23: Issue the final M1 evidence verdict.**
  - **Owner and sole check-off:** Independent Reviewer who did not implement M1.
  - **Inputs/order:** T14 exact-diff review and T15–T22 evidence, plus all open B/D/D-T03 statuses.
  - **Actions:** Produce `docs/verification/motion-alignment-m1-r2-verdict.md` listing each task, host minor, protocol, and blocker separately. Distinguish implementation, source review, runtime verification, held-out generalization, and user approval.
  - **Verifier:** Orchestrator checks only that the report preserves every FAIL/BLOCKED/UNVERIFIED item; it owns no technical verdict.
  - **Evidence/deliverable:** Exact final M1 DONE or INCOMPLETE verdict with no deferred-host scope mixed in.
  - **DONE:** Every M1 task and required runtime/B6 gate is DONE, exact final packages are independently reviewed, and no M1 blocker remains.
  - **FAIL/stop:** Any blocked qualification, unavailable B6, missing host/minor evidence, or unresolved finding yields M1 INCOMPLETE and names the missing gate. No overall/deferred feature claim.
  - **Next gate:** No further r2 work. Regression tests and deferred milestones require their own later reviewed scope; publishing requires separate explicit user approval.

## 9. Build/verification command resources and prohibited shortcuts

- Working directory for project builds: `/home/npittas/.t3/projects/shiftloom`. Dependency builds use only `build/opencv-4.12.0-<platform>` and `build/ma-*`; no global/home/drive/mount discovery.
- `OPENCV_4_12_0_SRC`, `OPENCV_PREFIX`, and `OPENCV_CMAKE_DIR` are concrete outputs of T07/T09, not guessed paths. `NUKE_ROOT` and `CMAKE_PREFIX_PATH` use the actual installed NDK config. No placeholder configure flag is valid merely because it appears in r1.
- CLI media is a raw-float manifest produced by the protocol's recorded FFmpeg invocation; OpenCV FFmpeg remains OFF. Media paths and FFmpeg version/filter are recorded in T11/T15 evidence. No media processing occurs in this planning task.
- Export inspection: `nm -D --defined-only <plugin>.so`, `nm -D --undefined-only <probe>.so`, `readelf -d <plugin>.so`, `ldd <plugin>.so`, `dumpbin /exports <plugin>.dll`, and `dumpbin /dependents <dll>` as applicable. Real load behavior is never inferred from these static inspections.
- No tolerance, runtime latency, host cache behavior, binary compatibility, or third-party content may be filled with a guessed value. Any unresolved fact retains its named owner and gate.
- New failures receive a separate debugging task from collected evidence; debugger and implementer are separate, followed by exact-diff independent review. No crash reproduction and no TDD/tests during implementation.
- Any implementation or threshold change after T15 invalidates the blind freeze and every downstream comparison. It requires a new exact-diff review and a new T15 blind freeze before T21; affected primary/cross-platform/minor checks are repair-verified as new observations. An already-evidenced failure is not rerun under a reproduction label.

## 10. Mandatory inline procedures for every future testing-agent prompt

No testing agent is launched by this planning task. Any delegation of T15–T20 or T22, whether offline or native UI, must reproduce the following instructions **in full inside that agent's prompt**. A document link is not compliance. Missing instructions stop all tests, and the testing agent must report the omission instead of starting.

1. **Observe and use the mouse safely.** Use Agent Desktop and its bundled computer-use skills, never Orca or Paseo. Keep `agent-desktop-accessibility.service` active on Linux. Take a fresh screenshot/accessibility observation before each action. Prefer stable accessible names/roles, keyboard navigation, and numeric fields. For anything that cannot be controlled another way, move the mouse to the freshly observed control center, click once, and re-observe the resulting value/state. Never reuse stale coordinates, double-click blindly, or treat a click receipt as success. Record unsupported physical gestures and use the normal accessible keyboard/numeric alternative.
2. **Never close active, generation, or stalled work.** NEVER close, quit, kill, or crash Nuke or Shiftloom while any analysis/render/task is running or any generation has been sent to ComfyUI. The app's job list showing nothing is not proof that ComfyUI finished. All tasks must have finished or stalled. Even for a stalled task, stop and ask the Orchestrator; the Orchestrator asks the user, and the app closes only after the user answers. Cancel only the verification job started by the agent, wait for cancellation to finish, and re-observe. Never use `pkill`, Task Manager, process kill, or forced window destruction.
3. **Close and reject dialogs.** For ordinary properties/file/render dialogs, use **Cancel** or Escape unless the exact verification step requires **OK**. For a file chooser, choose **Cancel** unless the prompt supplied the exact disposable file. For an error dialog, record its text, click **OK** once, and stop that check. Do not accept licenses, SDK terms, firewall prompts, or other agreements; stop and ask the Orchestrator.
4. **Accept dialogs only within the fixture.** Choose **Save/Yes/OK** only when the exact step requires saving the supplied disposable Nuke script or accepting the expected render/analysis operation. Choose **No/Don't Save** only for an explicitly authorized disposable fixture. Choose **Cancel** whenever unsure. For a render/execute panel, cancel only the agent's own job and observe that it stopped.
5. **Exit Nuke normally.** Only after rule 2 is satisfied, use **File → Exit** or Ctrl+Q. Answer save prompts using rules 3–4 and observe normal closure. If Exit is unavailable or Nuke is hung, stop and report; never force-close.
6. **Unexpected state or crash.** Capture the existing dialog/log/crash data and stop. Do not reproduce an already-evidenced crash/failure. Repair verification later is a new observation of changed behavior with its own evidence.
7. **Wait limits and application scope.** No sleep/timeout/wait/poll may exceed 15 seconds except during actual live testing. Do not launch or test Nuke 17.0, After Effects, or Shiftloom under this M1 prompt. Do not close any application while its work is active or stalled without rule 2's user safeguard.

## 11. Current status

R2 is an M1-only, independently reviewable execution plan with bounded owners for every known remaining gap. T01–T04 must freeze their protocols before T05 review; T06 is explicit user approval; implementation begins only at T07. D1 runtime, D-T03-3 through D-T03-6, B4, B6, and all host behavior remain unverified. Nothing in this document is review-approved, user-approved, built, tested, or declared DONE.
