# Review: AE panel controller plan r1 (`docs/notes/ae-panel-controller-plan-r1.md`)

Independent plan review (single review allowed for this scope), 2026-12-17.
Reviewed commit: `0f68a45` (`docs/notes/ae-panel-controller-plan-r1.md`), against `docs/notes/ae-panel-retimer-sync-debug.md`, the live repository code in `/home/npittas/.t3/projects/shiftloom-motion-align`, and `/home/npittas/.t3/projects/shiftloom/AGENTS.md` (Binding PLAN APPROVAL GATE, Binding testing-agent rules, Binding build rules, Team assignments).

## Verdict

**needs corrections** (10 findings).

The plan's overall direction (D1–D5, removing `editing` and Read/Apply, file-based Retimer status polling at 400 ms, and posing Q1/Q2 to the user) is sound and minimal, and the 400 ms `window.cep.fs.readFile` approach is cheap because it never touches ExtendScript or AE's main thread. However, the plan cannot be dispatched as written because of guaranteed runtime/build failures against the actual code (missing `PF_ParamFlag_SUPERVISE`, omitted `ShiftloomRetimeAE` build target and un-installed `index.html`, `panel.js:412` regex rejecting Outcome B, tab-switch lockout, `moveTo` direction and stale-reference bugs, `#monitor` clobbering), an inconsistent scope exclusion for Frame Repair Effect Controls, and missing PLAN APPROVAL GATE fields.

## Findings

### 1. T7 (`MotionAlign2AE.cpp`): `kParamSampling` (Engine) lacks `PF_ParamFlag_SUPERVISE`, so `userChangedParam` will never run

- **Location**: Plan T7 (lines 216–228); `after_effects_ma2/MotionAlign2AE.cpp:519, 531, 590`; `third_party/ae-sdk/AfterEffectsSDK/Examples/Headers/AE_Effect.h:471-473, 1197-1203`.
- **Problem**: `MotionAlign2AE.cpp:590` registers `kParamSampling` with `supervised = false`:
  `popup("Engine", ..., ma2::kParamSampling, ma2::kSamplingRifeCuda, false, false);`
  In the After Effects SDK, `PF_Cmd_USER_CHANGED_PARAM` is only dispatched when `PF_ParamFlag_SUPERVISE` is set on the parameter (`AE_Effect.h:471-473, 1197-1203`). T7 only adds a branch in `userChangedParam` (:3824) and does not change `paramsSetup` (:590), so editing Engine in Effect Controls will never invoke the handler and V6 will fail.
- **Correction**: Add `MotionAlign2AE.cpp:590` (`paramsSetup`) to T7's scope and actions: pass `supervised = true` for `kParamSampling` so `PF_ParamFlag_SUPERVISE` is set.

### 2. T11 (Build & install): Wrong Retimer build target (`ShiftloomFrameRepairAE` instead of `ShiftloomRetimeAE`), `index.html` is not installed, and unverified host-local scripts

- **Location**: Plan T11 (lines 272–279), "Rules copied into every brief" (line 104); `cmake/AfterEffectsFrameRepair.cmake:58, 77-88, 103-104`, `after_effects_fr/FrameRepairAE.cpp:2528-2529`, `scripts/windows/build-ae.ps1:5, 19`, `scripts/windows/install-ae.ps1:18-43`, `scripts/windows/_common.ps1:25`.
- **Problem**:
  1. T11 states `ShiftloomFrameRepairAE (Retimer lives there)`. In reality, `RetimeAE.inl` is compiled under `#ifdef SHIFTLOOM_RETIME_AE` (`FrameRepairAE.cpp:2528-2529`) into its own separate target, `ShiftloomRetimeAE` (`ShiftloomRetimeAE.aex`). Building only `ShiftloomMotionAlign2AE`, `ShiftloomFrameRepairAE`, and `ShiftloomControls` leaves T9 and T10a unbuilt and uninstalled.
  2. `ShiftloomControls` is the native AEGP `.aex` (`after_effects/Panel.cpp`), not the CEP dock files. Moreover, `scripts/windows/install-ae.ps1:20-21, 31` copies only `bridge.jsx` and `panel.js` and **does not copy `after_effects/cep/index.html`**, which T4 modifies (removing Read/Apply buttons, adding `#interp` and `#retimerUses`). Running the updated `panel.js` against the old `index.html` will throw on null DOM lookups (`$("interp")`, `$("retimerUses")`).
  3. T11 points to unverified host-local paths (`D:\ShiftloomBuild\fix89\build.ps1`, `D:\ShiftloomBuild\aeinst-run.ps1`) instead of the committed repo scripts (`scripts/windows/build-ae.ps1`, `scripts/windows/install-ae.ps1`), does not state the precondition that `AfterFX` is closed before install (`install-ae.ps1:15`), and line 104's Kamino-3 process check omits `cargo, rustc` (`_common.ps1:25`).
- **Correction**:
  - Update T11 to build all four targets (`ShiftloomMotionAlign2AE`, `ShiftloomFrameRepairAE`, `ShiftloomRetimeAE`, `ShiftloomControls`) via `scripts/windows/build-ae.ps1` and install via `scripts/windows/install-ae.ps1` (checking that `AfterFX` is not running, without closing it if any task is active).
  - Add a bounded action (in T4 or a small task before T11) to update `scripts/windows/install-ae.ps1` so it also copies and hash-verifies `after_effects\cep\index.html` into both CEP extension directories.
  - Add `cargo, rustc` to the Kamino-3 build process check on line 104.

### 3. D3 / T1(d) / T8 (`stamp()` signature & `panel.js:412`): Outcome B is rejected by `panel.js`, throws on non-valued parameters, and triggers `inspect` during playback

- **Location**: Plan D3 (lines 69–74), T1(d) (line 115), T8 (lines 187–197); `after_effects/cep/panel.js:412`, `after_effects/cep/bridge.jsx:194-200, 309`, `after_effects_ma2/MotionAlign2AE.h:27-51`, `after_effects_fr/FrameRepairAE.cpp:2357-2435`.
- **Problem**:
  1. `panel.js:412` checks `/^(none|[0-9]+:[0-9]+:[0-9]+)$/.test(stamp)`. If Outcome B appends any signature to `stamp()`, `panel.js:412` silently discards every poll. T8 says `panel.js` is edited "only if needed"; under Outcome B it is mandatory.
  2. D3 excludes only "the arbitrary-data one" and T1(d) lists only Motion Align 2 properties 1–20. In the real effects, Motion Align 2 has 45 parameters (`kParamCount = 46`, including `PF_Param_BUTTON` 2, 13, 14, 15; `ARBITRARY_DATA` 12; `GROUP_START/END` 20, 45; plus 24 Pair sliders 21–44) and Frame Repair also has `BUTTON` (2, 3, 8), `ARBITRARY_DATA` (4), and `NO_DATA` (5, 6). Reading `.value` on `PropertyValueType.NO_VALUE` or `PropertyValueType.CUSTOM_VALUE` throws in ExtendScript.
  3. On a keyed Retimer property (`r(3)` Source frame, etc.), `prop.value` evaluates at the current composition time `c.time`. During AE playback or scrubbing on a layer with Motion Align 2 and a keyed Retimer, `stamp()` changes every 1.5 s and fires `inspect`, which on tab 0 runs `queue(l, f, 1)` (`app.executeCommand("Shiftloom Panel Action")`), locking `#controls`, flashing `"Loading…"`, and risking interrupting playback.
- **Correction**:
  - For Outcome B, make updating `panel.js:412` mandatory (e.g., hash the content signature into an unsigned integer and allow `/^(none|[0-9]+:[0-9]+:[0-9]+(:[0-9]+)?)$/`).
  - Instead of an incomplete MA2-only exclusion list, read only the explicit known readable indices per effect (MA2: `1, 5, 6, 7, 8, 9, 10, 11, 16, 17, 18, 19` + pairs if needed; FR: `1, 7`; RT: `1..8` — cheap and avoids T1(d) altogether) or guard every property read with `p.propertyType === PropertyType.PROPERTY && p.propertyValueType !== PropertyValueType.NO_VALUE && p.propertyValueType !== PropertyValueType.CUSTOM_VALUE`. (If keeping T1(d), cover Frame Repair too.)
  - For keyed properties (`p.numKeys > 0`) in Outcome B, always include `p.numKeys`, and only include `p.value` (evaluated at `c.time`) once `c.time` is unchanged since the previous poll tick (so stationary Effect Controls edits are caught within one poll while active playback never triggers `inspect` / `app.executeCommand`).

### 4. D1 / T5 / T6 / T7 (Adoption): Wrong `moveTo` direction when Retimer is above MA2, stale ExtendScript reference in T5, missing adoption before Effect Controls "Analyse", and undo-group gap in `ExportRetime.inl`

- **Location**: Plan D1 (line 42), T5 Action 4 (line 178), T6 Action 2 (line 208), T7 (lines 216–228); `after_effects/cep/bridge.jsx:154-169, 313, 330-338`, `after_effects_ma2/ExportRetime.inl:71-97`, `after_effects_ma2/MotionAlign2AE.cpp:1399-1420, 2293-2309, 2463, 3851-3865`.
- **Problem**:
  1. **Direction bug**: Both T5 (`moveTo` to MA2's index) and T6 (`moveTo(idx)` then assume MA2 sits at `idx+1`) only work when the Retimer is below MA2 (`rtIdx > maIdx`). If a Retimer is above MA2 with another effect in between (`rtIdx < maIdx - 1`), `rt.moveTo(maIdx)` places the Retimer **below** MA2 and shifts MA2 to `maIdx - 1`.
  2. **Stale ExtendScript references in T5**: `moveTo` invalidates existing `PropertyGroup` references (`f` and `rt`) in `ADBE Effect Parade`. T5 Action 4 re-fetches only `f` and runs "before queueing", after `bridge.jsx:313` already called `exportedRetimer(l, f)` — leaving `exported` / `pair.rt` stale so `exported.enabled = false` or `restoreExport(job.pair)` throws `Object is invalid`.
  3. **Effect Controls "Analyse" button misses adoption**: D1 requires adoption before `reacquire` for Effect Controls buttons too. T6 covers Create (`kParamExport`) and Reset (`kParamReset`), but in `MotionAlign2AE.cpp:3851-3865` (`kParamAnalyze`), `analyseNow` runs *before* `exportRetime`. Inside `analyseNow`, `setPairedRetimerEnabled` (:2463) and `directMovie` (:1399-1420) require the Retimer at `re.index - 1`; no task adopts a hand-added Retimer before `analyseNow`.
  4. **Undo group in T6**: In `ExportRetime.inl:73-76`, the `!upd` early return is outside `app.beginUndoGroup(...)`; performing `moveTo` and `enabled` toggles there will not group under one undo step.
- **Correction**:
  - Make adoption direction-aware in both T5 and T6: if `rIdx > maIdx`, `r.moveTo(maIdx)`; else if `rIdx < maIdx - 1`, `r.moveTo(maIdx - 1)`. Always re-fetch **both** MA2 and Retimer via matchName afterwards rather than assuming `idx + 1`.
  - In T5, run adoption **before** `exportedRetimer(l, f)` and before constructing `pair = {ma: f, rt: exported}`.
  - In Wave B (T6 or T7), add a small `adoptPairedRetimer(in, ui)` helper (same `AEGP_ExecuteScript` pattern as `setPairedRetimerEnabled`) called in `MotionAlign2AE.cpp:3855` before `analyseNow` so Effect Controls "Analyse" matches D1.
  - In T6, move the adoption `moveTo` and `!upd` enable/disable inside `app.beginUndoGroup(...)` / `try ... finally { app.endUndoGroup(); }`.

### 5. T3 & T5 (`bridge.jsx`): Tab-switching rule locks the user out of adding a second effect; `state.layer` is wiped before comparison; stale `state.retimer`/`state.interp` after native jobs; stale `"Read settings"` messages

- **Location**: Plan T3 (lines 135–150), T5 Actions 1, 5 (lines 175, 179); `after_effects/cep/bridge.jsx:189, 206, 250-253, 263, 270, 285, 289, 302`, `after_effects/cep/panel.js:199, 322-325`.
- **Problem**:
  1. **Tab lockout**: T3 keeps the requested tab only "if its effect exists and the layer did not change since the last reply, otherwise use the first present". On a layer that has Motion Align 2 (tab 0), clicking tab 1 (Frame Repair) or tab 2 (RIFE Retimer) to click "Add / Connect" calls `selectTab(tab); invoke("inspect")` (`panel.js:324`). Because that tab's effect is absent, `bridge.jsx` switches `state.tab` back to `0` and `panel.js:199` snaps the panel back to tab 0 — locking the user out of tabs 1 and 2.
  2. **`state.layer` wiped before check**: `bridge.jsx:285` overwrites `state = {tab: tab, rows: [], stamp: stamp()}` before checking `state.layer === l.id`; `prevLayer` must be captured before `state` is reset.
  3. **Stale `state.retimer`/`state.interp` after native jobs**: `bridge.jsx:finish()` (:250-253) only calls `settings(l, fx)` for jobs 2, 9, 10 (and nothing for job 11), then sets `state.stamp = stamp()` (:263) so the 1.5 s poll will not re-run `inspect`. After Analyse auto-creates a Retimer (job 2), Render timing updates it (job 9), or Reset runs (job 11), `state.retimer` and `state.interp` remain stale, so `#retimerUses` does not appear/update and T10b's Retimer status timer never starts. Also T5 Action 1's phrase "Return after `settings()` and a re-read" is ambiguous and could be misread as queueing native action 1/8.
  4. **Stale error text**: `bridge.jsx:189, 206, 270, 289, 302` still tell the user to click the deleted "Read settings" button.
- **Correction**:
  - Save `var prevLayer = state.layer;` before resetting `state` at `bridge.jsx:285`. Auto-jump to the first present effect's tab only when the layer changed (`prevLayer !== l.id`) and the requested tab's effect is absent; when `prevLayer === l.id`, keep the requested tab (showing `"Click Add / Connect to apply <effect>."` if absent).
  - Add a helper `syncRetimer(l)` (updating `state.present`, `state.retimer`, `state.interp`, guarding `r.numProperties >= 8`) called from `inspect`, `engine`, `interp`, and `finish()` for jobs 2, 3, 9, and 11. In T5 Action 1, state explicitly: call `settings(l, f)` and `syncRetimer(l)` (no native `queue`).
  - Update the `"Read settings"` strings at `bridge.jsx:189, 206, 270, 289, 302` (e.g., `"Select a footage layer."`, `"Selection changed. Try again."`).

### 6. T4 (`panel.js`, `index.html`): Auto-apply immediately errors on `Custom Mask`; missing `invoke()` input packing for `"engine"`/`"interp"`, missing replacement guard for deleted `:276`, VRAM warning clobbered, and uncancelled debounce timer

- **Location**: Plan T4 (lines 152–167); `after_effects/cep/panel.js:211-212, 232-239, 262-287, 327-335`, `after_effects/cep/bridge.jsx:140-141, 345`.
- **Problem**:
  1. **Immediate error on Custom Mask**: Selecting `Custom Mask` (6) in `#analysis` reveals `#maskRow` with `#maskLayer` at `0` (`"Choose a mask layer"`). 400 ms later, T4's auto-apply calls `invoke("apply")` -> `bridge.jsx:141` `maskIndex(l)` throws `"Choose a mask layer in this comp."` before the user can pick a mask layer.
  2. **Missing input packing and DOM population**: `panel.js:269-287` does not populate `input.engine` for action `"engine"` or `input.value` for action `"interp"`. T4 also omits adding `#interp`'s three `<option>` elements in `index.html` and syncing `#interp` in `render()` (`panel.js:211-212`).
  3. **Deleted guard at `:276`**: Removing `"Read settings before choosing an Analysis mode."` without specifying the replacement guard lets `mode = 0` be sent if `#analysis` is empty.
  4. **VRAM warning overwritten**: `render(data, "engine")` (:232) overwrites the `WARN` text written in `#engine`'s `onchange` (:332) because `:236` only restores `WARN` for `inspect`/`read`.
  5. **Debounce timer race**: If a user edits a field and clicks `Analyse`, `Render timing`, or a tab within 400 ms, a pending `apply` timeout can fire later unless cancelled when `invoke()` starts.
- **Correction**:
  - Skip auto-apply when `tab === 0 && Number($("analysis").value) === 6 && Number($("maskLayer").value) === 0` (show `"Choose a mask layer."` until a mask layer is picked).
  - In `invoke()` (`panel.js:269-287`), add `if (action === "engine") input.engine = number("engine");` and `if (action === "interp") input.value = number("interp");`, replace line 276's message with `"Select a layer with Motion Align 2 first."`, and clear any pending auto-apply timeout whenever `invoke()` runs (or tab changes).
  - Define `<select id="interp">` (`1: RIFE`, `2: GIMM-VFI`, `3: BiM-VFI`) in `index.html` (tab 2) and assign `$("interp").value = data.interp` in `render()`.
  - In `render()` for `action === "engine"`, keep the `WARN` message if `!data.error && !data.notice && engineRed(engineName())`.

### 7. D2 / T7 / T5 (User requirement gap — Frame Repair): Scoping out Frame Repair Effect Controls engine edits rests on a false premise ("no plumbing") and leaves plugin-to-Retimer sync inconsistent; `exportRepairs` violates D1/D2

- **Location**: Plan D2 (line 67), Overall DONE (line 310), T5/T7; `after_effects_fr/FrameRepairAE.cpp:132, 1261, 1276, 2366, 2471-2499, 2573`, `after_effects/cep/bridge.jsx:437-440`.
- **Problem**:
  1. D2 excludes Frame Repair Effect Controls engine edits stating "no plumbing in `FrameRepairAE.cpp`". In fact, `FrameRepairAE.cpp` already includes `PanelHost.inl` (:132), calls `dock::buttonOwner(in, ae::kEffectName, ae::kParamEngine)` (:1276), uses `storage::script` (:1261, :2573), and has `userChangedParam` (:2471).
  2. While T8 updates the panel on Frame Repair ECW edits, scoping out Frame Repair ECW -> Retimer sync leaves the user's requirement (*"If I change the engine in the plugin nothing happens"* and *"If I change something manually on the plugin … update the panel"*) inconsistent: tab 1 panel Engine updates the Retimer (T5) and MA2 ECW Engine updates the Retimer (T7), but Frame Repair ECW Engine updates the panel to e.g. `GIMM-VFI` while leaving the Retimer on `RIFE` (and `#retimerUses` disagreeing right below it).
  3. In `bridge.jsx:437-440`, `exportRepairs` (Frame Repair's "Create RIFE Retimer") unconditionally calls `fx.addProperty(rt)` (creating a duplicate Retimer, violating D1) and writes `eng===4?2:(eng===5?3:1)` (overwriting `r(8)` to `1` for FFmpeg/RIFE CPU, violating D2 / decision 3).
- **Correction**:
  - In T7 (Wave B), also add `PF_ParamFlag_SUPERVISE` to `kIdEngine` (`FrameRepairAE.cpp:2366`) and a `kParamEngine` branch in `FrameRepairAE.cpp:2471` using the existing `dock::buttonOwner` + `storage::script` to update `r(8)` when a single Retimer exists and the engine maps to `1|2|3` (`3->1, 4->2, 5->3`).
  - In T5 (`bridge.jsx:437-440`), update `exportRepairs` to reuse an existing Retimer if present (`effect(l, rt, true)` + adopt above Frame Repair) and write `r(8)` via `interpolatorFor(1, eng)` only when non-zero.

### 8. T10a & T10b (Retimer progress): Missing `at` in `RetimeData`, MFR write race on `retimer-status.txt`, and `#monitor` / `locked` / `#cancel` clobbering in `panel.js`

- **Location**: Plan D5 (lines 80–83), T10a (lines 244–256), T10b (lines 258–268); `after_effects_fr/RetimeAE.inl:7-12, 123, 221-224, 280`, `framerepair/Rife.cpp:1089`, `after_effects/cep/panel.js:251-255, 294-314, 338-342`, `after_effects/cep/index.html:46`, `after_effects/cep/bridge.jsx:75-78`.
- **Problem**:
  1. `RetimeData` (`RT:7-12`) does not store `at` (the Source frame); `retimePre` only formats it into `data->info` (`RT:123`), so `retimeRender` cannot pass it to `retimeStatus`.
  2. `RetimeAE.inl:280` sets `PF_OutFlag2_SUPPORTS_THREADED_RENDERING`, and `RifeSession::retimePreview` serializes internally (`Rife.cpp:1089`). Multiple MFR threads can enter `retimeRender` concurrently; unsynchronized `retimer-status.txt` writes race on Windows (`std::ios::trunc`) and allow a finishing thread to write `idle` while a second thread is still computing. Also an abnormal AE exit leaves `busy` on disk until the next render.
  3. In T10b (`panel.js`), the 400 ms timer is not gated on `!locked`, so it clobbers `#monitor` and `#status` during Analyse / Render timing (violating T10b's own FAIL condition). Furthermore, `#monitor` (`index.html:46`) contains `#percent` and `#cancel`; showing `#monitor` without hiding them leaves a stale percentage and an active Cancel button that triggers an error (`panel.js:338-341`). On `busy -> idle`, T10b omits hiding `$("monitor").hidden = true`, and saving the prior status text on every `busy` tick (instead of only on the `idle -> busy` edge) would permanently save `"Interpolating..."`. Finally, `bridge.jsx:snapshot()` must guard `$.getenv("LOCALAPPDATA")` (as lines 75–78 already do), and `panel.js` must ignore `readFile` errors/torn empty reads.
- **Correction**:
  - **T10a**: Add `double at = 0;` to `RetimeData` (assigned in `retimePre`). Protect `retimeStatus` with a `static std::mutex` and active-render counter (write `busy <engine> <frame>` on enter; write `idle` on RAII exit only when active count reaches 0), and write `idle` once in `PF_Cmd_GLOBAL_SETUP`.
  - **T10b**: Guard `local ? local + "\\ShiftloomPlugins\\logs\\retimer-status.txt" : ""` in `bridge.jsx:snapshot()`. In `panel.js`, gate the 400 ms poll on `!document.hidden && state.retimer && !locked`; ignore `result.err` / unparseable content; save prior status text and error class only on the `idle -> busy` transition; while `busy`, show `#monitor`, hide `#cancel` and `#percent`, remove `<progress>`'s `value` attribute, and display `"Interpolating frame N · <engine>"`; on `busy -> idle` (and inside `progress(n)` when a job starts), restore `#cancel`/`#percent`, hide `#monitor`, and restore the saved status text/error class.

### 9. Inaccurate `RetimeAE.inl` line numbers across D2, D5, T9, and T10a

- **Location**: Plan D2 (line 57), D5 (line 82), T9 (line 233), T10a (line 247); `after_effects_fr/RetimeAE.inl`.
- **Problem**: Four `RT` line references are off by 5–160 lines:
  - D2:57 cites Retimer Interpolator as `RT:68-74` (actually `RT:72-80`).
  - D5:82 cites `PF_Cmd_SMART_RENDER` as `RT:127` (actually `RT:286`; `retimeRender` is `RT:192-254`).
  - D5:82 and T10a:247 cite `fr::RifeSession::retimePreview` as `RT:~163` / `RT:~163-168` (actually `RT:221-224`).
  - T9:233 cites `req.rect = {0,0,in->width,in->height}` as `RT:~150` (actually `RT:143`).
- **Correction**: Update the four citations to `RT:72-80`, `RT:286` (`retimeRender` `RT:192-254`), `RT:221-224`, and `RT:143`.

### 10. PLAN APPROVAL GATE & `AGENTS.md` compliance gaps (T1 role, missing task fields, broken "Block A" label, hardcoded model trailer)

- **Location**: Plan line 104, T1 (lines 110–120), T2 (lines 122–131), T7–T13 (lines 216–306); `/home/npittas/.t3/projects/shiftloom/AGENTS.md` ("Binding PLAN APPROVAL GATE", "Binding testing-agent rules", "Team assignments").
- **Problem**:
  1. **Role violation in T1**: T1 assigns `Owner: Researcher` to drive live After Effects on Kamino-3 via `windows-mcp` and `aftereffectsmcp`, whereas `AGENTS.md` Team assignments states `Researcher` does **"never app testing"**. Also T1 references `Block A UI procedures from T13`, but T13 never labels a `Block A`.
  2. **Missing required PLAN APPROVAL GATE fields**:
     - `Actions` in T1, T2, and T8 are prose paragraphs instead of `- [ ]` checklists; T11 and T12 omit `Actions` checklists altogether.
     - `Inputs` is missing on T2, T10b, T11, T12, and T13; `Purpose` is missing on T12 and T13; `Scope` is missing on T13; `Evidence` deliverable path is missing on T12.
     - `Verification and owner`: T1 names "the orchestrator" as verifier (`AGENTS.md`: root coordinates only and owns no technical gates); T7, T8, T9, T10a, T10b list only check IDs (`V6`, `V8`, etc.) without naming the verification owner (worker, integrator, or independent reviewer); T11, T12, and T13 omit the field entirely.
     - Gate sequence mismatch: Step 4 calls T11 `Build gate`, while T11 labels itself `(gate: verification / integration)` and allows T12 to run in parallel with T11 without stating the rebuild rule if T12 finds issues in rounds 1–2.
  3. **Hardcoded model in commit trailer**: Line 104 requires `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>` in every brief, conflicting with `AGENTS.md` ("Route work by role, not by a fixed model") and misattributing commits made by other models.
- **Correction**:
  - Change T1's owner from `Researcher` to `Tester (low-cost model)` (non-Researcher in-app fact-checker), label T13's inline UI procedures explicitly as `Block A`, and ensure both T1 and T13 briefs paste `Block A` verbatim inside their prompts.
  - Add the missing PLAN APPROVAL GATE fields across T1, T2, and T7–T13: `- [ ]` action checklists on T1, T2, T8, T11, T12, T13; `Inputs` on T2, T10b, T11–T13; `Purpose`/`Scope`/`Evidence` on T11–T13 (e.g., T12 deliverable `docs/notes/ae-panel-controller-final-review.md`); and an explicit non-root verification owner (worker, integrator, or independent reviewer) on every task T1–T13.
  - Align T11's gate label with Execution step 4 and state the T11/T12 order cleanly (run T12 source review before T11 or state that T11 rebuilds once after T12 fixes, still one build at a time).
  - Remove the hardcoded `Claude Opus 5.5` trailer from line 104.
