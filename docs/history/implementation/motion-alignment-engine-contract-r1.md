# Motion Alignment engine contract — r1 (T01, research/evidence only)

**Status:** RESEARCH DELIVERABLE. Not USER APPROVED. Not implementation. This file is the sole changed file of this task.
**Evidence basis:** only the six authorized prototype code files under `/mnt/Dagobah/Projects/Retime/{Frame-match-review-gXLgay,Motion-repair-VcAJXG}/code/` plus `docs/implementation/motion-alignment-plugins-plan-r1.md` and `docs/design/revision-02-requirements.md`. `frame-audit.csv` was NOT read. No reported-frame list, membership column, or fixture index array was read or used in any derivation below. No media was decoded, launched, or reproduced.

**Terminology (binding):** **Source** = generated pixels. **Target** = original/reference timing/motion/geometry. Prototype variable names (`a`=source, `b`=generated in `match_frames.py`) are the *opposite* of product naming; every citation below is translated to Source/Target and the translation is stated once here: prototype `source`→Target, prototype `generated`→Source. Target pixels are never output.

Legend used throughout:
- **[E]** prototype evidence (line-cited).
- **[P]** proposed product decision (reviewed conclusion, not yet observed at runtime).
- **[U]** unproved behavior / unknown API boundary — must not be presented as established; each carries a bounded prerequisite.

---

## 1. Frame normalization and descriptors [E, match_frames.py]

### 1.1 Analysis proxy
- [E] Prototype decodes both inputs with FFmpeg: `scale=640:360:flags=area,format=gray`, passthrough fps (match_frames.py L11–15). Two resolutions exist: 640×360 (initial) and 960×540 (fine check, check_matches.py).
- [P, r1.1] **Product analysis-proxy definition (proposed, closes the B1 specification gap; equivalence with the prototype decode is explicitly NOT claimed):**
  1. Source pixels: canonical premultiplied linear float RGBA at native resolution.
  2. Luma: `Y = 0.2126·R + 0.7152·G + 0.0722·B` (Rec.709 coefficients) on premultiplied linear values; alpha itself is excluded from the proxy. Because values are premultiplied, low-alpha pixels carry attenuated luma — the prototype had no alpha path, so transparent-source descriptor behavior is untested evidence, covered by B4.
  3. Geometry: box (area) resample to 640×360 (initial) / 960×540 (fine pass), pixel-center aligned, pixel aspect ignored in the proxy exactly as in the prototype (`scale=…:flags=area`, match_frames.py L12–13; inspect_raw.py L7 confirms the same decode path used by both prototype directories).
  4. **Scale/range:** the proxy is scaled to 8-bit-equivalent range (linear value ×255) so every evidenced numeric constant keeps its cited units: clip limits 22/7/12 (match_frames.py L31), ±18 fine clip (check_matches.py L13), cut thresholds 17/20, caps 30/20/15, band coefficients .65/.8/.7, Gaussian sigmas. The prototype's FFmpeg gray decode emitted full-range [0,255] from limited-range YUV; the product emits linear×255. **[U]** The statistical consequence of scene-linear vs decoded-video levels on the descriptor distributions is unproven and not claimed equivalent; it is observable evidence verified under B4/T12.
  5. Stored as float32.
  Remaining bounded requirement: B4 verification covers whether the frozen thresholds (B3) behave correctly under this proxy on real RGBA input; byte-level parity with prototype scores is not required.
- [E] fps passthrough; product stores fps as exact rational (plan §3.2 step 1) [P].

### 1.2 Shot-local background field estimation (Target and Source identically)
[E] match_frames.py L19–39:
- Consecutive-frame change `NORM_L1 / size`; cut boundaries where change `> 17` (`cuts` = `[0, indices+1, n]`) (L19–20).
- Per frame within its cut span, reference = mean of up to 12 neighbors (indices within `[left,i-6, min(right,i+7)]`, excluding self); if no neighbors, reference = the frame itself (L23–27). Window half-width **6** (13-frame max neighborhood).
- Fields, all float32, from `y` = frame:
  - `motion = y - ref`
  - `detail = y - GaussianBlur(y, (0,0), 1.3)`
  - `innovation = motion - GaussianBlur(motion, (0,0), 1.4)`
- Clipping limits: motion **22**, innovation **7**, detail **12** (L31).
- Two disjoint interleaved spatial samples per field: `[::3,::4]` and `[1::3,2::4]` (L32–33).

### 1.3 Correlation
[E] match_frames.py L42–47:
- Per sample split: copy the split, subtract per-row mean, divide by row norm (floor `1e-6`), multiply → cosine similarity matrix.
- Per split combined score: `.40*motion + .40*innovation + .20*detail`.
- Final: `score = (forward + check) * .5` where `forward`/`check` are the two spatial samples. All-pairs over every Target × Source frame — no cadence prefilter, no early exit.

---

## 2. Anchor selection and interval search [E, match_frames.py align()]

### 2.1 Anchor seeds (L55–61)
For every Target row i:
- `best[i] = argmax_j score[i,j]` (NumPy argmax: first/lowest index on ties — **stable earlier-index tie-break**, cite L55–56).
- `reverse = argmax_i score[i,j]` per Source column (L57).
- `margin[i] = max - second-largest` via `np.partition(...,-2)` (L58).
- Seeds: `reciprocal (reverse[best[i]]==i) & split_agrees (forward argmax == check argmax) & (margin > .02) & (score[i,best] > .35)` (L61).

### 2.2 Maximum-support increasing chain (L63–75)
- Dynamic program over seeded targets in index order; predecessor = highest-weight earlier seed with smaller donor; weight accumulates `1 + margin[i]`. Backtrack from argmax weight. No cadence assumption; contradiction removal only.
- Anchored targets: status `reciprocal`, choice = donor.

### 2.3 Interval sweeps (L82–99)
Between consecutive anchors (boundaries `(-1,-1) … (n,m)`), excluding degenerate single-frame intervals:
- Forward sweep over Target rows i0+1..i1 ascending; backward sweep descending. Per row, restrict Source candidates to `[j0+1, j1)` and pick argmax; accept only if ALL:
  - `score > .35`
  - `score[i,j] >= score[i,best[i]] - .025` (global margin tolerance)
  - `score[i,j] - runner-up (within window) > .015` (local uniqueness)
  - Source-side argmax within the same-shot window points back to i (`local_src.argmax()==i`)
  - forward and check sample argmaxes within the window agree on j.
- Forward descending windows shrink (`hi=j`), backward ascending (`lo=j+1`); a Target is accepted only if **both sweeps choose the same donor** (`bidirectional`, L97–99).
- Tie behavior: argmax lowest index throughout; descending scan visits larger i first, so on equal scores the earlier Target in an interval wins.
- Post-condition [E] main() L117: strictly increasing donors among accepted (`np.diff>0`) else hard error. Product: no error — inconsistency is a per-frame `unresolved`/review state [P].

### 2.4 Display fallback (prototype only) [E]
L101–107: unresolved rows display the nearest bracketing confirmed donor (earlier index wins ties). `display` is explicitly **not** a measured match. Product carries this as the "safe unresolved donor" (§6) with `unresolved` flag always set.

---

## 3. Independent fine check [E, check_matches.py]

- [E] Fine features at 960×540: `band = y - GaussianBlur(y,(0,0),1.6)`, clipped to ±18, subsampled `[1::3,1::3]` (L9–14). Product equivalent at 960×540 grayscale proxy [P].
- [E] For each accepted Target i with donor j, candidates `j-3 … j+3` (clipped to clip bounds, L24). Errors = mean absolute difference over the subsample (L26). `rank` = position of j in ascending error order (L28–29). **Rank ≠ 1 ⇒ status `unresolved-fine-check`, choice cleared** (L30–31).
- [P] Product: same ±3 window, same metric; a fine-check-rejected frame falls to the §6 candidate ladder and is flagged `fine-check rejected`; a retained rank-1 direct donor is re-checked by §7 residual gates ("accepted-direct recheck") before final `direct` status.
- [E] Fallback display for unresolved rows: cut-aware nearest visual candidate — nearest fine-error-minimizing Source frame inside the bracket `[prev known donor, next known donor]`, never promoted to match (L34–39).

---

## 4. Fractional exposure fit [E, Motion-repair phase.py]

`fit_phase(a,b,similarity)` with `a`=Target frames, `b`=Source frames:
- [E] Broad appearance descriptors: Target and Source each area-resized to **48×27**, flattened, float32 (L10–11). Squared Euclidean distance via Gram expansion `||a||²+||b||²-2abᵀ` (L12).
- [E] Band-pass: `x=blur(frame,(3,3),.65); band = x - .8*blur(x,(0,0),3)`, subsampled `[::2,::2]` (L3–5).
- [E] Per Source frame g: candidates = top-5 by column similarity + top-5 by appearance distance, plus each candidate's `i-1` neighbor, unique, clipped to `[0, len(a)-2]` (L16–17). This matches plan §3.2 step 6 ("top-five similarity and top-five low-res appearance candidates plus adjacent Target intervals").
- [E] For interval `(i, i+1)`: `d = band[i+1]-band[i]`, `e = g-band[i]`; `alpha = clip(⟨e,d⟩/max(⟨d,d⟩,1e-8), 0, 1)` — least-squares fractional exposure clamped to [0,1] (L18). Score = mean of `min(|e-αd|,30)²` (capped residual, cap 30) (L18–19). Choose candidate minimizing score; result is fractional Source position `i+α` (L19–20).
- [E] Disorder diagnostic: report where `diff(phase) < -.1` (phase.py L29) — informational only.
- [P] Exposure is an **estimate**, never proof a Target instant existed as a Source frame. Arithmetic order (candidate list construction, unique/clip order, argmin tie handling = first minimum) is versioned in the persisted record (§9).

---

## 5. Cut detection, shot correspondence [E, repair.py]

- [E, r1.1] Product-side cuts: `cuts(x)` = boundaries where inter-frame distance `rough(f,g) > 20` (repair.py L8). **Resolved:** `rough(x,y) = np.abs(x.astype(np.int16)-y).mean()` (inspect_raw.py L9–10, read under explicit user authorization of the Retime folder) — the mean absolute inter-frame difference over 8-bit-scaled values, the same statistic family as match_frames.py L19 (`NORM_L1/size`). The prototypes use **two distinct thresholds of one statistic**: 17 for descriptor shot-local background suppression (match_frames.py L20), 20 for repair shot detection (repair.py L8). Product freezes exactly these two thresholds of exactly this statistic, computed on the B1 proxy scale (8-bit-equivalent).
- [E, incidental observation] inspect_raw.py L5–6 shows both prototype directories analyzed the **same single media pair** (one Source clip, one generated clip).
- [E] Shot correspondence: Target cut list `sc`, Source cut list `gc`; **`len(sc)!=len(gc)` ⇒ prototype aborts** (repair.py L30). Product generalizes [P]: establish ordered correspondence by position/count; count or order mismatch sets `shot mismatch` on affected frames, disables cross-boundary automatic reconstruction, never aborts unambiguous shots (plan §3.2 step 7, §3.3).

---

## 6. Generated-only reconstruction ladder [E, repair.py]

All decisions use generated pixels only. `a`=Target, `b`=Source frames.

- [E] Which frames re-enter repair (L58): `flagged = user_reported OR no prior match OR prior donor crossed cut`. Product generalizes [P]: **every** Target frame re-enters the ladder; a verified direct donor is retained only if §7 residual gates pass (accepted-direct recheck), else it competes in the ladder. No `user_reported` input exists in the product.
- [E] Candidate donor ordering (L59–60): Source frames of the matched shot `js=[gl,gh)`, ordered by stable ascending `|exposure[j] - i|` (`kind='stable'`), take first **3**; append the prior donor `jold` if same-shot, in-range, and not already present (L64–65). If the mixture gate empties the list, fall back to the single nearest `order[0]` (L66–67).
- [E] Inter-shot mixture gate (L63): a candidate is rejected unless `lo-.025 <= exposure[j] <= hi-1+.025`. **Note:** the code comment says "reject candidates with a stronger fit to an inter-shot mixture", but the implemented check is a pure exposure-range test — no mixture fit is computed. [P] Product marks a frame `mixed` when its best-fitting exposure lies within the boundary tolerance of a cut but no same-shot candidate passes; mixed frames are never promoted to direct and never blended across shots (plan §3.3).
- [E] Residual score used for ladder ranking (L28–32): feature `feature(im)=y-.7*GaussianBlur(y,(0,0),3)`; error = |feature − target feature|; score = weighted mean over `[::2,::2]` with weights `motion_weights` = `.15 + clip(GaussianBlur(max(|t-prev|,|t-next|),(0,0),1.6),0,15)` (L12–15) — motion-weighted feature error.
- [E] Options per candidate donor j (L69–71):
  1. `direct candidate`: raw Source frame, penalty **1.0**.
  2. `motion reconstruction`: DIS-warped Source, score × **1.01**.
  3. `two-frame motion reconstruction`: bracketing pre/post donors (nearest exposure below/above i, L75–77), blend factor `u=(i-exp[j])/(exp[k]-exp[j])`, premade warped frames blended `addWeighted(p,1-u,q,u)`, score × **1.02** (L78–81).
  Selection: strict `min` over (score, options order) — first minimum wins, i.e., on equal scores the earlier-listed option (direct, then earlier donor) wins [E L82].
- [E] Optical flow (L44, L46–50): `DISOpticalFlow_create(DISOPTICAL_FLOW_PRESET_MEDIUM)`; `cv.setNumThreads(3)` (prototype perf knob — product pins single-threaded deterministic scheduling [P], plan §3.4). `flow.calc` receives frames at 640×360 (`gray()` default, inspect_raw.py L7; repair.py L43). Flow direction: **`flow.calc(target, b[j])`** — computed from the Target frame to the Source donor, producing a backward field applied as `remap(donor, x+fx, y+fy)` so each Target position samples the donor. This is a **single forward direction per donor**; there is **no bidirectional consistency check** in the prototype. Two-frame reconstruction warps **each donor independently** with its own flow, both into Target coordinates, then blends [E L78–81, L84–86].
- [E, r1.1] Warp details (L46–50): flow computed at the analysis resolution (640×360); for full-res output the field is resized by `cv.resize(field,(w,h))` with **no interpolation argument — the documented OpenCV default `INTER_LINEAR` (bilinear)** (repair.py L48; documented API behavior) and scaled **×2** (uniform ×2 because the prototype is exactly 2×; plan §3.2 step 8 generalizes to independent X/Y geometry ratios for non-2× hosts). Product pins `INTER_LINEAR` explicitly in code rather than relying on the default [P].
- [E] Output assembly (L52–55, L83–86): YUV420 planes split at fixed byte offsets, each plane warped with the same field, concatenated; two-donor case blends plane-wise. Prototype operates in YUV420 — evidence for warp/blend arithmetic in luma/chroma, **not** for host premultiplied-linear-RGBA parity.
- [P] Product: canonical premultiplied linear RGBA; RGB and alpha warped with identical geometry; premultiplied blend `out = (1-u)*p + u*q`; straight↔premultiplied conversion only at the host boundary (plan §3.4). Parity with prototype YUV blending is unproven and not claimed — **[U]**, closed by B4 verification evidence.
- [E→P] **Fractional-exposure two-frame exposure blending:** the prototype blends pixels at `u` but stores `alpha=1-u` only as audit metadata; the final per-frame `exposure`/blend weight persisted by the product is `u` (first donor weight `1-u`), stored per frame (§9).

### 6.1 Safe unresolved handling [P, per plan §3.3]
If no candidate passes the §7 gates: use nearest deterministic unverified Source donor within the matched shot (prototype analog: `order[0]`, repair.py L66–67, and display fallback, match_frames.py L101–107); with no shot correspondence, the current Source frame. Always flagged `unresolved` or `shot mismatch`, never labeled a match, never Target pixels.

---

## 7. Residual assessment and flag decision [E + P]

### 7.1 Residual formulas [E, validate.py]
- Cut transitions re-checked: `transitions(x) = [0, idx(rough>20)+1, len]`; prototype asserts equality with Target's transitions (L6–7, L20). Product: assertion becomes a flag (`shot mismatch`) [P].
- Per-frame losses at full 960×540 decoded output (L9–19):
  - `motion = max(|s[i]-s[i-1]|, |s[i+1]-s[i]|)` over Target neighbors within the shot; blurred σ=1;
  - `grad = |Laplacian(GaussianBlur(s,(3,3),.6))|`;
  - weights `w = .25 + min(blur(motion,(0,0),1),20) + .1*min(grad,20)` (L13–14);
  - **spatial detail residual** = weighted mean of `|r - .65*GaussianBlur(r,(0,0),4)|` where `r = output - target`, over `[1::2,1::2]` (L16–17);
  - **temporal (motion) residual** = weighted mean of `|diff(output) - diff(target)|` over adjacent displayed frames, `[1::2,1::2]` (L18).
- [E] Prototype compared old vs new outputs and reported improvement counts/medians **only over user-reported ids** (L23–25). Product: residuals are computed for **every** Target frame including directs, cuts, holds [P, plan §3.2 step 9].

### 7.2 Flag decision thresholds — NOT YET ESTABLISHED [U]
The prototype contains **no numeric accept/reject thresholds on the §7.1 residuals**; its only gates are the §2 anchor margins, the §3 fine rank, the §5/§6 exposure tolerances, and the prototype's manual `ids` list. Therefore:
- The `accepted-direct recheck` general residual gate (direct donors must pass §7.1 gates to be finally flagged `direct`) and the review-flag thresholds for `single warp`, `two-frame reconstruction`, and `unresolved` are **derived thresholds that do not exist in evidence**.
- Bounded prerequisite **B3 (blind all-frame calibration)**: owner Researcher (later, separately authorized evidence run); inputs = the fixed contract formulas §1–§7 only; procedure = compute §7.1 residuals over **all** frames of the **single** prototype media pair (corrected r1.1 — inspect_raw.py L5–6 shows both prototype directories analyzed the same pair; no second pair is evidenced), blind to any reported list, and select thresholds by distribution (e.g., robust percentiles) — no reported-frame membership, no method-count targeting, no tuning against the 44-frame set. Deliverable = a threshold table with the derivation rule and the full residual distribution summary (aggregates only: percentiles/means; no identifying columns, no per-frame rows tied to indices). DONE = frozen numeric thresholds + derivation + aggregate distributions, reviewable by the Independent Reviewer. FAIL/stop = any use of reported membership, per-index inspection, or thresholds chosen to reproduce a target method count. If no suitable blind data exist in the authorized locations, B3 stays BLOCKED and §7.2 remains [U]; M1 implementation of the flag decision is blocked on B3, while the rest of the engine contract is not.
  - **Calibration-set separation (r1.1):** the previously manually influenced material — the user-reported 44-frame list and the manually reviewed accepted result — is a **legitimate descriptive calibration context but NOT an independent blind calibration set**: its membership and accepted labels came from manual review, so thresholds derived against it would encode manual decisions rather than measure algorithm behavior. It is excluded from B3 derivation and reserved exclusively for the after-freeze §8.2 post-check.
  - **Why one known pair is insufficient for generalization:** thresholds fit to the residual distributions of a single content/codec/color pipeline may overfit that pipeline (its motion character, compression noise, and the B1 proxy's linear-vs-video-level behavior) and cannot demonstrate that the frozen gates generalize to other media. B3 therefore freezes thresholds as *derived-from-one-pair* with that limitation stated. A **held-out performance/accuracy check on later, different media pairs is a reserved bounded prerequisite (B6)** — run only after freeze, never used to retune B3 thresholds; a B6 failure escalates to the Independent Reviewer as a contract finding.
  - If no suitable blind data exist in the authorized locations beyond the single pair, B3 proceeds on that pair with the overfit limitation recorded and B6 reserved; M1 implementation of the flag decision is blocked on B3, while the rest of the engine contract is not.
- Method counts (640 direct + 14 direct candidates + 61 single + 32 two-frame = 747) are **descriptive of the accepted YUV420 prototype result only**; they are never pass criteria, never tuning targets, and never embedded constants [E, plan §2.1; P].

---

## 8. Blind detection protocol and post-check [P, structure from E]

### 8.1 Blind all-frame detection (product analysis)
1. Compute §1–§6 over **all** Target frames of the full range. No frame list, no manual labels, no reported indices exist anywhere in the analysis path or persisted defaults (plan §1.4).
2. All decisions from fixed formulas and the frozen B3 thresholds; stable ordering everywhere (§2.1, §6).
3. Persist per-frame decisions/residuals for all frames (§9).

### 8.2 After-freeze blind post-check (verification, separate protocol)
1. Runs **only after** the algorithm and thresholds are frozen (no parameter may change after seeing post-check results).
2. Set: the user-reported 44 frames **including the nine earlier-accepted** (plan §2.1). The list enters only this protocol, never analysis.
3. Checks per post-check frame: automatic method/donor agreement with the accepted evidence facts (e.g., Target 533→G508, Target 534 first frame of new shot — post-check facts, not constants), residual values vs frozen thresholds, and **visual motion over adjacent frames**: the §7.1 temporal residual formula evaluated and the rendered output inspected frame-to-frame across the post-check frames (the check_matches.py display rule and validate.py timing loss are the prototype analogs, check_matches.py L34–39, validate.py L18).
4. Method counts observed during post-check are recorded as descriptive evidence only (§7.2).
- A post-check failure is a finding against the frozen contract, escalated to the Independent Reviewer; it does not authorize silent threshold retuning (new B3 round + new review instead).

---

## 9. Ownership, persistence, regeneration [P, per plan §3.5; structure informed by E]

Persisted record: versioned ASCII `MA1`, locale-independent `std::to_chars` round-trip numbers. Fields:

- Record header: algorithm version, engine/OpenCV version, contract revision id.
- Per input (Source, Target): content/topology identity (full serialized-content comparison, not FNV-only), frame range, exact fps rational, time origin, geometry (format, bbox origin, pixel aspect, proxy scale, view), color interpretation.
- Shot tables: Target cut list, Source cut list, ordered correspondence, `shot mismatch` extent.
- Per Source donor frame: fitted fractional exposure value(s) used; compact top-5 similarity/appearance candidate lists (donor-relevant only).
- Per Target frame: automatic method (`direct`, `direct candidate`, `single warp`, `two-frame reconstruction`, `cut`, `hold`, `mixed`, `unresolved`, `fine-check rejected`, `shot mismatch`), donor indices (1 or 2), exposure/blend weight `u`, spatial residual, temporal residual, fine rank, shot index, `reviewed` flag. No full all-pairs matrix, no wall-clock timestamps, no host pointers, no machine paths.
- Manual state (host-native, not in MA1 bytes for Nuke: hidden multiline knob holds MA1; keyable knobs hold manual/review so `.nk` save/reopen suffices [P, plan §3.5]).

**Ownership and regeneration rules:**
- The analysis is owned by the effect instance; the persisted record is the single source of truth for automatic decisions.
- **Reopen / different process:** decisions are read back from the persisted record; no re-analysis is triggered when all identity keys match. A farm/different process receiving record + inputs reproduces identical output deterministically (plan §3.5).
- **Slip (manual override):** per-frame keyable integer offset applied to stored automatic donor(s), clamped within the matched Source shot (never crossing a cut), preserving stored warp/blend weights; out-of-range sets `clamped manual`; zero is valid. Manual edit invalidates only that frame's output, not the analysis [P, plan §1.3, §3.3].
- **Return to auto:** deletes the frame's override; the exact stored automatic decision is restored — no recomputation, no re-tuning [P].
- **Restore auto after invalidation:** any invalidating change (content identity, range, fps/time origin, geometry/proxy/view, color interpretation, algorithm/OpenCV version, relevant setting) drops the affected analysis key; a newly completed analysis replaces the old atomically; abort/failure keeps the old record [P, plan §3.5].
- All-pairs counters (`N_t × N_s` initial comparisons plus interval-recheck counters) are persisted to prove completeness [P, plan §3.2 step 3].

---

## 10. Memory accounting [P, byte formula from E storage shapes]

Descriptor shapes [E]: initial pass per frame per field per sample: rows `⌈360/3⌉=120`, cols `⌈640/4⌉=90` → 10,800 float32; 3 fields × 2 samples = 6 arrays → **259,200 B ≈ 253 KiB/frame/input**; 16 proxy frames cap per input ⇒ ≈ **4.0 MiB per input** initial descriptors (plan §3.5 cap). Fine pass per frame: `[1::3,1::3]` of 960×540 → 180×320 = 57,600 float32 = **225 KiB/frame**; fine descriptors are streamed per shot/window, not resident for all frames [P].
- Phase/appearance descriptors [E phase.py L10–11]: 48×27 floats per frame = 5,184 B — negligible.
- Correlation: computed in bounded 32×32 tiles row-major; full `N_t × N_s` matrix never resident (plan §3.2 step 3). Tile working set: score tile 32×32 f64 (or f32) + per-row top-5/runner-up state — O(tile + per-frame summaries).
- Render instance: two full-resolution Source donor frames + one output frame (premultiplied RGBA float) [P, plan §3.5].
- Flow fields: one `640×360×2` f32 field per active donor candidate (≈1.8 MiB), scaled copy at output resolution ≈7.4 MiB for 1280×720 — bounded per candidate, freed after selection [P].
- Peak working memory is reported by T08/T09 against this budget; the formula above is the acceptance reference.
- No HDR clipping in output: internal float premultiplied linear arithmetic; only final 8/16-bpc host writes clamp to legal host ranges; 32-bpc float negatives/overbright preserved [P, plan §3.4].

---

## 11. FFmpeg proxy vs host proxy [E boundary + P]

- **Prototype (FFmpeg):** decode → `scale=640:360:flags=area,format=gray` (match_frames.py L12–13); raw YUV420 piped for reconstruction (repair.py L36–37); encode via libx264 CRF12 (repair.py L24–25 — prototype packaging only, not product).
- **Product (host):** host buffers converted at the boundary to canonical **premultiplied linear float RGBA** with explicit strides; analysis proxy derived per B1; render buffers native precision (plan §3.2/§3.4).
- [U] **Transfer/range boundary:** the prototype's YUV→gray matrix, limited/full range, and BT.601/709 assumption are unpinned FFmpeg defaults. The product's linear-RGBA↔luma derivation (B1) and the host color interpretation (Nuke working space, AE color management) are **not proven equivalent** to the prototype decode; descriptor/score parity with prototype numbers is explicitly not a DONE criterion. Geometry parity is required, colorimetric parity is evidence-only.
- [U] **Alpha:** prototype is grayscale/YUV, no alpha path. Premultiplied zero-alpha RGB preservation, straight/premultiplied boundary conversion, and "no Target alpha substituted" are proposed requirements (plan §3.4) with no prototype evidence — implementation verified by T12–T14, never claimed now.

---

## 12. Geometry, origins, unsupported states [P, plan §3.4; E conventions]

- Output geometry = Target's format/bbox/origin/aspect/fps/frame count/time origin exactly.
- Map Source and Target through explicit full-size format, bbox origin, proxy scale, pixel aspect, pixel-center conventions; non-integer or incompatible aspect geometry = visible analysis error, never silent stretch/crop.
- Donor sampling in Target coordinates; `_request` declares full donor bbox + one-pixel filter apron for random warp access.
- Observable unsupported states (each must be surfaced, never silent): shot-count/order mismatch (`shot mismatch`), unresolved ladder outcome (`unresolved`), fine rejection (`fine-check rejected`), clamped manual, mixed inter-shot fit, geometry error, invalid/expired analysis key.

---

## 13. Unproved items inventory (each: bounded owner, evidence, pass/fail)

| ID | Item | Status | Owner | Evidence needed | DONE | FAIL |
|---|---|---|---|---|---|---|
| B1 | Analysis-proxy luma/range/filter definition from premultiplied linear RGBA | [U] | Researcher | Written conversion spec; observable proxy statistics | Spec complete, explicit steps | Any unspecified conversion step |
| B2 | Repair-side cut statistic (`rough`, threshold 20) exact definition | **RESOLVED r1.1** [E] | Researcher | `inspect_raw.py` L9–10 (read under explicit user authorization of the Retime folder; only the helper + imports) | CLOSED | — |
| B3 | §7.2 residual/review accept thresholds; accepted-direct recheck gate | [U] — no numeric thresholds exist in evidence | Researcher (separate authorized evidence run) | Blind all-747-frame residual distributions (aggregates only), frozen threshold table + derivation rule | Frozen thresholds, no reported-list contact | Membership use, per-index tuning, count-targeted tuning |
| B4 | Premultiplied-RGBA warp/blend parity, host alpha/HDR behavior, B1-proxy threshold behavior on real RGBA input | [U] — prototype is YUV420 only | Implementer T07–T09; verified T12–T14 | Real RGBA inputs, 32-bpc overbright/negative preservation, alpha geometry identity | Recorded host evidence | Claiming parity from YUV evidence |
| B5 | `cv.resize` interpolation for flow upscale | **RESOLVED r1.1** [E] — documented OpenCV default `INTER_LINEAR` (bilinear); repair.py L48 call carries no flag | Implementer | Pin `INTER_LINEAR` explicitly in product code | CLOSED at contract level; explicit flag verified in T07–T09 diff | — |


are fully specified above with citations. **B2 and B5 are resolved (r1.1); B1's specification is written as a proposed definition.** Remaining unproved items B3, B4, and B6 block only their named conclusions; B3 blocks only the §7.2 flag-decision freeze, not the rest of M1 planning.

**Ownership clarification (r1.1):** per the plan's task table — **T01 verification** (this contract) is owned by the **Independent Reviewer** (every constant checked against the cited lines; no reported-index leakage); **T02** is a separate **Researcher dependency/reuse task** (reuse decisions, OpenCV pinning, ABI isolation, licenses), validated by the Independent Reviewer; **T04** is the **Independent Reviewer's independent solution review** of the whole revision; **T05** records only explicit user approval. This contract does not perform or pre-decide T02.

**Open gates:** B3 evidence run and B6 held-out check require separate user authorization for their evidence steps; B4 closes via T12–T14; this contract awaits T01 verification by the Independent Reviewer, then T04/T05 per the plan.
