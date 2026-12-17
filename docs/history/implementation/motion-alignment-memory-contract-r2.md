# Motion Alignment M1 — memory contract R2 (T02 deliverable)

**Status:** RESEARCH DRAFT for independent review (T05). Not review-approved, not user-approved, not implementation-authorized.
**Author:** Researcher (T02). **Inputs:** plan r2 §4.2–§4.3 and finding dispositions; engine contract r1 §9–§12 (hash `e27fbd97…ba3e7c8`); plan-r2 review finding 3; prototype `match_frames.py` source lines; `docs/design/revision-02-requirements.md`.
**No measurement in this document is a runtime observation.** Every fixed byte count is derived from cited source shapes; `C_cv`, `H`, `S_proc` and `R` are explicitly left as later measured quantities (§7). No value is extrapolated from allocation string lengths and no estimate is presented as measured.

## 1. Verified descriptor arithmetic (review finding 3 correction)

Prototype `match_frames.py` L23–29 (verified source): for each of the three fields (`motion`, `innovation`, `detail`) on a 640×360 float32 proxy frame, two **disjoint interleaved spatial samples** are stacked:

```python
out[k].append(np.stack([field[::3,::4].flatten(), field[1::3,2::4].flatten()]))
```

- `field[::3,::4]` on 360×640 → shape (120, 160) = 19,200 float32 elements.
- `field[1::3,2::4]` on 360×640 → shape (120, 160) = 19,200 float32 elements (disjoint rows 1,4,… and cols 2,6,…).
- Per field per frame: 2 × 19,200 × 4 B = **153,600 B**.
- Three fields × two samples = **six float arrays per frame per input**: 6 × 76,800 B = **460,800 B/frame/input**.

This supersedes engine contract r1 §10's "259,200 B ≈ 253 KiB" figure, which used ⌈640/4⌉ = 90 instead of 160 columns and is arithmetically wrong (640/4 = 160 exactly; `⌈⌉` was misapplied). The r1 plan-r2 §4.3 line `259,200 bytes per cached frame/input` is corrected everywhere below. Two 16-frame caches (one per input):

> **2 × 16 × 460,800 = 14,745,600 B ≈ 14.06 MiB** for descriptor arrays alone.

The engine contract's fine-pass arithmetic remains correct as shape evidence: `[1::3,1::3]` of 960×540 → 180×320 = 57,600 f32 = 225 KiB/frame (L26, `fine slice`); phase/appearance descriptors 48×27 f32 = 5,184 B/frame (`5,184N` total).

## 2. Symbols and dimensional formula

| Symbol | Meaning | Status |
|---|---|---|
| `P` | full proxy output pixels = `full_w × full_h` at current proxy scale | symbolic |
| `Q = 640×360 = 230,400` | initial-analysis proxy | fixed |
| `F = 960×540 = 518,400` | fine-check proxy | fixed |
| `N_t, N_s` | Target / Source frame counts | symbolic |
| `N = N_t + N_s` | total frames | symbolic |
| `D = 460,800 B` | verified six-array descriptor bytes per frame per input (§1) | fixed |
| `R` | actually concurrent render instances (observed, recorded) | measured |
| `M` | serialized MA1 bytes (ASCII, actual size measured on write) | measured |
| `M'` | parsed in-memory MA1 record bytes (native structs; measured via instrumentation counter, not assumed = 2M) | measured |
| `C_cv` | measured OpenCV-internal scratch per active render (DIS internals, buffers, allocator overhead) | measured |
| `H` | measured host-owned request/output cache bytes (Nuke row caches, host buffers) | measured |
| `S_proc` | measured process RSS/peak working set delta attributable to the plug-in | measured |

**Total observed process memory is reported as:**

```
S_proc ≈ 2·M' + native_keyable_state(N)
       + A_analysis(R_active_jobs)
       + R × (112P + 5,529,600 + C_cv)
       + H + transient_strings + library_constant
```

No term may be left implicit. Each term is itemized in §3–§6.

## 3. Fixed analytical bounds (no measurement required)

### 3.1 Initial analysis (streamed, both inputs)

Admission: at most **16 initial proxy frames per input resident** (plan r2 §4.3 cap; engine contract §10 "16 proxy frames cap").

| Object | Formula | At cap |
|---|---|---|
| Initial six-array descriptors, both inputs | `2 × 16 × D` | **14,745,600 B** |
| Initial raw proxy frames, both inputs | `2 × 16 × Q × 4` | **29,491,200 B** |
| Initial field arrays (clip-mean/neighbor/blur scratch per frame, streamed; only the current shot window's `motion`/`innovation`/`detail` fields of one frame are live during descriptor build) | one frame's field temporaries `3 × Q × 4` per input while streaming | `2 × 3 × Q × 4 = 5,529,600 B` transient |
| Phase/appearance descriptors | `5,184N` (all frames, both inputs; e.g. N = 1,460 → 7,568,640 B) | `5,184N` |
| Correlation matrices | streamed in 32×32 tiles: one score tile 32×32 (f32 or f64: ≤ 8,192 B) + per-row top-5/runner-up state `N_t × 2 × (idx + score)` ≈ `N_t × 56 B`; **full `N_t×N_s` matrix never resident** | `O(tile + per-frame summaries)` — independent of N² |
| Per-frame residual/appearance summaries (top-5 candidate lists, scores, margins) | bounded per Target frame × 5 candidates × small structs | `O(N_t)`, small |

Total initial-analysis descriptor+proxy fixed core at cap: **14,745,600 + 29,491,200 = 44,236,800 B ≈ 42.2 MiB**, plus `5,184N` and transient field temporaries. This is the corrected number replacing the r1/r2 259,200-based figures.

### 3.2 Fine pass and interval rechecks

Admission: fine data only for the current ±3 candidate window per Target frame (plan r2 §4.3).

| Object | Formula |
|---|---|
| Fine raw proxies, both inputs, 7-frame window | `2 × 7 × F × 4 = 29,030,400 B` |
| Fine band descriptors (180×320 f32 × 2 samples × 2 inputs × 7 frames) | `2 × 7 × 2 × 2 × 57,600 × 4 = 6,451,200 B` |
| Residual evaluation ring (previous/current/next reconstructed outputs at F, 960×540 RGBA f32) | `3 × F × 4 × 4 = 24,883,200 B` — **this completes plan r2 §4.3's required "exact 960×540 ring bytes"** |
| Fine DIS flow temporaries | counted under regeneration scratch (§4), reused |

Fine-pass fixed core: **59,364,800 B ≈ 56.6 MiB** plus shared temporaries.

### 3.3 Fractional exposure state

Per Source donor frame: fitted fractional exposure value(s) — two f64 per donor frame (plan r2: "fitted fractional exposure value(s)"). Storage `N_s × 16 B`. Negligible but explicitly counted. Per Target frame blend weight `u` and metadata live inside the parsed MA1 record (`M'`).

### 3.4 Serialized vs parsed vs transient strings

- **Serialized (`M`):** versioned ASCII MA1 as written (engine contract §9: locale-independent `std::to_chars`, no wall-clock, no pointers, no paths). Size is measured on write and recorded; it grows linearly in `N_t + N_s` with small per-frame records (method, 1–2 donor indices, `u`, residuals, fine rank, shot index, reviewed flag; per-donor exposure values; top-5 candidate lists; cut tables; identity keys). **The review finding that "two parsed records do not have a demonstrated byte size of twice the ASCII payload" is accepted: `M'` is a measured instrumentation counter, not `2M`.**
- **Parsed (`M'`):** native structs + `std::string`/vector capacities for the same fields. Measured.
- **Transient strings:** `std::to_chars` scratch buffers, one in-flight serialization buffer (≤ `M` while publishing), log/status strings. Bounded to `M + O(1)` during publication; freed after.

## 4. Regeneration / render scratch per active render (plan r2 §4.3 completed)

Per **one active render instance** (`R` of them concurrently), engine-owned objects and their exact shapes:

| Object | Shape | Bytes |
|---|---|---|
| Current Target proxy source (warp cases only) | RGBAf Q | `16Q = 3,686,400` |
| Two Source donor proxies | RGB/luma planes Q | `2 × 4Q = 8Q` (luma f32) or `16Q` if RGBA carried — the plan formula `8Q` assumes luma-only donors; **where a donor must be carried as RGBA the delta is `8Q` and is counted in the per-case live-object table** |
| Two proxy DIS flow fields | `640×360×2` f32 each | `2 × 8Q = 3,686,400` |
| Two full-resolution flow fields (INTER_LINEAR-resized) | 2-channel f32 at output res | `2 × 8P` |
| Two warped donor full frames | RGBAf P each | `32P` |
| One output frame | RGBAf P | `16P` |
| **Total per active render (two-warp case)** | | **`96P + 24Q + C_cv`** — note plan r2's headline `112P + 5,529,600` folds the two full flow fields' second channel into the same term; reconciled below |

Reconciliation with plan r2: r2 wrote `R × (112P + 5,529,600 + C_cv)` where `112P = 96P (frames) + 16P (two 2-channel full flow fields)` and `5,529,600 = 24Q`. This contract keeps the same **per-active-render bound `112P + 24Q + C_cv`** and decomposes it per object as above so reuse is visible. For **direct output**: skip Target checkout, flow, and warped buffers entirely — live objects are donors + output only (`48P` at most), and the second-donor/flow allocations must not exist. For **single-warp**: one flow field pair and one warped buffer (`64P + 16Q + C_cv`).

**Per-donor fields and reuse:** warped fields are per-donor objects keyed by (Target frame, donor identity, geometry/algorithm key). When two Target frames render consecutively with the same donor, a per-donor field **may be reused across render instances only if** the owning generation is still active and the geometry key matches; otherwise it is recomputed. Reuse is an optimization, never an accounting assumption: the bound above holds with zero reuse.

**Row concurrency (Nuke `Row::get` / `writable`):** one render instance requests rows independently; the engine holds no additional per-row buffers beyond the frames tabled above (rows are consumed into the frame/flow objects). Host-side row caching is `H`, never engine scratch.

**Scratch expansion/reuse:** OpenCV `DISOpticalFlow` internally allocates buffers per call. `C_cv` is measured per active render by instrumentation (allocator hook or before/after RSS delta with the engine's own allocations subtracted), not assumed. Engine-owned scratch (Gaussian blur temporaries, clip/normalize temporaries during descriptor build, `INTER_LINEAR` resize destinations) is counted in the tabled objects or, where OpenCV allocates it internally, counted inside `C_cv`. No allocator outside these categories may exist.

## 5. Live generations, supersession, concurrent nodes/jobs

**Maximum live objects per effect instance** (the explicit worst case required by the brief):

1. Two immutable parsed MA1 records (current + one superseded generation retained until all referencing renders finish): `2M'`.
2. Native keyable per-frame slip/review state: `O(N_t)`, host-held, measured inside `H`-adjacent host accounting (it is host-native knobs, engine reports size).
3. **One active analysis job** OR **zero jobs plus up to `R` active render instances** — analysis and renders may overlap (a render may run while a newer Analyze executes), so worst case is one analysis job + `R` renders: `A_analysis + R × (112P + 24Q + C_cv)`.
4. **A_analysis** = initial core (§3.1) + fine core (§3.2) when in fine phase; only one phase's peak is live at a time: `max(44,236,800 + 5,184N + 5,529,600, 59,364,800 + 5,184N)`.
5. In-flight serialization buffer during atomic publication: ≤ `M` transient.
6. Transient `std::to_chars`/log strings: `O(1)`.

**Supersession:** a newer Analyze supersedes the older token (plan r2 §3). The superseded job publishes nothing; its analysis scratch is released at cancellation. The **previous complete MA1 generation stays live** until the new one is atomically published, then the old generation becomes detached.

**Active renders referencing detached generations:** a render that checked out generation G continues against G's immutable parsed record even after a newer generation is published (the fields it needs — donors, weights, algorithm key — are read-only copies/references). The detached record is freed when the last referencing render finishes. **Worst case: three parsed generations may be transiently live** (two superseded + one current) only if two supersessions occur while renders still hold references; the bound `3M'` replaces `2M'` as the admission ceiling, and `2M'` is the steady-state guarantee after drains. This is an explicit accounting rule, not an implementation license: instrumentation must record the actual live-generation count.

**Concurrent nodes/jobs:** each effect instance owns its own engine state; N instances scale every per-instance term by N. M1 sets no global cross-node cache (plan r2 §2: no implicit farm/shared cache). The measured report must record the node count `K` and report `K × (per-instance terms)`.

**Atomic publication / reopen:** publication swaps one pointer under the job lock; peak transient = old generation + new record being built (`M'` assembled before swap) ≤ `2M'` steady + in-flight `M`. Reopen parses the saved MA1 into exactly one new generation; no scratch beyond `M'` + parse transients. **Reopen never regenerates flow at parse time** — fields are regenerated lazily per render (plan r2 §4.2), so reopen memory is payload-only.

**Original and generated float buffers:** Target and Source original pixels exist only as host-supplied rows/buffers during checkout (`H`-side plus the proxy copies tabled in §4). The engine never retains originals. Generated (warped/donor) buffers are exactly the tabled §4 objects; output is one `16P` object handed to the host row pipeline. No generated-pixel history is kept: regeneration from the persisted decision is the only path (engine contract §9).

## 6. Ownership classification

| Category | Contents | Bound |
|---|---|---|
| **Per-process** | parsed MA1 generations (`2M'` admission `3M'`), keyable-state native mirror, all §3–§4 engine scratch, transient strings | fixed formulas above |
| **Per-node** | one engine instance's share of everything above | × `K` nodes |
| **Host-owned (`H`, measurable)** | Nuke row caches, request/output caches, duplicate pixel buffers for Target + 1–2 donors, partial-region expansion copies, keyable knobs storage | **reported separately; never labeled engine scratch** (plan r2 §4.3) |
| **Library scratch (`C_cv`, measurable)** | OpenCV DIS internal buffers, cv::Mat temporaries, allocator overhead inside pinned OpenCV 4.12.0 calls | measured per active render |

## 7. Bound, admission, backpressure, and release policy

1. **Bounds (hard):** 16-frame initial cache per input; 7-frame fine window; 32×32 correlation tiles; ±3 residual ring; ≤ 3 live parsed generations; ≤ `R` render scratch sets; no full all-pairs matrix; no persisted or long-lived flow fields; no full-clip storage.
2. **Admission:** an initial-analysis frame is admitted only when a cache slot is free (streaming replaces by shot-window order); a fine frame only inside the ±3 window; a render scratch set only when the render instance is live.
3. **Backpressure:** no queue grows unboundedly. Analysis proceeds frame-ordered; render requests are fulfilled per host row demand; if a newer Analyze supersedes, the older job stops acquiring new frames and releases scratch at its current phase boundary. If measured memory would exceed the reconciled bound, the implementation must record the overrun as a FAIL signal (instrumentation counter), not silently allocate.
4. **Release:** render scratch is freed at render completion; detached generations at last-reference release; superseded job scratch at cancellation; publication transient at swap completion. Every object has exactly one owning scope in the table above; no shared ownership without a recorded reference count.

## 8. Worked worst-case example — explicit maximum live objects (1280×720, symbolic C_cv/H)

Case: 1280×720 output proxy (`P = 921,600`), two Source inputs, a two-warp render active (`R = 1`), full N-target analysis completed (`N_t = 747, N_s = 713, N = 1,460`), one fresh Analyze superseded mid-render (one detached generation still referenced).

| Object group | Bytes |
|---|---|
| Parsed MA1: current + detached generation (admission ceiling 2 live here) | `2M'` (measured; symbolic) |
| Native keyable state | `O(N_t)` (symbolic small) |
| Initial-analysis core at cap | 14,745,600 |
| Initial raw proxies at cap | 29,491,200 |
| Phase/appearance descriptors | `5,184 × 1,460 = 7,568,640` |
| Transient field temporaries (one frame both inputs) | 5,529,600 |
| Fine core (if fine phase live; not simultaneous with initial peak) | 59,364,800 |
| Render scratch, one two-warp instance: `112P + 24Q` | `112 × 921,600 + 5,529,600 = 108,748,800` |
| OpenCV scratch `C_cv`, host caches `H` | symbolic, measured |
| Publication transient (during swap only) | ≤ `M` |

**Peak analysis-phase total (engine-fixed portion):** 14,745,600 + 29,491,200 + 7,568,640 + 5,529,600 = **57,335,040 B ≈ 54.7 MiB** + `2M'`.
**Peak fine-phase total:** 59,364,800 + 7,568,640 = **66,933,440 B ≈ 63.8 MiB** + `2M'`.
**Peak render concurrent with detached generation:** `2M' + 108,748,800 + C_cv + H ≈ 103.7 MiB + 2M' + C_cv + H`.
With `R` concurrent renders multiply only the render term by `R`. `C_cv` and `H` are **never filled with invented numbers**; the example states them symbolically per plan r2 T02 ("must not fabricate OpenCV/host memory values").

## 9. Observable later measurement (T15–T17) and PASS/FAIL

**Method:** memory instrumentation built into the engine (T10 deliverable "memory counters"): per-object allocation counters for each §3–§5 category, live-generation count, `R`, `K`, plus process RSS sampled before/after each phase. `C_cv` = measured delta inside a render attributable to OpenCV calls (engine allocations subtracted via the counters). `H` = reported host cache delta (from host telemetry if available, else RSS delta minus all engine counters, explicitly labeled an **estimate of host-owned residual**, never engine scratch). No value is extrapolated from allocation-string length; no estimate is presented as a measurement.

**PASS conditions (per host run, fresh process, slip, and return-to-auto):**
1. Engine counters reconcile: sum of live engine categories equals the instrumented total within the fixed formulas of §3–§5; no allocation outside tabled categories.
2. Live parsed-generation count ≤ 3 (transient) / 2 (steady); flow fields exist only inside active render scratch and are absent at idle/reopen.
3. Peak RSS delta minus engine counters is reported as `H + C_cv` residual with `R` and `K` recorded.
4. **Per-donor evidence:** for a two-donor warp frame, the run records both regenerated per-donor fields (or equivalent per-donor evidence) and output hashes; a nonzero slip that changes one donor changes only that donor's field identity; return-to-auto restores the exact original automatic output hash.
5. **Fresh process / reopen:** render after reopen in a fresh process reproduces the exact same-platform output hash with payload-only memory (`M'` + render scratch, no analysis core resident).

**FAIL conditions:** any engine counter exceeds its fixed formula; unaccounted RSS growth beyond `H + C_cv` residual; a flow field or full all-pairs matrix observed resident outside scratch; neighbor-frame cache/pixel invalidation after a single-frame slip; return-to-auto or fresh-process hash mismatch; any live generation count above the §5 ceiling.

Blocked/unavailable host telemetry leaves `H` **INCOMPLETE (named gate: host cache measurement unavailable)** and never converts to an engine claim.

## 10. Bounded unresolved items

- `C_cv`, `H`, `M`, `M'`, `S_proc`: measurable only; owners T10 (counters), T15–T17 (recorded observations). Not resolvable in this document by design.
- Whether donor proxies must be carried as RGBA vs luma-only at regeneration (§4 delta `8Q`): resolved by T01's proxy contract; this formula covers both, but the per-case table must pick one at T01/T12.
- Host row-cache behavior under partial-region requests: `H`-side, measured at T16/T17; no contract value asserted.
- Three-generation transient ceiling (`3M'`): admitted as a worst case; instrumentation must confirm the actual observed maximum at T15–T17.

No build, test, host, GUI, media run, benchmark, commit, or nested agent was performed. This document contains no measurement values and no fabricated numbers.
