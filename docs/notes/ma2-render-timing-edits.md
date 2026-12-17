# P4: Render Timing from Edited RIFE Retimer Keys (AE)

**Verdict: UNBLOCKED — bounded mechanism inside `after_effects/` and `after_effects_ma2/` only; NO engine (`perf::`) change needed.**

---

## Named Mechanism

**AEGP direct Retimer-stream read + direct `perf::stageSamples` staging (with 1-byte `storage::script` flag).**

1. In `after_effects/cep/host/bridge.jsx`, `exportedRetimer()` removes the per-key comparison refusal (`:150-155`) and `keys.numKeys !== rows.length` / `keys.expressionEnabled` checks (`:147`), keeping only the mode/fps structural check so `r(3)` ("Source frame") is guaranteed to hold native Source frame ordinals. As today (`:324-329`), `bridge.jsx` disables the paired Retimer, enables Motion Align 2, stores `pair = {ma: f, rt: exported}` on `job`, and queues action `9`. A 1-line helper `useRetimer: function(){ return job && job.pair ? "1" : "0"; }` is exposed on `$.global.shiftloomDock`.
2. In `after_effects_ma2/PanelAction.inl`, for `job.action == 9`, the native action queries `storage::script(in, "$.global.shiftloomDock.useRetimer()") == "1"` (reusing the existing ExtendScript bridge channel, 1 byte — no `ShiftloomAction` or `Panel.cpp` change) and passes `bool useRetimer` to `analyseNow(in, nullptr, ui, true, useRetimer)`.
3. In `after_effects_ma2/MotionAlign2AE.cpp`, when `timingOnly && useRetimer`:
   - `reusableTiming()` passes `allowSame = true` to `engineOnly()` (`:982-997`) so re-rendering edited keys with the **same** fractional engine (e.g., RIFE CUDA -> RIFE CUDA) is allowed as well as switching fractional engines (e.g., RIFE CUDA -> FFmpeg). All existing manifest, input-digest, and v2 `timingKey` / `canReuseTiming` checks remain intact (the stale-record refusal at `:2851` stays).
   - Inside `if (reused)` (`:2802-2848`), instead of calling `perf::restage()` on the saved `analysis.samples.rows`, `analyseNow` reads the paired Retimer at 0-based effect index `re.index - 1` directly via AEGP (`AEGP_EffectSuite5::AEGP_GetLayerEffectByIndex` + `AEGP_StreamSuite6::AEGP_GetNewEffectStreamByIndex(..., 3, ...)` + `AEGP_GetNewStreamValue(..., AEGP_LTimeMode_CompTime, &tg.compTime[i], FALSE, &val)`), converts each evaluated Source ordinal `v` to a `perf::ResolvedSample` (`Direct` or `Between`, inverse of `ExportRetime.inl:40-42`), normalizes the non-keyed metadata (`inputs.sourceVeto` zeroed, single covering `Shot`, cleared `refineReports` and `holdAfter`/`d.hold`), and calls the existing public engine API `perf::stageSamples(...)` directly (already called at `MotionAlign2AE.cpp:2841`).
   - Publication (`:2885-3137`) and dock mapping readback (`PanelAction.inl:228-266`) run unchanged, publishing a `perf::parseAnalysis`-valid `analysis.txt`, new `slot-*.rgba` payloads, and updated `OutputRecord` rows that reflect the edited curve.

---

## Findings (with file:line citations)

### 1. How the engine path reads the per-Target-frame Source mapping during `timingOnly`

- Entry: `PanelAction.inl:206` calls `analyseNow(in, nullptr, ui, job.action == 9)` (`timingOnly = true`).
- Reuse & verification (`MotionAlign2AE.cpp:2656-2787`):
  - `:2657` requires `request.sampleFast` (fractional engine: RIFE CPU, RIFE CUDA, or FFmpeg).
  - `:2658-2661` reads `stateTextForDraw(in)` and parses the manifest `m`.
  - `:2681` calls `engineOnly(m, opt)` (`:982-997`). **Note:** `:992` rejects `prior.sampling == o.sampling`, which would block same-engine re-rendering of edited Retimer keys unless relaxed when `useRetimer` is true.
  - `:2690-2717` verifies and loads `analysis.txt` (`saved.files[0]`) into `perf::Analysis analysis` via `perf::parseAnalysis(...)`, requiring `analysis.sampled == true` and matching Target/Source ranges.
  - `:2718-2748` for v2 records recomputes `perf::timingKey(fresh, keyInputs(fresh))` (`engine/perf/Reuse.cpp:53-108`) and checks `perf::canReuseTiming(analysis, key, request.settings.performance.sampling, false)` (`engine/perf/Reuse.cpp:110-118`, which **already allows** `requested == saved.settings.performance.sampling`).
  - `:2773-2785` re-verifies every recorded Target and Source input digest.
- Staging (`MotionAlign2AE.cpp:2802-2848`):
  - `:2804-2809` constructs `perf::Inputs inputs` (`targetCount`, `coverage.{frames, native, rate}`, `sourceVeto`).
  - `:2816-2821` (v2): calls `perf::restage(inputs, analysis, perf::sampleBackend(mode), ...)` (`engine/perf/Reuse.cpp:156-171`). Inside `restage`, `perf::rebuildResolved(saved)` (`Reuse.cpp:120-154`) reads `saved.samples.rows` and `saved.samples.slots` into `std::vector<perf::ResolvedSample>`, then calls `perf::stageSamples(...)` (`Reuse.cpp:170`, defined in `engine/perf/Sampling.cpp:87-268`).
  - `:2822-2843` (v1): builds `std::vector<perf::ResolvedSample> rows` directly in `MotionAlign2AE.cpp` and calls `perf::stageSamples(...)` directly (`:2841`).
  - `perf::stageSamples` (`engine/perf/Sampling.h:89`, `Sampling.cpp:87-268`) is already a public engine API taking an arbitrary `std::vector<perf::ResolvedSample>` and staging `Direct` / `Between` frames via `hooks.rife` (RIFE CPU, RIFE CUDA, or FFmpeg `DraftSampler` in `engine/perf/RifeBinding.cpp:18-44,109-124`).
- Publication & render:
  - `MotionAlign2AE.cpp:2885-2973` serializes `analysis` (`perf::serializeAnalysis`), builds each `store::OutputRecord` (`start=`, `fraction=`, `donor=`, `slot-<k>.rgba`) from `analysis.samples.rows[i]` and `analysis.samples.slots`, and publishes via `job.publish(...)` (`:3137`).
  - At render time, `smartRender` (`MotionAlign2AE.cpp:3571,3598`) parses `analysis.txt` via `perf::parseAnalysis` (which runs `validate()` in `engine/perf/Analysis.cpp:332-453`) and calls `perf::render` -> `renderRow` (`engine/perf/Reconstruction.cpp:112-211`), which reads `a.samples.rows[row]` and `a.samples.slots[sample.index]`.

### 2. Where the dock can read edited keys & existing channels to the native action

- **ExtendScript read site:** In `after_effects/cep/host/bridge.jsx:143-155`, the paired Retimer is `r = l.property("ADBE Effect Parade")(f.propertyIndex - 1)` and its `"Source frame"` parameter is `r(3)` (`after_effects_fr/RetimeAE.inl:34`). ExtendScript can read keys via `r(3).keyTime(i)` / `r(3).keyValue(i)` (`bridge.jsx:150-153`) or evaluate the curve at any comp time `t` via `r(3).valueAtTime(t, false)` (already used in `readTiming` at `bridge.jsx:514`).
- **Existing channels between ExtendScript and the native action:**
  1. `ShiftloomAction` (`after_effects/Panel.h:7-18`, `after_effects/Panel.cpp:52-62`): carries only 5, 9, or 11 fixed `%d` integers parsed from `$.global.shiftloomDock.request()` plus fixed `char error[512]`. **No variable-length key/text channel exists here.**
  2. `storage::script(in, code)` (`after_effects/Storage.inl:7-32`): already used by `PanelAction.inl:212,266,269` and `PanelHost.inl:140` to query `$.global.shiftloomDock.*` and receive a string result, **but `Storage.inl:25` enforces a hard 8192-byte response limit**, making it unsuitable for passing an arbitrary-length array of per-frame key values on long shots.
- **Why no key-array transport is needed:** `bridge.jsx:324-328` only disables the Retimer (`exported.enabled = false`) and leaves it on the layer directly above Motion Align 2 (0-based index `re.index - 1`, `MotionAlign2AE.cpp:2114`). `analyseNow` already holds `re.layer`, `re.index`, `AEGP_EffectSuite5`, `AEGP_StreamSuite6`, and every Target row's exact rational comp time `tg.compTime[i]` (`MotionAlign2AE.cpp:2939`, identical to the `start=` time exported by `ExportRetime.inl:40`). Native C++ can evaluate `r(3)` directly with `AEGP_GetNewStreamValue(g_pluginId, retimerStream, AEGP_LTimeMode_CompTime, &tg.compTime[i], FALSE, &value)` (same comp-time evaluation pattern as `CompCanvas.inl:118` and stream checkout pattern as `MotionAlign2AE.cpp:2285,2333`), requiring only a 1-byte `"1"`/`"0"` flag over the existing `storage::script` channel (`$.global.shiftloomDock.useRetimer()`).

### 3. What the RIFE Retimer effect itself does at render with its keys

- `after_effects_fr/RetimeAE.inl:42-112` (`retimePre`):
  - For Mode 2 (`mode == 2`, `:59`), reads `at = get(3)` (evaluated `"Source frame"` at `in->current_time`), snaps within `1e-7` to integer (`:60-61`), takes `a = floor(at)`, `b = ceil(at)` (`:62`), computes `data->t = b > a ? (at - a) / (b - a) : 0` (`:76`), and checks out Source frames `a` (and `b` if `data->t > 0`) at `frame / fps` (`:83-103`).
- `after_effects_fr/RetimeAE.inl:113-160` (`retimeRender`):
  - When `data->t == 0`, outputs frame `a` directly; when `data->t > 0`, calls `fr::RifeSession::retimePreview(...)` (`:127-130`).
  - `framerepair/Rife.cpp:1056-1085` (`retimePreview`): always opens RIFE on **`Backend::Cuda`** (`:1065`) and interpolates live on the fly per rendered frame, with no disk slot cache and no engine choice.
- **Comparison with "Render timing":** The RIFE Retimer effect **does** already render the user's edited keys live in AE on its own, **but only via live on-demand RIFE CUDA**. Dock "Render timing" (action 9) is distinct: it disables the Retimer, enables Motion Align 2 (`bridge.jsx:324-328`), and pre-renders verified disk-cached `slot-*.rgba` frames using the **dock-selected engine** (`RIFE CPU`, `RIFE CUDA`, or `FFmpeg` minterpolate) into Motion Align 2's durable Results store (`MotionAlign2AE.cpp:2885-3137`).

### 4. Engine (`perf::`) validation compatibility check (why no `perf::` change is needed)

Every invariant checked by `perf::stageSamples` (`engine/perf/Sampling.cpp:87-268`) and `perf::parseAnalysis` -> `validate()` (`engine/perf/Analysis.cpp:332-453`, run on every frame in `smartRender` at `MotionAlign2AE.cpp:3571`) is satisfied purely from `MotionAlign2AE.cpp`:

- **Inverse of `ExportRetime.inl:40-42`:** `ExportRetime` writes key time `start = tg.compTime[i]` and value `v = lo * (1 - frac) + hi * frac` (native Source ordinal). Evaluating `r(3)` at `tg.compTime[i]` recovers `v`. Snap `std::abs(v - std::round(v)) < 1e-7` to integer (matching `RetimeAE.inl:60-61`), verify finite and within `[donorFrames.front() - 1e-7, donorFrames.back() + 1e-7]` (clamping endpoint epsilon, refusing out-of-range), then `loOrd = floor(v)`, `a = loOrd - donorFrames.front()`, `frac = v - loOrd`:
  - `frac == 0` -> `ResolvedSample{phase = v, shot = 0, op = {Direct, a}, reason = Manual, protect = None, constrained = false}`.
  - `0 < frac < 1` -> `ResolvedSample{phase = v, shot = 0, op = {Between, a, a + 1, frac}, reason = Manual, protect = None, constrained = false}` (`donorNative[a + 1] - donorNative[a] == 1` holds on AE because `sourceT.rows` are contiguous native frames, `MotionAlign2AE.cpp:2396-2403`).
- **Cut vetoes (`Sampling.cpp:115`, `Analysis.cpp:408`):** Setting `inputs.sourceVeto.assign(analysis.donorFrames.size(), 0)` before calling `perf::stageSamples` ensures user-edited fractional frames across a detected Source cut are staged cleanly and `out.veto` matches `Analysis.cpp:378,408`.
- **Shot bounds (`Analysis.cpp:285-294, 320, 363, 403-407, 420-423`):** Setting `analysis.shots = {perf::Shot{0, n, 0, m}}`, `analysis.refineReports.clear()`, and `d.shot = 0` for all `d` in `analysis.decisions` satisfies `checkPartition` and prevents `validate()` from refusing user-edited `Between` frames that cross an analysed shot cut.
- **Hold rows (`Analysis.cpp:364, 370-373, 391-399`):** Clearing `analysis.settings.performance.holdAfter.reset()` and setting `d.hold = false` for all `d` in `analysis.decisions` allows user-edited keys after an analysed Hold frame without violating `validate()`.
- **Future `timingKey` reuse (`engine/perf/Reuse.cpp:53-118`, `MotionAlign2AE.cpp:2722-2748`):** `perf::timingKey` does **not** hash `samples`, `shots`, `decisions`, or `refineReports`, and `reusableTiming()` builds `fresh.settings = request.settings` from live controls (which still carry `holdAfter`). Leaving `analysis.timingKeySha256` untouched means subsequent engine switches (e.g., RIFE CUDA -> FFmpeg after rendering edited keys) automatically pass `canReuseTiming` and restage the edited timing via `perf::restage`.
- **Interaction with T3b:** T3b already updates `directMovie` (`MotionAlign2AE.cpp:1361-1363`) to accept a disabled paired Retimer directly above Motion Align 2; since `bridge.jsx:326` disables the Retimer before `analyseNow` takes `capturedAt` (`:2357`), no timestamp mismatch occurs.

---

## Exact Edit List for T12

Files touched (3 files, all inside `after_effects/` and `after_effects_ma2/`):

1. **`after_effects/cep/host/bridge.jsx`**
   - `exportedRetimer(l, f)` (`:141-157`):
     - Remove the per-key comparison loop (`:150-155`, throwing `"RIFE Retimer keys differ from saved timing..."`).
     - In the structural check (`:146-149`), remove `!rows.length`, `keys.expressionEnabled`, `keys.numKeys !== rows.length` (and unused locals `keys`, `rows`, `linear` at `:145`). Keep the Mode-2 and native-fps check:
       ```js
       if(r(1).value!==2||r(1).numKeys||r(1).expressionEnabled||
          r(4).numKeys||r(4).expressionEnabled||
          Math.abs(r(4).value*l.source.frameDuration-1)>0.0001)
           throw Error("Check the active RIFE Retimer. Bypass it and enable Motion Align to render saved timing.");
       ```
   - `$.global.shiftloomDock` (`:192-206`): add 1-line helper:
     ```js
     useRetimer:function(){return job&&job.pair?"1":"0";},
     ```

2. **`after_effects_ma2/PanelAction.inl`**
   - Before `analyseNow` (`:206`):
     ```cpp
     const bool useRetimer = job.action == 9 && storage::script(in, "$.global.shiftloomDock.useRetimer()") == "1";
     const AnalyseOutcome outcome = analyseNow(in, nullptr, ui, job.action == 9, useRetimer);
     ```

3. **`after_effects_ma2/MotionAlign2AE.cpp`**
   - `engineOnly` (`:982-997`): add optional parameter `bool allowSame = false`; change `:992` from `prior.sampling == o.sampling` to `(!allowSame && prior.sampling == o.sampling)`. (`surfaceText` at `:1155` stays unchanged with default `false`.)
   - `analyseNow` signature (`:2232`): add `bool useRetimer = false` default parameter.
   - `reusableTiming` (`:2681`): pass `timingOnly && useRetimer` as `allowSame` to `engineOnly(m, opt, timingOnly && useRetimer)`.
   - Inside `if (reused)` (`:2802-2848`): add a branch `if (timingOnly && useRetimer)` before `if (analysis.recordVersion == 2)` that:
     1. Verifies `re.index > 0`, acquires the effect at `re.index - 1` via `AEGP_EffectSuite5::AEGP_GetLayerEffectByIndex` (with `EffGuard`), confirms its match name is `"Shiftloom RIFE Retimer"`, and acquires param stream `3` (`"Source frame"`) via `stream->AEGP_GetNewEffectStreamByIndex` (with `StreamGuard`).
     2. Loops `i = 0 .. analysis.recipes.size() - 1`, calls `stream->AEGP_GetNewStreamValue(g_pluginId, retimerStream, AEGP_LTimeMode_CompTime, &tg.compTime[i], FALSE, &val)` (disposing `val`), validates finite and in `[donorFrames.front() - 1e-7, donorFrames.back() + 1e-7]` (refusing otherwise), clamps to `[donorFrames.front(), donorFrames.back()]`, snaps within `1e-7` to integer, and builds `perf::ResolvedSample` (`Direct` or `Between`, `reason = Manual`, `protect = None`, `shot = 0`, `phase = v`).
     3. Normalizes `inputs.sourceVeto.assign(analysis.donorFrames.size(), 0)`, `analysis.shots = {perf::Shot{0, n, 0, m}}`, `analysis.refineReports.clear()`, `analysis.settings.performance.holdAfter.reset()`, and `d.shot = 0; d.hold = false;` across `analysis.decisions`.
     4. Calls `perf::stageSamples(inputs, rows, perf::sampleBackend(mode), hooks.rife, reader, identity, slots, hooks.cancelled, stageProgress)` and stores `analysis.settings.performance.sampling = mode; analysis.samples = std::move(staged);`.
   - Keep the existing `else` branches (`recordVersion == 2` -> `perf::restage`, `recordVersion == 1` -> `perf::stageSamples`) and the stale-record refusal at `:2850-2852` untouched.

No changes to `engine/perf/`, `after_effects/Panel.h`, `after_effects/Panel.cpp`, `after_effects/Storage.inl`, `after_effects/cep/index.html`, `after_effects/cep/panel.js`, or `after_effects_fr/RetimeAE.inl`.
