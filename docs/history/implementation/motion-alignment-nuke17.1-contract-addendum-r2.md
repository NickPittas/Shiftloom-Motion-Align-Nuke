# Motion Alignment Nuke 17.1 contract addendum — r2 (SDK research addendum to contract r1)

**Status:** RESEARCH DELIVERABLE (T03 follow-up). Documentation-only; no build, host launch, GUI session, media processing, test, or crash reproduction. This is the sole changed file.
**Purpose:** resolve independent plan review R2 findings **4** (analysis launch/abort, ownership, lifecycle, publication, invalidation) and **6** (frame-local state contract) against the installed SDK, and correct the literal SDK errors carried in contract r1.
**Evidence classes:** **[E]** directly line-cited installed-SDK source/doc fact; **[P]** proposed product behavior grounded on [E]; **[U]** unproved boundary carrying a named prerequisite with owner and PASS/FAIL. No runtime safety is inferred.
**Sources used (bounded):** `/opt/Nuke17.1v1/include/DDImage/{Op,Execute,Executable,Iop,Knob,Knobs,ValueStuffI,OutputContext,Interest,Row,AnimationHolderI}.h`; `/opt/Nuke17.1v1/Documentation/NDKExamples/examples/NormaliseExecute.cpp`; `/opt/Nuke17.1v1/Documentation/NDKDevGuide/_sources/split-and-execute/{executable,split}.rst.txt`. No global/home/mount/system searches; no symlink traversal; waits ≤ 15 s.

---

## 1. Literal corrections to contract r1 (SDK-verified)

These correct r1 §3.2/§3.3 and review finding 4's citation errors. Where r1 text must be read as amended, this addendum is authoritative for M1.

1. **`generateOpForInput` does not exist.** [E] grep across all of `/opt/Nuke17.1v1/include/DDImage/*.h` finds no symbol `generateOpForInput`. r1 §3.2/§3.3 mentioned it by name; every occurrence is superseded by the two real APIs below.
2. **The acquisition API that returns an `Op*` is `Execute::generateOp`.** [E] `Execute.h` L85–91: `Op* generateOp(Op* op, int inputnumber, double frame, int view = 0)` — builds an `OutputContext` from `op->uiContext()`, sets frame+view, and delegates to `generateOp(Op*, int, const OutputContext&)` L95–99, which "will be 'locked' and will not be altered until the Execute is destroyed or reset() is called." The returned object **is the requested input of the supplied op at that context** — "Produce input n of \a op at frame \a frame". This resolves R2 finding 4's "actual returned object" question: callers use the returned `Op*` directly; there is **no** re-fetch through `input0()` (r1 §3.3's Row taken against `input0()` after acquiring another op was wrong; fetching the wrong upstream input yields plausible pixels at the wrong time — the exact failure R2 flags).
3. **`generateOpGraphForInput` returns a location, not an `Op*`.** [E] `Execute.h` L75–80: `OpGraphLocation generateOpGraphForInput(Op* op, int nodeInputNumber, const OutputContext& outputContext)` — generates the *whole graph* for a **node** input at a context, locked until destroy/reset. It does not return a usable pixel source; per-frame pixel access uses `generateOp` (item 2). `generateOpGraphAt(Op*, const OutputContext&)` L69–73 does the same for the node itself.
4. **`input_frame` is not a DDImage API.** [E] `input_frame` appears only in the `Execute.h` L20–24 class comment ("you should also make Op::input_frame() return a constant"); no such virtual exists in any installed DDImage header. The documented anti-rehash advice has no direct header hook. **[U] D-T03-7**: whether a 17.1 Op exposes an equivalent documented time-independence hook (candidate: `Op::timeTaken()`-adjacent internals, or the hash discipline of r1 §4) is unresolved by headers. Owner: bounded Researcher follow-up on official 17.1 docs before the analysis-op hash contract is frozen. PASS: named documented hook or explicit statement that hash discipline (donor frames injected only via the persisted record knobs) is the sole mechanism. FAIL: none expected; if no hook exists, the [P] design (§3.6 below) stands as the only documented path.
5. **The NDK example source IS on this install — r1 D-T03-2's premise is corrected.** [E] `/opt/Nuke17.1v1/Documentation/NDKExamples/examples/NormaliseExecute.cpp` exists (194 lines). The registration `Description` exact form is therefore [E]: `static Op* NormaliseExecuteCreate(Node* node) { return new NormaliseExecute(node); }` (L82–85) and `const Op::Description NormaliseExecute::description ( CLASS, NormaliseExecuteCreate );` (L90), matching the header constructors `Description(const char* n, OpConstructor c, License* lic = nullptr)` at `Op.h` L2365 (further overloads L2373, L2387, L2396). **D-T03-2's "exact constructor form" sub-question is RESOLVED [E]**; the runtime sub-question (does the class actually load in a fresh GUI session) remains a live T06/T11 gate, unchanged.
6. **`Op::Description::find` line numbers:** [E] `Op.h` L2409 `find(int)` / L2482 `find_description(const char*, const Op*)` confirmed as cited in r1 §1.

## 2. Finding 4 — executable launch, acquisition, abort, lifecycle, publication

### 2.1 Launch pathway (documented, complete)

- **[E]** `NormaliseExecute.cpp` L160–169: a `PyScript_knob(f, renderScript, "Get Max Value")` whose Python body opens the render panel for `[currentNode]` (`nukescripts.render_panel(nodeList, False)`). The shipped guide (`split-and-execute/executable.rst.txt`) documents the alternative single-frame invocation `nuke.execute(nuke.thisNode(), nuke.frame(), nuke.frame(), 1)` and states an Executable node "is included in NUKE's 'Render' menu".
- **[E]** Launch mechanics: the host calls `Executable::beginExecuting()` once, then `execute()` **once per frame** in the selected range/views (`Executable::views()` / `setViewsToExecute(const std::set<int>&)`, `Executable.h` L79/L75; `execFrameMode()`/`execViewMode()` default `WriteAny`, L99–117), then `endExecuting()` once. `executable()` returning `this` (guide + example L59) is required for the node to be treated as a render-style node.
- **[P]** M1 Analyze button = `PyScript_knob` invoking the render panel restricted to this node over the recorded analysis range (frame range from Target's format/range knobs), exactly the guide-documented pattern. No undocumented launch path is used.

### 2.2 Acquisition sequence, per analysis frame (all mechanics [E])

For each frame n in the recorded range, inside `Executable::execute()`:

1. [E] `OutputContext::defaultContext()` yields the execution context (frame/view of the frame being executed — guide text). Owner op = the analysis op itself (`this`); the **node input index** selects Target (0) or Source (1); the **op input index** is the node input's flattened position (r1 §3.1 `split_input` semantics; op inputs of a node input n start after all copies of earlier inputs, `split.rst.txt` "the Op generated by this is placed at input(2)").
2. [E] Create a local `Execute` (constructor `Execute.h` L63) once for the whole analysis; per frame: `Op* src = exec.generateOp(this, sourceOpInput, frame, view)` (`Execute.h` L85–91) — the locked Source op at donor frame n. The **requested context** is explicit (frame = n, view = render view); the **row source** is that returned op: `Interest interest(src, fx, fy, fr, ft, readChannels, true); interest.unlock();` then per row `Row row(fx, fr); row.get(*srcAsIop, ry, fx, fr, readChannels);` — the NormaliseExecute pattern (L137–149) applied to the generated op instead of `input0()`. (`Interest` ctors `Interest.h` L105/118/119; `Row::get(Iop&, ...)` `Row.h` L485; row buffers shared, never retained — `Row.h` L114–164, L407.)
3. [E] Progress: `progressFraction(ry, ft - fy)` per row (example L143) plus overall `progressFraction(n, nframes)` per analysis frame (`Op.h` L1950/L1955). Refined per-frame progress is available by overriding `Executable::getFrameProgress()`/`getFrameProgressMessage()` (`Executable.h` L48–61) — this is the documented hook for computation **after acquisition** (e.g. flow solve per frame): [P] M1 overrides `getFrameProgress()` and counts post-acquisition compute in the overall fraction; total progress = (frames acquired + frames solved) / (2 × nframes). No undocumented host progress plumbing is relied on.
4. [E] Abort: `if (aborted()) return;` inside the row loop (example L146) and per frame. `aborted()` — `Op.h` L2124: "True if one of the trees the op is in was aborted; ops should check this while processing and return quickly when true"; `Op::abort()` L2123 aborts all trees the op is in. On a returning `execute()`, the host still runs `endExecuting()`; **[P]** the M1 publication path checks an explicit completion flag set after the last frame, so an aborted run publishes nothing and the previous record is untouched (r1 §6 pattern, restated).
5. [E] Per-frame reset: `exec.reset()` after processing each frame (`Execute.h` L106–108: "In a typical loop you would call this after processing each frame number"), unlocking that frame's ops. The whole range shares one `Execute` instance; tree lock lifetime = between `generateOp` and the next `reset()`/`Execute` destruction (`Execute.h` L13–17, L69–80).
6. **Thread map [E/P]:** `Executable::isExecuteThreadSafe()` (`Executable.h` L43–47): "If you return true from this you cannot use any knob setting functions, in particular." `getFrameProgress()` is documented as called *by the execute() function* (L48). **[P]** M1 returns **false**: `execute()` then runs on the caller/main execution path where the guide-cited `endExecuting()` `knob()->set_value()` publication (example L116–119) is legal without the thread-safety restriction; no knob writes occur inside `execute()` either way. The actual thread identity of `execute()`/`endExecuting()` in the live host is not named in headers — **[U] D-T03-8** (folded into D-T03-3 verification below).
7. **[P]** Engine-owned copies only: descriptor/flow data extracted into plugin-owned buffers inside `execute()`; nothing derived from `Row`/`Interest`/generated-`Op*` pointers is retained past `reset()` or `Execute` destruction.

### 2.3 Publication: identity, validation, immutability

- **[E]** Publication hook: `endExecuting()` → `knob("maxValue")->set_value(...)` (example L116–119; guide). The record knob (hidden multiline MA1 + analysis-key) is written by the same documented call form.
- **[P]** Atomic publish protocol: at end of `execute()`, if and only if all frames completed un-aborted, compute the record's identity key from the captured inputs (engine contract §9); in `endExecuting()` perform **final validation** (identity key still equals the captured key; byte payload complete), then publish MA1 + key in two `set_value` calls on the record knobs, and only then set the completion marker. Any mismatch → publish nothing; previous record retained intact (engine contract §9).
- **[P]** Immutable + previous-retention: MA1 is replaced only by a whole-payload write; no incremental edits. Aborts, failures, and validation mismatches leave the old record serving output.
- **[E]** `knob_changed(Knob*)` (`Op.h` L935) fires on the write; [P] M1 ignores record-knob `knob_changed` except for the completion marker.

### 2.4 Invalidation triggers (finite, enumerated)

| # | Trigger | Effect [P, grounded E] | Stop condition |
|---|---|---|---|
| 1 | User edits Target/Source pixels or upstream ops (any frame) | Upstream op hash changes → identity key at next validation differs → reanalysis flagged; current record keeps serving until superseded | Identity-key mismatch observable via appended hash (`Op::append(Hash&)` L1395) |
| 2 | New Analyze run started | Versioned job token increments; previous job's results discarded at its publish (never published); new job owns publication | Two jobs never both publish: token check in `endExecuting` |
| 3 | Record-knob content change (slip/review are separate knobs; MA1 only via publish) | Whole-range invalidation via `append(Hash&)`/`knobStorePost` (`Op.h` L1395, L788–790) | — |
| 4 | Manual slip/review edit at frame F | Per-frame knob change alters hash at F only (`varyingOutputHash` `Op.h` L536–543; animated-knob granularity, r1 §5) — neighbor-cache non-disturbance remains **[U] D-T03-4** | Observed F±1 no-recompute (T16/T17) |
| 5 | Node deleted mid-job | **[U] D-T03-5** (unchanged from r1): no SDK callback guarantees cancellation; `aborted()` is the only cooperative channel; no late access — plugin retains only copied data, publication guarded by the completion marker and node/Op pointer checks at `endExecuting` | Recorded live observation (T11) |
| 6 | Script saved mid-job | Knobs saved are the pre-publish values; a mid-job save cannot contain the new record (publish is a single `endExecuting` step after completion) — **[U] D-T03-6** save-vs-publish ordering still needs live evidence | T11/T13 save/reopen evidence |
| 7 | Analysis superseded by node input rewiring | `Execute` lock spans only generate→reset; after reset, host restructuring is visible; running job validates identity at publish (§2.3) and discards on mismatch | Same as trigger 1 |

**No legal pathway is precluded by the documented mechanism:** launch (§2.1), acquisition with exact owner/input/context/row (§2.2), cooperative abort (§2.2.4), publication (§2.3), and per-frame hash granularity (§2.4.4) are each line-cited. Every remaining risk is a runtime [U], none is a missing-API incompatibility, so **no behavior needs to be returned for a scope decision** on the current evidence.

## 3. Finding 6 — frame-local state: exact-frame presence, value, removal, serialization, authority

All knob state below uses **animated keyable knobs** (`slip` int, `reviewed` bool, `flagged` bool) on the node's Op. Base `Knob` extends `ValueStuffI` (`Knob.h` L135), which exposes the exact-frame API family (all [E], `ValueStuffI.h`):

| Operation | API | Line | Documented semantics |
|---|---|---|---|
| Write override at F | `bool set_value_at(double v, double time, int channel = -1)` | L220–226 | "If the knob is not animated this is the same as set_value()" — **trap**: animation must exist first |
| Ensure animated | `bool set_animated(int channel = -1)` | L506 | Turn on animation |
| Exact key presence | `bool is_key_at(double time, int channel = -1, int view = -1) const` | L337–340 | "Return true if there is a keyframe at \a time" — **exact**, not evaluated/held |
| Exact key write | `bool set_key_at(double time, int channel = -1, int view = -1)` | L237–242 | Key at exact time |
| Exact key removal | `bool remove_key_at(double time, int channel = -1, int view = -1)` | L306–308 | "Removes all keyframes at \a time"; returns true if deleted |
| Value at F | `double get_value_at(double time, int channel = 0) const` (+`_view`/context overloads) | L369–390 | Evaluated value at time |
| Key census | `int getNumKeys(int channel, int view)` | L403–407 | Key count (0 = no keys anywhere) |
| Nearest key lookup | `int getKeyIndex(double& time, int channel, int view)` | L409–413 | Index of key near time |
| Key time by index | `double getKeyTime(int keyindex, int channel, int view)` | L459–464 | Exact key time |
| Animation state | `bool is_animated(int channel)` / `clear_animated(int channel)` | L515/L525 | Animated flag |

- **Presence vs evaluated value [E]:** `is_key_at(F)` distinguishes an exact key at F from a merely evaluated (held/interpolated) value; `get_value_at(F)` alone cannot (it returns evaluated values on keyless frames). The reviewed-marker and exact-frame lookups in R2 finding 6 are therefore served by `is_key_at` + `get_value_at`, both header-cited.
- **Present-zero vs absent [E]:** `is_key_at(F) == false` → no override exists (frame follows record/auto); `is_key_at(F) == true && get_value_at(F) == 0` → explicit zero override. The two cases are distinguishable without any invented representation.
- **No key bleed [P, with one named trap]:** `set_key_at`/`remove_key_at` act only at the exact time. However, curve *interpolation* between keys is inherent to animated knobs: a new key at F can change evaluated values on frames between neighboring keys. `setKeyFrame`/`addKeyFrame` (`ValueStuffI.h` L427–450) accept `interp`/`extrap` `unsigned char` codes, **but no named interpolation constants exist in the installed DDImage headers** (checked `AnimationHolderI.h` — internal-use only; no `KF_*` constants anywhere in DDImage). **[U] D-T03-9**: the exact interp code for constant (step) keys is not exposed; mitigation options are (a) create/update keys via the documented Python knob API (guide/Python docs, user-side) with constant interpolation, or (b) a bounded host qualification recording the interp byte the host writes for a constant key. Owner: Researcher bounded follow-up on official 17.1 Python docs before T06 freezes the slip-knob write helper. PASS: named documented constant-interp mechanism; FAIL: none — fallback is constant-interp-by-Python (documented, no C++ invention). Regardless, `is_key_at`-authority and F±1 pixel preservation remain gated by D-T03-4 live checks.
- **Serialization [E]:** `Knob.h` L120–122: "The to_script() and from_script() methods are used to read and write the value as a text stream. This is used for saving scripts and also for implementing undo/redo." Per-frame keys of animated knobs therefore round-trip through script save/reopen by the host's standard mechanism. Exact per-frame serialization *content* is knob-class behavior, not header-visible — **[U] D-T03-10** (folded into T13/T16 fresh-process restore checks): a fresh process restores `reviewed`/`slip` exactly, verified by the observable checks below.
- **Hash participation [E]:** `Op::hash()` `Op.h` L526–531; `varyingOutputHash` L536–543 ("contributions from an animating source"); `knobStorePost(const OutputContext&, Hash&, Hash&)` L788–790 manipulates hash and editState together at store time. An exact key at F contributes to the op hash at context frame F — the same granularity r1 §5 relies on; neighbor non-disturbance stays **[U] D-T03-4**.
- **Single authority [P]:** `reviewed` lives in exactly one place: the animated `reviewed` knob. The engine record (MA1) **must not** duplicate reviewed state (resolves r1 §6 / engine lines 177–178 duplication flagged in R2 finding 6); the record lists which frames were reviewed at analysis *capture* time as advisory history only, never consulted at render.
- **Survival rules [P]:** successful reanalysis (new MA1 published) **preserves** existing `slip` and `reviewed` keys (they are separate knobs; the publish writes only MA1/key knobs). Input-identity replacement (trigger 1, §2.4) invalidates the record but not manual keys; their applicability is re-judged by identity comparison in the product layer (plan T16/T17 evidence defines the observable). Return-to-auto = `remove_key_at(F)` on `slip`; clear-reviewed = `remove_key_at(F)` on `reviewed`.

### 3.1 Independent observable checks (R2 finding 6 requirement, restated as finite checks)

Each check is performed on real Nuke 17.1 v2 hosts, Linux (Mustafar) and Windows (Kamino-3), independently; observer records fresh observed state. Owners: T16/T17 verifiers.

1. **Flag navigation:** set `flagged` key at F via `set_key_at`; navigate using exact-frame lookups (`is_key_at` scan over range); observed next/prev flag frames match the keys exactly; keyless frames report false.
2. **Before/After:** Before shows record-driven output at F; After shows slip-override output; difference observable only at F (F±1 outputs byte-identical to pre-edit hashes — D-T03-4 evidence).
3. **Clear reviewed:** `reviewed` key at F removed (`remove_key_at` returns true); `is_key_at(F)` false; navigation no longer reports F.
4. **Nonzero slip on dual donors:** slip ±2 at F changes both donor frames (observable donor provenance/permit evidence); render output changes only at F's cache entry (hash delta at F only).
5. **Fresh-process exact restore:** save, quit, relaunch, reopen: `getNumKeys`, each key time/value via `getKeyTime`/`get_value_at` byte-exact for slip/reviewed/flagged on the dual-donor clip (D-T03-10 evidence).
6. **F±1 unchanged:** after any single-frame edit, renders at F−1/F+1 produce identical hashes/pixels to before the edit (neighbor-cache isolation).
7. **Present-zero:** explicit `slip=0` key at F survives reanalysis and reopen and is *not* treated as "no override" by flag navigation or reviewed logic.
8. **Reanalysis vs different inputs:** successful reanalysis preserves all manual/review keys (check 5's census repeated); a genuinely different input identity shows the record-invalidated state per engine contract §9, with manual keys retained per §3 survival rules.

## 4. Correction list, cross-referenced

| # | Supersedes | Correction |
|---|---|---|
| C1 | r1 §3.2/§3.3 (`generateOpForInput`), R2 finding 4 | Symbol nonexistent; use `Execute::generateOp(Op*, int inputnumber, frame, view)` → `Op*` (§1.2) |
| C2 | r1 §3.3 acquisition step | Row/Interest read from the **generated** op returned by `generateOp`; never re-fetch via `input0()` |
| C3 | r1 §3.2 (`generateOpGraphForInput` implied usable as op source) | Returns `OpGraphLocation`; pixel access via `generateOp` only (§1.3) |
| C4 | r1 D-T03-2 (example sources absent) | `NormaliseExecute.cpp` is installed at `Documentation/NDKExamples/examples/`; `Description` exact form now [E] (§1.5); runtime-load subgate stays open |
| C5 | r1 §3.2 (`input_frame` advice) | No `input_frame` API in installed headers; **[U] D-T03-7** bounded doc follow-up before freezing the analysis-op hash contract |
| C6 | r1 §6 / engine record (reviewed in both records) | Single authority: animated `reviewed` knob only (§3) |
| C7 | r1 §3.2 [P] `isExecuteThreadSafe()=false` | Restated with its documented rationale (knob-set restriction) and folded thread-identity question into D-T03-8 |
| C8 | r1 §5 (silent interpolation assumption) | Interp-code constants not exposed in DDImage headers; **[U] D-T03-9** named, with documented fallback |

## 5. Open gates (all [U]; none blocks research PASS)

| Gate | Question | Owner | PASS | FAIL/escalation |
|---|---|---|---|---|
| D-T03-3 (+D-T03-8) | Abort responsiveness; `endExecuting` publication lands; concurrent-edit safety; actual execute/endExecuting thread identity with `isExecuteThreadSafe()=false` | T11/T12 verifiers (live v2 hosts) | Recorded observations meet r1 D-T03-3 criteria | Hang/corruption/un-cancelable → behavior returns for user decision |
| D-T03-4 | Single-frame knob edit spares neighbor caches/pixels | T16/T17 verifiers | Check 6 above passes both platforms | Neighbors recompute → slip-knob design revision |
| D-T03-5 | Node deletion mid-job outcome | T11 verifier | No crash; old record retained; no partial publish | Crash/record corruption → stop, user decision |
| D-T03-6 | Save-vs-publish ordering; post-publish save/reopen integrity | T11/T13 verifiers | Save after Analyze reopens with new record | Stale/partial record → publication protocol revision |
| D-T03-7 | Documented time-independence hook (or explicit absence) for analysis-op hash | Researcher (bounded doc follow-up) | Named hook or explicit statement; hash contract frozen accordingly | — (documented absence is itself a PASS) |
| D-T03-9 | Documented constant-interpolation mechanism for exact-frame keys | Researcher (bounded doc follow-up on official 17.1 Python docs) | Named mechanism (Python-side or recorded interp byte) | Fallback: constant keys created via documented Python API |
| D-T03-10 | Per-frame key serialization round-trip in fresh process | T13/T16 verifiers | Check 5 above passes | Keys lost/shifted on reopen → persistence design revision |
| D-T03-1 | Linux compiler qualification (unchanged, r1) | T06 implementer | Example links/loads with `_GLIBCXX_USE_CXX11_ABI=1` | `abi:cxx11` unresolved → Linux row blocked pending toolchain provisioning |

## 6. Verdict

**PASS** — R2 findings 4 and 6 are resolved to source-cited actionable sequences (§2, §3) plus a correction list (§4); every residual risk is an explicitly gated runtime or bounded-documentation unknown (§5), none is an unresolved viability treated as established. The documented SDK mechanism supports the required launch/abort/acquisition/publication and exact-frame persistence interactions; no required interaction is precluded, so no behavior is returned for a scope decision at this stage. All live claims remain assigned to their named verification owners; future v2 Linux/Windows checks stop at each gate's finite condition above.

**Document SHA-256:** to be recorded by the orchestrator at bind time. Search boundary honored throughout; no commit made (not in this task's scope).
