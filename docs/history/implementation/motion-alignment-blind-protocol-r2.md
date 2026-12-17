# Motion alignment — blind evaluation protocol R2

Status: protocol only. NOT enacted. No tests, media runs, builds, GUI launches or verification runs were performed while writing this document. Do not enact it until the plan approval gate is passed and the user has approved the plan revision containing it.

## 0. Scope and product context

Milestone 1 (M1) delivers:

1. A **shared frame-repair engine** (single library, callable from anywhere in the application), and
2. A **two-input native Nuke 17.1 node** wrapping it:
   - **Source input** — generated pixels (the re-generated footage),
   - **Target input** — original timing, geometry and motion (the original footage).

The node's job is to repair frames: the Source supplies appearance; the Target supplies when each frame exists, where it sits spatially, and how motion flows. This protocol was informed manually by one prior, user-acknowledged successful repair run; that run informs intent only. It contributes no labels, indices, thresholds, or approved outputs to this protocol, and none may be read from prior plans, contracts, review records, thread history, mounted artifacts, helper scripts or tables.

### Information barriers (binding)

This protocol preserves five separated surfaces. No agent, script, or environment may mix them:

| Surface | Contents | Who may see it |
| --- | --- | --- |
| S1 Raw pair | The two input movies only | Calibration environment (label-free) |
| S2 Calibration | Aggregate-only statistics and derived frozen constants | Calibration environment; published as constants only |
| S3 Implementation | The engine + node code consuming frozen constants | Implementers |
| S4 Sealed evaluation | Preregistered identities, sealed by custodian | Custodian (post-freeze) and evaluator only via sealed interface |
| S5 Held-out footage | Novel clips, identities undisclosed until after freeze | Owners; evaluator only after freeze disclosure |

The blind calibration environment (S1–S2) must never receive: frame indices of previously good/bad frames, approved outputs, per-frame verdicts, comparison counts tied to specific frames, or any file from prior rounds. The protocol text itself (this document) is deliberately written without those identities, and **cannot** reference them; only the named independent custodian (§6.1) may bind the sealed identities after freeze.

### Public input allowlist (the only media readable in S1)

- Target: `/mnt/Dagobah/Projects/Retime/DUREX 01 1-35__G1.mov` — 747 frames (original timing/geometry/motion).
- Source: `/mnt/Projects/Retime/openart-cgt-20261209233023-m4zub_1796830627691_83ccacac.mp4` — 713 frames (generated pixels).

Known path is the Target; Source has fewer frames than Target (713 < 747). No other media, artifact, or table may be read in S1. **No reads are performed now.**

## 1. Isolated label-free execution environment

### 1.1 Environment definition

Calibration runs in a dedicated workspace directory containing only:

- the two allowlisted input movies (copied in, not symlinked — no symlink traversal of the project or mounts),
- the independent prototype helper (§1.3),
- a scratch directory for candidate outputs,
- an `environment.json` manifest recording tool versions (decoder, Nuke version, GPU/driver string, OS), input hashes (§1.2), and start/end wall times.

The environment has no access to the project repository, `docs/`, prior artifacts, thread storage, mounted evaluation directories, or the network except for package installation recorded in the manifest. The operator sets this up with an explicit allowlist copy command; the calibration process itself receives paths as arguments and performs no filesystem discovery (binding search boundary: no system-wide or mounted-drive searches; all paths come from this document).

### 1.2 Hashing and integrity

- Before any processing: SHA-256 of each input movie, recorded in `environment.json`.
- Every artifact the environment produces (candidate frame stacks, residual tables, aggregates) is hashed on creation; hashes are appended to a `manifest.log` that is never rewritten.
- The frozen calibration bundle (§4) carries the hashes of the aggregates it was derived from, so the implementation phase can verify it consumed exactly the aggregates the calibration produced — nothing more.

### 1.3 Trusted label-free decode path

Frame counting and pixel access must not depend on the production engine being calibrated (that would make calibration circular). Calibration uses an **independent prototype helper**: a minimal, separately written decoder wrapper (e.g. straight FFmpeg/PyAV frame dump to numbered PNG/EXR plus a plain text frame-count/average-fps report). It must:

- decode with no auto-crop, no rotation guessing beyond container metadata, no frame dropping or deduplication;
- report `total_frames`, container fps, per-frame timestamps, and per-frame hashes;
- be small enough (~a few hundred lines) that an independent reviewer can audit it for hidden label injection in one reading. The reviewer of the helper signs off before calibration runs.

If Target/Source frame-rate metadata disagrees, the helper's timestamp report is the calibration ground truth; resolution conflicts are recorded, not silently resolved.

### 1.4 Counters (hard budget, logged)

Two exact counters are logged continuously and checked at every phase boundary:

- **`comparisons`** — total pairwise comparisons performed across the whole prerequisite stage. Budget and expected total: **532,611** (747 × 713 — every Target frame against every Source frame, at least once per comparison mode; modes multiply, so the log must reconcile: each recorded comparison names its mode). Overshoot is allowed only with a logged justification line per extra comparison; undershoot of the required modes is a FAIL.
- **`decisions`** — exactly **747**, one per Target frame, emitted only in the final-decision stage (§5). Any decision emitted outside §5, or a count ≠ 747, is a FAIL.

Counters are monotonic, written to `manifest.log`, and never reset.

## 2. Prerequisite stage — threshold-independent candidate and residual production

This stage runs **before** any calibration and produces everything calibration will later consume. It must use **no thresholds that depend on the prior repair's outcomes**; every quantity here is either a raw measurement or defined purely geometrically/numerically. Its outputs are the only inputs calibration (§4) is allowed to see.

### 2.1 Direct candidates (per Target frame)

For each of the 747 Target frames, the similarity ranking against all 713 Source frames (full cross-product, contributing to `comparisons`):

- **DIRECT (copy) candidate**: best-matching Source frame by a robust perceptual distance (e.g. per-frame normalized SSIM plus a downsampled LPIPS-free gradient-histogram distance — fixed at write time, no tuning later). Record: best Source index, distance value, runner-up distance, margin (best − runner-up), and the distance values for a fixed neighborhood (±k Target-frame offsets) so monotonicity is measurable.

### 2.2 Single-warp candidates

For each Target frame, single global transform of the best direct candidate region: a bounded affine fit (translation + scale + rotation, clamp magnitudes to sane physical bounds) optimizing the chosen distance. Record: parameters, residual before/after, and whether the optimizer converged inside bounds. Output: candidate frame stack + per-frame parameter/residual table.

### 2.3 Two-warp candidates

For each Target frame, the direct candidate plus two sequential global warps (coarse affine, then fine affine), same bounds and clamp discipline, each stage's residual recorded. Output: candidate stack + table. Rationale: Source timing may need a split motion model; the calibration stage decides — measurement first, selection later.

### 2.4 Well-defined neighbors and cut boundaries

Purely definitional, no tuning:

- **Spatial residuals**: for every candidate (direct, 1-warp, 2-warp), residual maps binned into a fixed spatial grid (e.g. 8×8 tiles) — mean absolute difference per tile — plus whole-frame mean. These are data, not thresholds.
- **Temporal residuals**: for every Target frame and each candidate mode, distance to the frame's own neighbors (t−1, t+1) and to the corresponding neighbor candidates, yielding a per-frame temporal-continuity scalar.
- **Cut boundary definition**: a Target frame t is a *cut-adjacent* frame iff the Target's own decoded inter-frame distance at t or t+1 exceeds a multiple (fixed integer factor, e.g. ×8) of the median inter-frame distance over the whole Target — computed from Target alone. Similarly for Source. Both cut sets are recorded as label-free sets; they are used later only to define evaluation strata (§6.2), never to steer calibration.

### 2.5 Stage outputs

`candidates/` (three frame stacks), `residuals/` (spatial + temporal tables), `cutsets.json`, all hashed. Nothing here contains frame indices from the prior run. PASS: all three stacks complete (747 each), tables complete, counters reconciled. FAIL: any missing frame, decode mismatch vs helper report, or counter disagreement.

## 3. What calibration may and may not see

Calibration (§4) may see: §2.5 outputs only. It may **not** see: raw pixels again (prevents late cherry-picking), prior-run data of any kind, per-frame verdicts, or the sealed/held-out identities. This is the structural guard against circular selection: calibration selects constants from distributions measured blind; it can never be tuned to make a specific known frame pass.

## 4. Calibration stage — deterministic freeze

Calibration is a **deterministic function** of §2.5 aggregates: same inputs → same frozen bundle, verifiable by re-run hash comparison. Rules are fixed here, before any data is looked at in aggregate form:

1. **Mode acceptance curves**: from the aggregate distributions of margins (direct) and residual improvements (1-warp vs direct, 2-warp vs 1-warp), compute the *separation quality* of each mode using only distribution shape (e.g. bimodality gap in aggregate histogram, fraction of frames above a quantile-derived cut). Pick per-mode accept/reject cut points at pre-stated quantiles (e.g. accept mode m for a frame iff its margin exceeds the distribution's q-th quantile AND its spatial residual mean is below its distribution's (100−q)-th quantile; q fixed in the bundle). Quantile values are chosen once from the aggregate and then frozen — never revisited after evaluation begins.
2. **Cut-boundary override rule**: cut-adjacent frames (per §2.4, computed from Target alone) are exempt from continuity-based acceptance and handled by a separate frozen rule (e.g. accept the best direct candidate unconditionally unless its absolute spatial residual exceeds the cut-set residual quantile). The rule and its quantile are stated in the bundle.
3. **Tie-break order** (frozen): direct < 2-warp < 1-warp < unresolved, at equal margin within ε; ε fixed in the bundle.
4. **Freeze**: write `calibration-bundle.json`: all constants, the aggregate hashes they derive from, the producing environment manifest hash, and a SHA-256 of the bundle itself. The bundle is immutable afterwards. Any later change requires a new bundle version and re-approval of the plan revision — not an edit.

PASS: bundle reproducible (re-run yields identical hash), all constants traceable to aggregate hashes. FAIL: any constant not derivable from the logged aggregates, or a bundle edit after freeze.

## 5. Final decision stage — same implementation

The **production engine code path** (the shared frame-repair engine, not a calibration variant) executes the frozen bundle over §2.5 candidates and emits exactly **747 decisions** (counter-checked):

- accepted mode per Target frame (direct / 1-warp / 2-warp),
- accepted Source frame reference and warp parameters,
- **recheck of accepted DIRECT frames**: every direct-accepted frame is re-run through the 1-warp path and its margin re-verified against the frozen rule; any frame whose recheck would flip under the frozen constants is reported in a `recheck-exceptions` list (it stays as decided — the list is evidence, not a re-decision).

Output: `decisions-747.json`, hashed. PASS: exactly 747 decisions, all rechecks logged, engine binary hash recorded. FAIL: count mismatch, any hand override, or use of a non-production code path.

## 6. Sealed evaluation stage

### 6.1 Custodian and sealing (before freeze disclosure)

A **named independent post-freeze custodian** (a person/agent role distinct from calibrator, implementer and evaluator, appointed in the plan revision) holds the prior run's per-frame identities: previously good frames, known-bad frames, and approved outputs. The custodian alone performs sealing:

- From those identities, the custodian selects comparison cases, **excluding** every frame already touched by calibration or decision stages' published artifacts (no training leakage): sealed baselines, sealed comparators, and untouched comparison cases (frames never surfaced to any calibration or implementation agent, sampled from the untouched remainder with the custodian's fixed, recorded sampling rule).
- The custodian writes `sealed-set.json` (frame identities + expected class + approved-output references) and freezes it with a hash. The evaluator receives only sealed *handles* (opaque IDs → frames via the custodian's unlock step) until after scoring.

**This protocol cannot enumerate those identities** — by construction it was written without access to them, and no agent may fetch or request frame indices or approved outputs. Only the custodian may bind them after the freeze point.

### 6.2 Metrics

All metrics are preregistered here; nothing may be added after scoring begins:

- **Preservation**: for sealed frames whose expected class is "previously good with unchanged source pixels", candidate output must match the original Target pixels within a fixed tolerance (per-channel mean ≤ stated ε, structural similarity ≥ stated floor) — the repair must not degrade what was already right.
- **Numerical**: per-frame distance metrics from §2.1's fixed metric family, computed on sealed outputs vs sealed references; reported as distributions per class, with effect sizes, not cherry-picked frames.
- **Donor correctness**: for repaired frames, the chosen Source frame must be the one the sealed reference repair used (or a custodian-declared acceptable alternate), and warp parameters within the custodian's stated tolerance.
- **Transition**: at sealed cut boundaries and their well-defined neighbors (§2.4), output continuity must not degrade relative to the sealed reference (temporal-residual delta ≤ stated bound); no flicker introduced at non-cut frames (temporal-residual increase beyond bound on ≥2 consecutive frames = FAIL for that region).
- **Visual judgment**: for every sealed case, the evaluator (or reviewer) visually compares output against adjacent frames (t−1, t, t+1 played in sequence) checking: motion continuity at joins, no duplicated/dropped content, no geometry pop, no visible seam. Judged "over adjacent frames", never on single frames in isolation. Visual verdicts are recorded verbatim with the frame handles viewed.

Each metric carries its PASS bound as stated here or in the sealed set; bounds fixed before scoring.

### 6.3 Verdicts

Per sealed case: **PASS**, **FAIL**, or **UNRESOLVED** (metric indeterminate, e.g. reference ambiguous or decode mismatch). UNRESOLVED cases are listed with the missing gate and do not count as passes. Aggregate verdict = PASS only if all sealed baselines PASS, all sealed comparators discriminate as expected (known-bad cases FAIL under the *old* behavior or are excluded by the custodian), all preservation bounds hold, and no UNRESOLVED remains unresolved at report time. **No self-certification**: the implementing/calibrating agents cannot mark the stage PASS; only the independent reviewer, on the evaluator's recorded evidence, can.

### 6.4 Leakage rules

Any discovery during evaluation that a sealed identity influenced calibration, implementation, or candidate selection (e.g. an agent can name a known-bad frame before disclosure) voids the round: re-seal with the custodian's next untouched sample set and re-run §5–§6. Log the void with evidence.

## 7. Held-out footage stage

- **Novel clips**: at least two clips not in S1, owned by named owners (recorded in the plan revision), covering at least one with different frame-rate ratio and one with internal cuts. Their identities are undisclosed to calibration/implementation until the frozen bundle is final. Reading them earlier by any calibration/implementation agent voids that clip's round.
- **Unavailable row handling**: if a held-out clip or its owner is unavailable at evaluation time, that clip's row is reported **BLOCKED / INCOMPLETE** naming the owner and the missing gate; it is not dropped from the report, not substituted silently, and not counted as passed. The overall stage cannot PASS with a BLOCKED row unless the user explicitly accepts the reduced scope in writing.
- **No tuning after disclosure**: after any held-out clip's results are seen, the frozen bundle and all thresholds are immutable. A failure requires a new calibration bundle version (new §4 freeze) and re-running §5 onward on **all** clips, sealed and held-out — not a patch tuned to the failing clip.

## 8. Execution ordering summary (gates, in order)

1. **G1 Environment setup** — §1 isolation, hashing, helper audit sign-off. Owner: operator + reviewer. DONE: manifest + helper audit recorded. FAIL: helper contains any label access path.
2. **G2 Prerequisite stage** — §2 candidates/residuals/cutsets, counters reconciled. DONE: complete stacks + tables + hashes. FAIL: missing frames, counter mismatch, any threshold use.
3. **G3 Calibration freeze** — §4 deterministic bundle, reproducibility re-run. DONE: immutable bundle hash. FAIL: non-reproducible or untraceable constants.
4. **G4 Final decisions** — §5 production engine, 747 decisions + recheck log. DONE: decisions file + recheck exceptions listed. FAIL: count ≠ 747 or non-production path.
5. **G5 Sealing** — custodian selects and freezes sealed set (§6.1). DONE: sealed-set hash, no overlap with touched frames. FAIL: leakage (§6.4 void).
6. **G6 Sealed evaluation** — §6.2–6.3 metrics, visual judgment, verdicts by independent reviewer. DONE: full verdict table. FAIL: any baseline FAIL, unmet bound, or unresolved UNRESOLVED.
7. **G7 Held-out evaluation** — §7 clips, BLOCKED rows reported. DONE: all rows PASS or explicitly BLOCKED with named gate. FAIL: any post-disclosure tuning.
8. **G8 Final review & integration** — independent reviewer reviews the exact diff of the engine/node against all DONE criteria; user approval for anything published.

Every gate above must be reflected in the implementation plan revision and pass the PLAN APPROVAL GATE (numbered steps, bounded checklist tasks, DONE target, FAIL conditions, owners) before dispatch.

## 9. Explicitly out of scope for this protocol

No enactment now: no decoding, no candidate generation, no tests, no builds, no GUI launches, no verification runs, no commits of derived artifacts, no nested agents, no system-wide or mounted-drive searches beyond the two allowlisted inputs' fixed paths, no symlink traversal, no crash reproduction, no waits longer than 15 s (except during actual live evaluation, per project rules). No user-facing UI changes are specified or implied by this document.
