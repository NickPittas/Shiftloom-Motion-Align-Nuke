# Plan r1 Review: Motion Align 2 auto RIFE keys, Reset to analysis, collapsed Pairs group, no twirl (AE + Nuke)

Reviewed against `build/council-nuke/ma2-rife-keys-ui-spec.md`, the repository at `/home/npittas/.t3/projects/shiftloom/build/ma-github-distribution-9b8b944d` (HEAD `e6997376`), and `AGENTS.md` (PLAN APPROVAL GATE, workflow, build, and testing-agent rules). This is the single plan review allowed for this scope.

## Verdict: **REVISE BEFORE USER APPROVAL**

The plan covers all six spec items without adding out-of-spec features, preserves the timing key in the dock finish message only, avoids tests/fixtures/old-project migration, and reuses `exportRetime` and Nuke's `create_retimer` math. However, it has **five critical technical bugs** that will fail on the primary workflow (AE re-Analyse after auto-add, `ExportRetime.inl` update branch, `T4` error handling / trigger condition, Frame Repair exposure in `T10`/`T11`, and Nuke default `"Source"` output range in `T8`), **three high-severity plan/prerequisite defects** (`P2` impossible header citation + `T2` nested indexing, `P3` swapped FAIL dependencies + missing `BeginClosedGroup` check, `T6` bundled debug+impl task), **a testing-agent rule gap for Linux Nuke verification**, and **PLAN APPROVAL GATE field/order gaps**.

---

## Numbered Findings

### 1. [CRITICAL] AE re-Analyse breaks after auto-add in every analysis mode
- **Plan section:** `Consequences` A1 (line 11), `T3` (line 65), `T4` (line 66), `V4` (line 92).
- **Problem:** Auto-add places an enabled `Shiftloom RIFE Retimer` directly above `Shiftloom Motion Align 2` (`ExportRetime.inl:74-75`). On any second Analyse on that layer (the core re-Analyse flow checked in V4, or after adding a manual match / changing Analysis mode):
  1. In Face/Lips Follow RIFE/FFmpeg mode (`direct == true`), `directMovie()` checks `effectCount != 1` and immediately refuses because two effects are now on the layer.
  2. In all other modes, `AeFrameReader::read()` (and `publishReader`) captures Source with `AEGP_NewFromUpstreamOfEffect(g_pluginId, effect_, &options)`, which renders *through* the enabled `Shiftloom RIFE Retimer` directly above Motion Align 2 — analysing already-retimed frames instead of the original Source.
  3. Minor cross-reference typo: A1 says "checked in V1", whereas re-Analyse is checked in V4.
- **Evidence:**
  - `after_effects_ma2/ExportRetime.inl:74-75` (`r.moveTo(idx); ... fx(idx+1).enabled=false;`)
  - `after_effects_ma2/MotionAlign2AE.cpp:1361-1363` (`if (count!=1 || perFrame!=1 || maskCount!=0 || effectCount!=1) refuse("Follow RIFE needs one movie on Source with no masks or other effects.");`, called via `resolveRole` at `:2362` and `refreshRoles` at `:3016`)
  - `after_effects_ma2/MotionAlign2AE.cpp:1951-1953` (`AEGP_NewFromUpstreamOfEffect(g_pluginId, effect_, &options)`) and `:2984` (`publishReader`)
  - `after_effects_ma2/MotionAlign2AE.cpp:2357` (`AEGP_GetCurrentTimestamp(&capturedAt)`) and `:3100-3103` (timestamp check during publication)
- **Exact correction:**
  - In `T4` (or a bounded prerequisite/step between `T3` and `T4`), update `analyseNow` so that *before* `AEGP_GetCurrentTimestamp(&capturedAt)` (`MotionAlign2AE.cpp:2357`), if `re.index > 0` and the effect directly above Motion Align 2 is an enabled `"Shiftloom RIFE Retimer"`, it is temporarily disabled for the duration of `analyseNow`, with a RAII guard that re-enables it if `analyseNow` throws/cancels (on success, `exportRetime(..., true)` re-enables it).
  - Update `directMovie()` (`MotionAlign2AE.cpp:1361-1363`) to allow a disabled `"Shiftloom RIFE Retimer"` directly above Motion Align 2 (so `effectCount == 2` is accepted only for that paired, disabled Retimer).
  - In `T3`'s update branch, explicitly set `r.enabled = true` so updating or resetting re-enables the Retimer.
  - Fix A1 line 11: `checked in V1` -> `checked in V4`.

### 2. [CRITICAL] `T3` ExtendScript update branch has two bugs (`fx(0)` when `idx === 1`, wrong bypass index `idx+1`) and a contradictory file scope
- **Plan section:** `T3` (line 65).
- **Problem:**
  1. `ADBE Effect Parade` is 1-based in ExtendScript. When Motion Align 2 is the first effect (`idx === 1`), accessing `fx(idx - 1)` evaluates `fx(0)` and throws an error (compare `bridge.jsx:142` which guards `f.propertyIndex < 2`).
  2. `ExportRetime.inl:74-75` disables `fx(idx + 1)` only because `r.moveTo(idx)` just shifted Motion Align 2 down from `idx` to `idx + 1`. In the update branch there is no `addProperty`/`moveTo`, so Motion Align 2 stays at `fx(idx)`. Applying "the same bypass" (`fx(idx + 1).enabled = false`) either throws out-of-range or disables an unrelated effect below Motion Align 2 while leaving Motion Align 2 enabled.
  3. `T3` states `Scope: after_effects_ma2/ExportRetime.inl only`, yet also requires editing the two existing callers (`MotionAlign2AE.cpp:3649-3656` and `PanelAction.inl:129-132`).
- **Evidence:**
  - `after_effects_ma2/ExportRetime.inl:59,65,74-75` (`idx = re.index + 1`, `r.moveTo(idx); added=idx; fx(idx+1).enabled=false;`)
  - `after_effects/cep/host/bridge.jsx:142` (`if(f.enabled||f.propertyIndex<2)return null;`)
  - `after_effects_ma2/MotionAlign2AE.cpp:3649-3656` and `after_effects_ma2/PanelAction.inl:129-132` (existing callers of `exportRetime`)
- **Exact correction:**
  - In `T3`'s ExtendScript update branch: guard with `idx > 1 && fx(idx - 1).matchName === name`; set `r.enabled = true` and `fx(idx).enabled = false` (not `fx(idx + 1)`).
  - Change `T3` scope from `ExportRetime.inl only` to `after_effects_ma2/ExportRetime.inl`, `after_effects_ma2/MotionAlign2AE.cpp:3649-3656`, and `after_effects_ma2/PanelAction.inl:129-132`.

### 3. [CRITICAL] `T4` error handling and dock trigger condition break both AE Analyse paths
- **Plan section:** `T4` (line 66).
- **Problem:**
  1. **Effect button path:** `analyseNow` sits inside `try { ... } catch (const Refusal& r) { setStatus(params, ma2::kStRefused); ... }`. Calling `exportRetime` inside that `try` block causes any Retimer `refuse(...)` to overwrite `Status` with `kStRefused`, contradicting "the analysis result stays saved."
  2. **Dock path error handling:** `panelAction` has no `PF_OutData*` (`setMessage`), and letting `exportRetime`'s `refuse(...)` throw out of `panelAction` is caught by `dock::dispatch`, which leaves `job->completed = false`, sets `job->error`, and skips both `$.global.shiftloomDock.mapping(...)` and `$.global.shiftloomDock.summary(...)` — hiding the solved mapping and timing key.
  3. **Dock path condition and stale effect handle:** Gating on `analysed` (`!outcome.timingKey.empty() && job.action == 2`) skips auto-add on any successful analysis whose `timingKey` is empty (v1 record). Also, calling `exportRetime` before `auto text = stateTextForDraw(in);` at `PanelAction.inl:228` reads `active->effect` *after* `AEGP_ExecuteScript` has moved Motion Align 2 down in the effect parade.
- **Evidence:**
  - `after_effects_ma2/MotionAlign2AE.cpp:3664-3693` (`try { analyseNow(...); setStatus(...); } catch (const Refusal&) { setStatus(params, ma2::kStRefused); }`)
  - `after_effects_ma2/PanelAction.inl:118` (`PF_Err panelAction(PF_InData* in, void* extra)` — no `out_data`), `:206-215` (`analysed = !outcome.timingKey.empty() && job.action == 2`, `shiftloomDock.notice`), `:228-270` (`stateTextForDraw(in)`, `mapping`, `summary`)
  - `after_effects/PanelHost.inl:100-109` (`dock::dispatch` catch sets `job->error` and skips `job->completed = true`)
- **Exact correction:**
  - **Effect button path:** after `setStatus(params, ...)`, call `exportRetime(in, ui, text, true)` inside its own nested `try { ... } catch (const std::exception& e) { setMessage(out, ...); }` so `Status` stays `kStAnalysed`/`kStUncertain`.
  - **Dock path:** trigger whenever `job.action == 2` and `analyseNow` returned without throwing/cancelling (do not gate on `!outcome.timingKey.empty()`); read `auto text = stateTextForDraw(in);` once *before* calling `exportRetime(in, ui, text, true)` and reuse `text` for the `mapping` serialization at `:235-266`; wrap `exportRetime` in its own `try { ... } catch (const std::exception& e)` that surfaces the failure via `$.global.shiftloomDock.notice(...)` while still emitting `mapping()` and `summary()`.

### 4. [CRITICAL] `T10` (Nuke) and `T11` (AE dock) expose "Reset to analysis" on Frame Repair, where it crashes/errors
- **Plan section:** `T10` (line 77), `T11` (line 69).
- **Problem:**
  1. **Nuke `T10`:** `native.py:215-216` adds Create RIFE Retimer under `if node.knob("generate") or node.knob("follow_performance"):`, which is shared by Frame Repair (`generate`) and Motion Align (`follow_performance`). Adding "Reset to analysis" beside it without checking `self.motion` shows the button on Frame Repair nodes, where `place_retimer(self.node, True)` fails because Frame Repair has no `shiftloomReadMapping`/`shiftloomRows`/`shiftloomRange`.
  2. **AE `T11`:** `index.html:43` gives Create RIFE Retimer `data-tabs="01"` (Motion Align AND Frame Repair). Giving Reset to analysis "same tabs as Create" displays it on tab 1 (Frame Repair), where `bridge.jsx:166-168` throws `"Invalid Shiftloom action 11 for Shiftloom Frame Repair."`. In addition:
     - `panel.js` needs no edit (`panel.js:214` dispatches every `[data-action]` generically; `"export"` is not listed in `panel.js`).
     - Treating `job.id === 11` identically to `job.id === 3` at `bridge.jsx:245` displays `"Retimer created"` instead of a reset message.
     - There is no `ShiftloomAction` 1..10 range comment in `Panel.h` or `Panel.cpp` (only `Panel.cpp:55-61` and `Panel.h:13`).
- **Evidence:**
  - `nuke/Shiftloom/native.py:215-216` (`if node.knob("generate") or node.knob("follow_performance"):`)
  - `after_effects/cep/index.html:43` (`<button data-tabs="01" data-action="export">Create RIFE Retimer</button>`)
  - `after_effects/cep/host/bridge.jsx:166-168` (`expected` check), `:243-245` (`job.id===3?"Retimer created":"Ready"`), `:339` (`if(tab===0)queue(l,f,3);else exportRepairs(l);`)
  - `after_effects/cep/panel.js:152-214` (generic `data-action` dispatch; no `export` entry)
  - `after_effects/Panel.h:13-17` and `after_effects/Panel.cpp:55-62`
- **Exact correction:**
  - `T10`: guard the Reset button with `if self.motion and node.knob("follow_performance"):` (Motion Align only).
  - `T11`: set `data-tabs="0"` on the Reset button in `index.html:43`; guard `action === "resetKeys" && tab === 0` in `bridge.jsx:339`; set the finish message at `bridge.jsx:245` for `job.id === 11` to `"Retimer reset to analysis"` (keeping `"Retimer created"` for `3`); remove `panel.js` from `T11` scope; remove the reference to a nonexistent `ShiftloomAction` range comment and cite `after_effects/Panel.cpp:61` only.

### 5. [CRITICAL] `T8` (Nuke) drops `source_range` required for the default `"Source"` output range and leaves Undo/Group/tagging inconsistent
- **Plan section:** `T8` (line 75).
- **Problem:**
  1. `ShiftloomMotionAlign`'s `shiftloomRange` defaults to `"Source"` (`nuke/Plugin.cpp:426`). `Dock.output_range()` returns `self.source` (the `(start, end)` parsed from the `@ start end view` header in `shiftloomRows`), not `min/max(mapping)`. `T8`'s `motion_mapping(node)` returns only `{frame: source}` and `retimer_times(node, mapping)` does not take `source_range`, so it cannot reproduce `create_retimer`'s output whenever Source and Target ranges differ (directly violating `T8`'s FAIL condition).
  2. `Dock.create_retimer` is `native.py:258-313`, not `:258-327` (`:315-327` are `choose_analysis` and `sync_analysis`).
  3. Leaving `nuke.Undo` and the parent-Group context (`with group:`) on `Dock.create_retimer` leaves `T9` (auto-add) and `T10` (Reset) without Group-scoped creation or an atomic Undo step.
  4. Tagging *every* Retimer created by `place_retimer` (including manual `Create RIFE Retimer`, `update=False`) with `shiftloomOwner` creates multiple identically tagged Retimers as soon as the user presses Create RIFE Retimer (which V5 tests), making subsequent Analyze/Reset updates ambiguous. Also, the update path should explicitly use `curve.clearAnimated(); curve.setAnimated()` and re-apply `mode = 1`, `first`, `last`, `useRange = True`, and `setInput(0, source)`.
- **Evidence:**
  - `nuke/Plugin.cpp:426-427` (`ranges[] = {"Source", "Target", "User Defined", nullptr};`)
  - `nuke/Shiftloom/native.py:258-313` (`create_retimer`, Group context `:280`, Undo `:281-313`), `:398-404` (`output_range` using `self.source`), `:415-425` (`@ start end view` parsing)
- **Exact correction:**
  - Change `motion_mapping(node, active_view=1)` to return `(mapping, source_range)` and `retimer_times(node, mapping, source_range)` to use `source_range` when `shiftloomRange == "Source"`.
  - Move the parent-Group `with` block and `nuke.Undo.begin/end/cancel` inside `place_retimer(node, update)` (with distinct undo labels for create vs update/reset), and have `Dock.create_retimer` call `place_retimer(owner, False)` then `showControlPanel()`.
  - Tag `shiftloomOwner` only when `update=True` (or only when no tagged `ShiftloomRetime` already exists for `owner` in that group), so manual Create produces independent copies without creating duplicate tags.
  - On update, explicitly call `node.setInput(0, source)`, `node["mode"].setValue(1)`, `first/last/useRange`, and `curve.clearAnimated(); curve.setAnimated()` before `setValueAt`.
  - Fix citation `:258-327` -> `:258-313`.

### 6. [HIGH] `P2` cannot answer ExtendScript topic-group indexing from AE C++ SDK headers, and `T2` hard-codes likely-wrong nested indexing
- **Plan section:** `AE parameter layout` (line 49), `P2` (line 54), `T2` (line 64), `Facts` (line 24).
- **Problem:**
  1. `P2` restricts the Researcher to reading AE C++ SDK headers under `SHIFTLOOM_AE_HEADERS_DIR` ("no other searching") and requires header citations for question (3): "how ExtendScript indexes children of an effect topic group." AE C++ SDK headers do not define ExtendScript `PropertyGroup` indexing, making `P2`'s DONE condition unachievable.
  2. Line 49 and `T2` hard-code nested indexing `f(20)(3k+1..3)` and set `FAIL: P2 answer (3) contradicts the addressing used: stop`. In AE ExtendScript, effect topic-group parameters are normally flat properties on the effect (`f(21)..f(44)`), not nested child properties under `f(20)` — so `T2` is set up to hit its own FAIL condition and halt.
  3. Line-number errors in `bridge.jsx` citations: `settings()` is `:75-100` (not `:75-103`), `f(42)`..`f(40)` are `:89-99` (not `:91-101`), and `apply()` is `:132-138` (not `:119-125`; `:123` is a comment listing `(7, 8, 34, 35, 39-42)` that should also be updated).
- **Evidence:**
  - `after_effects/cep/host/bridge.jsx:75-100` (`settings`), `:123` (param index comment), `:132-138` (`apply`), `:404-414` (`pin`)
  - `cmake/AfterEffectsMotionAlign2.cmake:38` (`SHIFTLOOM_AE_HEADERS_DIR` points to C++ `Examples/Headers`)
- **Exact correction:**
  - Restrict `P2` to the two C++ SDK header questions (1) and (2), and answer (3) (ExtendScript indexing of an effect topic group) either via a read-only `aftereffectsmcp` check in `P1` on any built-in AE effect that has a topic group, or from the AE Scripting Guide.
  - Have `T2` use the addressing form confirmed by that prerequisite (flat `f(21)..f(44)` vs nested `f(20)(...)`) rather than hard-coding `f(20)(3k+1..3)` and failing if flat is confirmed.
  - Fix `bridge.jsx` line citations (`settings()` `:75-100`, `:89-99`, `apply()` `:132-138`) and include updating the stale comment at `bridge.jsx:123`.

### 7. [HIGH] `P3` FAIL condition swaps `T8` and `T9` and omits `BeginClosedGroup` NDK verification; `T9` needs lazy import in `menu.py`
- **Plan section:** `P3` (line 55), `T7b` (line 74), `T9` (line 76).
- **Problem:**
  1. `P3` FAIL says `T8 does not start. T7 and T9 are unaffected.` That is inverted: `T8` has `Inputs: none` and does not depend on `P3`, whereas `T9` (`Inputs: T8 and P3 DONE`) and `T7b` (`Inputs: P3`) depend on `P3`.
  2. `T7b` introduces `BeginClosedGroup(f, "manualMatches", "Manual matches")` / `EndGroup(f)`, which is not used anywhere in `nuke/`, yet `P3` does not verify the exact `BeginClosedGroup`/`EndGroup` overload in `DDImage/Knobs.h` or confirm that `knob("pairs")` stays flat by name.
  3. In `T9`, if the `nuke/menu.py` `addKnobChanged` callback is used, a top-level import of `shiftloom_native.native` pulls in `PySide6` (`native.py:5` -> `widgets.py:5-8`), which can fail in headless Nuke (`nuke -t`).
- **Evidence:**
  - `nuke/Plugin.cpp:440-448` (no existing `BeginClosedGroup` in `nuke/`)
  - `nuke/menu.py:1-27` (currently imports only `nuke`)
  - `nuke/Storage.h:13` (lazy `from shiftloom_native import native` inside callback)
  - `nuke/Shiftloom/native.py:5` and `nuke/Shiftloom/widgets.py:5-8` (`PySide6` imports)
- **Exact correction:**
  - Fix `P3` FAIL to: `T9 (and T7b if build route is unconfirmed) do not start; T7, T8 and T10 are unaffected.`
  - Add item (3) to `P3`: verify exact `BeginClosedGroup` / `EndGroup` signature in `DDImage/Knobs.h` and confirm `knob("pairs")` keeps its flat name.
  - In `T9`, require lazy import (`from shiftloom_native import native`) inside the callback.

### 8. [HIGH] `T6` bundles debug and implementation under one task checkbox, and `T6a` misses `handleEvent` (`MotionAlign2AE.cpp:1238`)
- **Plan section:** `P1` (line 53), `T6` (line 68).
- **Problem:**
  1. `T6` puts two distinct gates and two separate roles (`T6a` debug by Reviewer, `T6b` implementation by Implementer) under one `- [ ] T6` checklist item, violating `PLAN APPROVAL GATE` ("Each task is a checkable item (`- [ ] T<n>: ...`) with bounded scope... Only the verification owner named in that task may check it off").
  2. `T6a`'s candidate call list omits `handleEvent()` (`MotionAlign2AE.cpp:1238`), which calls `refreshAnalysisVisibility(in, drawn)` on every `PF_Event_DRAW`, and cites `bridge.jsx:119-125` instead of `:132-138` for `apply()`.
  3. `P1`'s Next gate cites nonexistent `P3-AE diagnosis (T-twirl input)` instead of `T6a`, and asks the Tester to map observations to "which AE operations ran (from the code list below)" even though code diagnosis is `T6a` (Reviewer/Debugger), not the Tester.
- **Evidence:**
  - `after_effects_ma2/MotionAlign2AE.cpp:1238` (`refreshAnalysisVisibility(in, drawn);`)
  - `after_effects/cep/host/bridge.jsx:132-138` (`apply(l, f)`)
  - `AGENTS.md` `Binding PLAN APPROVAL GATE` (per-task checklist and single verification owner)
- **Exact correction:**
  - Split `T6` into two separate `- [ ]` tasks (`- [ ] **T6a: ...**` with Gate: debug, Owner: Reviewer; `- [ ] **T6b: ...**` with Gate: implementation, Owner: Implementer small), each with all 10 gate fields.
  - Add `MotionAlign2AE.cpp:1238` (`handleEvent`) to `T6a`'s candidate list and fix `bridge.jsx:132-138`.
  - Fix `P1`'s Next gate to `T6a` and restrict `P1`'s deliverable to UI observations and screenshot paths only.

### 9. [HIGH] Mandatory tester brief block only covers Windows (`windows-mcp`), omitting Linux Nuke UI procedures for `V5`/`V6`
- **Plan section:** `Verification` (lines 79-87, 93-94).
- **Problem:** Item 4 of the Mandatory tester brief block (line 85) instructs the tester to use `windows-mcp` and `aftereffectsmcp` (Kamino-3 Windows). `V5` and `V6` run on the Linux Nuke 17.1 host (`AGENTS.md` `Interactive verification` requires Agent Desktop and `agent-desktop-accessibility.service` on Linux). Giving Windows-only mouse-click instructions to a Linux Nuke tester violates `Binding testing-agent rules` #1/#3.
- **Evidence:**
  - `AGENTS.md` `Binding testing-agent rules` #1, #3, #5 and `Interactive verification`
  - Plan lines 85, 93-94
- **Exact correction:** Add explicit Linux / Agent Desktop mouse-click, dialog, and quit steps (or split the Mandatory tester brief block into a Kamino-3 Windows AE block for `P1`/`V1–V4` and a Linux Nuke block for `V5–V6`, matching the host confirmed by `P3`).

### 10. [MEDIUM] `PLAN APPROVAL GATE` field/order gaps, unnecessary AE build target, and minor factual inaccuracies
- **Plan section:** `Bounded prerequisite tasks` (lines 51-55), `Implementation tasks` (lines 59-77), `Verification` (lines 89-94), `Execution order and gates` (lines 96-103).
- **Problem:**
  1. **Missing required `PLAN APPROVAL GATE` fields:**
     - `P1`: missing `Inputs`, `Concrete actions` checklist, `Verification` + owner.
     - `P2`, `P3`: missing `Purpose/expected behavior`, `Inputs`, `Concrete actions` checklist, `Verification` + owner, `Next gate`.
     - `T6a`, `T6b`: missing `Inputs`, `Concrete actions` checklist, `Verification` + owner, `Deliverable` (`T6b`).
     - `T7`, `T8`, `T10`: missing `Concrete actions` checklist, `Deliverable`, and (`T10`) `Verification` + owner.
     - `T7b`: missing `Concrete actions` checklist, `Verification` + owner, `Deliverable` (commit + build log), `Next gate` (`V5`).
     - `T9`: missing `Concrete actions` checklist, `Verification` + owner, `Deliverable`.
     - `T11`: missing `Concrete actions` checklist, `Deliverable` (commit + build log), `Next gate` (`V3`).
     - `V1–V6`: missing explicit `Gate` label (`verification`), `Inputs`, `Deliverable` (report file + screenshot paths), `Verification owner`, and `Next gate` (`V2–V6`).
  2. **Gate order:** `Execution order and gates` places Verification (`V1–V6`, Step 4, labeled `[verification/integration]`) *before* Independent Final Review (Step 5), inverting `AGENTS.md`'s `(c) implementation -> (d) independent final review -> (e) verification and integration`. Any code fix after Step 5 would invalidate Step 4's verification unless re-run.
  3. **Build scope and host process check (line 59):** The AE build target list includes `ShiftloomFrameRepairAE`, which no task edits; `ShiftloomMotionAlign2AE` already depends on `ShiftloomControls` (`cmake/AfterEffectsMotionAlign2.cmake:113`). Also, line 59 cites `pgrep -a 'cargo|rustc|zig|...'` "equivalent check on Kamino-3" without naming the actual Windows build processes (`cmake`, `msbuild`, `cl`, `link`, `ninja`, `PiPLtool`).
  4. **Minor factual/line inaccuracies:**
     - `T5` (line 67): states the existing refusal text from `exportRetime` is `"Analyse first."` — actual text at `after_effects_ma2/ExportRetime.inl:8` is `"Analyze before creating a retimer."`; `T5` deliverable (`commit`) should also include `build log` per line 59.
     - `T1` (line 63): `ptrs[]` assembly is `MotionAlign2AE.cpp:1104-1108` (not `:1103-1109`).
     - `T7` (line 73): `edits` card is `nuke/Shiftloom/native.py:239-252` (`:253-256` are Storage/Clear/stretch/setWidget).
- **Evidence:**
  - `AGENTS.md` `Binding PLAN APPROVAL GATE` (10 required task fields; gate sequence `(a)-(e)`) and `Binding build rules` #1
  - `cmake/AfterEffectsMotionAlign2.cmake:113` (`add_dependencies(ShiftloomMotionAlign2AE ShiftloomControls)`)
  - `after_effects_ma2/ExportRetime.inl:8`, `after_effects_ma2/MotionAlign2AE.cpp:1104-1108`, `nuke/Shiftloom/native.py:239-256`
- **Exact correction:**
  - Add the missing gate fields to every `- [ ]` task (`P1–P3`, `T6a–T11`, `V1–V6`).
  - Reorder Steps 4 and 5 so Independent Final Review of the exact diff runs before final Verification and Integration (or if incremental smoke verification runs earlier, explicitly require final verification on the post-review build before Step 6 Integration).
  - Change the AE build targets on line 59 to `ShiftloomMotionAlign2AE` (and `ShiftloomControls` for `T11`), dropping `ShiftloomFrameRepairAE`, and name the Windows/Kamino-3 build-process check (`cmake`, `msbuild`, `cl`, `link`, `ninja`, `PiPLtool`).
  - Fix the three minor citations (`ExportRetime.inl:8` text + `T5` build log, `MotionAlign2AE.cpp:1104-1108`, `native.py:239-252`).
