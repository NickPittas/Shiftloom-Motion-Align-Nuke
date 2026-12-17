# Plan r2: Motion Align 2 auto RIFE keys, Reset to analysis, Render timing uses edits, collapsed Pairs group, no twirl (AE + Nuke)

**USER APPROVED: revision r2, 2026-12-17 ("approved, go ahead with the plan").**

Planner output, revision r2, 2026-12-17. Spec: `build/council-nuke/ma2-rife-keys-ui-spec.md` (user words, decisions 1-8). Repo: `/home/npittas/.t3/projects/shiftloom/build/ma-github-distribution-9b8b944d`, branch main, HEAD e6997376. Not committed. r1 got its one allowed review (`ma2-rife-keys-ui-plan-r1-review.md`); this r2 applies it and goes to the user for approval with no further review. USER APPROVED is recorded only from the user's explicit approval of this revision.

## Summary for the user (what you will see on screen)

- **After Effects, after Analyse finishes:** a "Shiftloom RIFE Retimer" effect appears on the layer above Motion Align 2 with the analysed keyframes (same as pressing Create RIFE Retimer today). Press Analyse again and the same Retimer is updated, not duplicated. You edit the keyframes on that Retimer.
- **Reset to analysis:** a new button next to Create RIFE Retimer in the Motion Align 2 Effect Controls and in the Shiftloom dock (Motion Align tab). It puts the analysed keyframes back instantly, with no new Analyse. In Nuke it is a button in the dock next to Create RIFE Retimer.
- **Render timing** in the dock uses your edited Retimer keyframes and no longer stops with "RIFE Retimer keys differ from saved timing".
- **Effect Controls layout (AE):** the eight manual match pairs move into one group "Manual matches (Pairs)" at the bottom. It is closed and opens only when you open it. Mask layer / Mask channel and Create RIFE Retimer (and Reset) sit above it.
- **Analyse no longer twirls the effect open in the timeline** (AE).
- **Nuke:** the dock's "Manual matches" section is closed until you click it; in the node properties "Manual matches" is one closed group below Mask channel; Analyze (even with the dock closed) adds or updates the ShiftloomRetime node.
- The 12-hex timing key stays only in the dock finish message, unchanged.
- **Cost you accept:** every Analyse overwrites keyframes you edited on the Retimer (that is what "reset to the original" means). Saved AE projects with the current Motion Align 2 effect must have the effect re-applied (the parameter order changes; no old-project migration, per your rule).

**Remaining open user questions: none.** Q1 and Q2 of r1 are answered by spec items 7 and 8. One item may come back to you as a blocker: if P4 (how Render timing can use the edited keys) finds that it needs an engine change, T12 stops and is reported as BLOCKED rather than guessed.

## Review dispositions (single r1 review, each verified in the code)

| # | Finding | Disposition | Verified evidence and where applied |
|---|---|---|---|
| 1 | AE re-Analyse breaks after auto-add (`directMovie` refuses with 2 effects; Source capture renders through the enabled Retimer, which sits earlier in the stack than Motion Align) | ACCEPTED | `MotionAlign2AE.cpp:1363` `effectCount!=1` refusal; `ExportRetime.inl:74-75` places the Retimer at `idx`, Motion Align at `idx+1`, so the Retimer is upstream. New task T3b (disable-during-Analyse guard, `directMovie` allows a disabled paired Retimer); T3 sets `r.enabled=true`; V4 label typo fixed. |
| 2 | `T3` update branch: `fx(idx-1)` is `fx(0)` when `idx===1`; bypass index `idx+1` wrong without `moveTo`; scope contradicts the callers | ACCEPTED | `ExportRetime.inl:59,65,74-75`; `bridge.jsx:142` guards `propertyIndex<2`. T3 now guards `idx>1`, disables `fx(idx)` in the update branch, and lists the two caller files in scope. |
| 3 | `T4`: Retimer failure overwrites Status via the effect catch; dock path has no `out_data`, a throw skips `mapping`/`summary`; `analysed` depends on `timingKey`; `exportRetime` before `stateTextForDraw` reads a moved effect handle | ACCEPTED | `MotionAlign2AE.cpp:3664-3693` catch sets `kStRefused`; `PanelHost.inl:100-109` a throw leaves `completed=false`, sets `error`; `PanelAction.inl:206-207` `analysed=!timingKey.empty()&&action==2`, `:228` `text=stateTextForDraw(in)`. T4 rewritten: nested try per path, trigger on `action==2` and not cancelled, text read once before. |
| 4 | Reset must be Motion Align only: Nuke Create button is shared with Frame Repair; AE button `data-tabs="01"`; message for id 11; `panel.js` needs no edit; no `ShiftloomAction` comment | ACCEPTED | `native.py:215-216` shared condition; `index.html:43` `data-tabs="01"`; `bridge.jsx:166-168` `expected` check, `:245` message, `:339` export dispatch; `panel.js` dispatches `[data-action]` generically; command limit is `Panel.cpp:61` only. T10 guarded by `self.motion`; T11 `data-tabs="0"`, `tab===0` guard, own message, no `panel.js`, no comment. |
| 5 | Nuke `T8` drops `source_range` (default Output range "Source"), wrong line range, Undo/Group inside the helper, `shiftloomOwner` tags every Create, update must reset curve/mode/input | ACCEPTED | `Plugin.cpp:426` default list starts "Source"; `native.py:398-404` `output_range` uses `self.source` from the `@` header (`:415-419`); `create_retimer` is `:258-313` (Group `:280`, Undo `:281`). T8 returns `(mapping, source_range)`, moves Group/Undo into `place_retimer`, tags only on `update=True` paths, and re-applies input/mode/range/curve on update. |
| 6 | P2 cannot answer ExtendScript group indexing from C++ headers; T2 hard-codes nested `f(20)(...)`; wrong `bridge.jsx` citations | ACCEPTED | `cmake/AfterEffectsMotionAlign2.cmake:38` headers dir is the C++ SDK; `bridge.jsx` `settings()` is `:75-100`, pairs/hold `:85-89`, `apply()` `:132-138`, comment `:123`. P2 limited to C++ questions; new P2b answers ExtendScript indexing by a read-only check; T2 uses P2b's form; citations fixed. |
| 7 | P3 FAIL swaps T8/T9; no `BeginClosedGroup` verification; T9 needs lazy import | ACCEPTED | `nuke/` has no `BeginClosedGroup`/`EndGroup` use; `nuke/Storage.h:13` imports lazily; `native.py` pulls `widgets.py` (PySide6). P3 FAIL fixed, item (3) added, T9 requires the in-callback import. |
| 8 | `T6` bundles debug + implementation; `T6a` list misses `handleEvent`; wrong `apply()` lines; P1 next gate wrong | ACCEPTED | `MotionAlign2AE.cpp:1238` `refreshAnalysisVisibility(in, drawn)` in the draw path (and the call at the end of the draw-options routine); `bridge.jsx:132-138`. Split into T6a and T6b, each with all fields; P1 deliverable is observations only. |
| 9 | Tester block covers Windows only; V5/V6 run on the Nuke host | ACCEPTED | Two inline blocks below: A (Kamino-3 AE, windows-mcp + aftereffectsmcp) and B (Nuke host, chosen by P3: Windows variant B-W, Linux variant B-L with Agent Desktop). |
| 10 | Missing gate fields, verification placed before final review, unnecessary `ShiftloomFrameRepairAE` target, Windows process check not named, citation slips | ACCEPTED | Every task below carries all fields; execution order puts independent final review before verification; AE targets `ShiftloomMotionAlign2AE` (+ `ShiftloomControls` when dock files change; `cmake/AfterEffectsMotionAlign2.cmake:113`); Windows check named; `ExportRetime.inl:8` text is "Analyze before creating a retimer."; `native.py:239-252`; `T1` ptrs assembly cited as `:1103-1109` region (implementer reads it; no line claim relied on). |

New scope from spec item 7 (Reset in both AE effect and AE dock, plus Nuke dock): T5, T11, T10, unchanged in count, now unconditional. New scope from spec item 8: P4 and T12. Native twin of the Render-timing refusal: none. The refusal text exists only in `after_effects/cep/host/bridge.jsx:154`; Nuke has no Render timing action (no match in `native.py` or `nuke/*.cpp`), and `MotionAlign2AE.cpp:2851` ("Timing is out of date") is a different condition (stale footage/settings) that stays.

## Rules that go into every brief (verbatim intent)

Shiftloom binding rules (AGENTS.md): build rules (one build at a time per machine; before building run the process check: this host `pgrep -a 'cargo|rustc|zig|build-appimage|build-motion-align'`, Kamino-3 PowerShell `Get-Process cmake,msbuild,cl,link,ninja,PiPLtool -ErrorAction SilentlyContinue`, and confirm no agent builds; if another build runs, stop and report, never loop; no release/full build; 15-minute ceiling; no background watchers; every non-build command under 1 minute; builds never changed to get past a failure, stop and report the exact error); no tests, fixtures or probes; no edge-case handling beyond what the task says; no old-project migration; minimal surface; reuse the existing Create RIFE Retimer code (no second keyframe writer); search only inside the repo; DO NOT `git push`; commit only own paths with `GIT_EDITOR=true git commit -m "..." -- <paths>`; never touch `nuke/Shiftloom/{delivery,panel,results,widgets}.py`; a conflicting or unclear instruction means stop and report. AE build (Kamino-3, one at a time): incremental cmake build of target `ShiftloomMotionAlign2AE` (add `ShiftloomControls` when a task changes `after_effects/` dock files or `after_effects_ma2/PanelAction.inl`). An AE task is DONE only after that build passes (log path in the report).

## Tester brief blocks (pasted INSIDE every tester prompt; never linked)

Common to both: low-cost model only; one in-app check at a time (never overlap); about 15-minute time box; no tests, fixtures or special setup (copy of an existing test comp, "Ikea copy only"); report observations as on-screen behaviour with screenshot paths; testers do not fix anything.

**Block A: After Effects on Kamino-3 (Windows). Tools: the `aftereffectsmcp` MCP (reads and scripting reads only) and the `windows-mcp` MCP (screenshots, mouse, keyboard, windows).**
1. How to exit the application: only when no Analyse, render or RIFE job is running and no progress bar is visible, choose File > Exit (Ctrl+Q). If "Save changes?" appears, click "Don't Save". Never use Task Manager or kill the process.
2. How to close dialog boxes: click the window's X button (top-right) or press Esc.
3. How to accept or reject dialog boxes: accept = click the "OK" / "Yes" / "Continue" button or press Enter; reject = click "Cancel" / "No" or press Esc. Prefer reject for anything about saving, deleting or overwriting.
4. How to use the mouse for anything not reachable otherwise: take a screenshot with windows-mcp (Snapshot/State tool), find the control's pixel position, click it with the windows-mcp Click tool at that x,y (double-click = Click with two clicks); drag with the Drag/Move tool; scroll with the Scroll tool; type with the Type/Shortcut tools. aftereffectsmcp is read-only here.
5. NEVER close, quit, kill or crash the app while any generation has been sent to ComfyUI or any task is running. All tasks must have either finished or stalled. Even for a stalled task, stop and ask the orchestrator first; the orchestrator asks the user; the app is closed only after the user answers. The app's own job list showing nothing running is not proof.

**Block B: Nuke 17.1 host (host named by P3). Use B-W if P3 names a Windows host, B-L if P3 names this Linux host.**
- B-W (Windows, `windows-mcp`):
  1. Exit: only when no Analyze or render is running, File > Quit (Ctrl+Q); if "Save changes?" appears click "Discard". Never use Task Manager or kill.
  2. Close dialogs: click the window's X (top-right) or press Esc.
  3. Accept/reject: accept = "OK"/"Yes"/"Continue" or Enter; reject = "Cancel"/"No" or Esc; prefer reject for saving, deleting, overwriting.
  4. Mouse: windows-mcp Snapshot/State screenshot, find the pixel, Click at x,y (double-click = two clicks), Drag/Move to drag, Scroll to scroll, Type/Shortcut for keys.
  5. The NEVER-close rule, verbatim: "NEVER close, quit, kill or crash the app while any generation has been sent to ComfyUI or any task is running. All tasks must have either finished or stalled. Even for a stalled task, stop and ask the orchestrator first; the orchestrator asks the user; the app is closed only after the user answers."
- B-L (Linux, Agent Desktop; keep `agent-desktop-accessibility.service` active so AT-SPI stays enabled between calls; re-observe values after writes, an immediate readback can report a false `write_ignored`):
  1. Exit: only when no Analyze or render is running, File > Quit (Ctrl+Q) via Agent Desktop's key tool; if "Save changes?" appears click "Discard". Never `kill`, `pkill` or close the terminal that started Nuke.
  2. Close dialogs: Agent Desktop click on the dialog's close (X) button by its accessible name, or press Esc.
  3. Accept/reject: accept = click the button named "OK"/"Yes"/"Continue" or press Enter; reject = "Cancel"/"No" or Esc; prefer reject for saving, deleting, overwriting.
  4. Mouse: use Agent Desktop's screenshot/observe to get the element tree and positions, click by accessible name or at x,y; double-click = two clicks; use its drag and scroll tools; for custom widgets that expose no accessible name, click the pixel position from the screenshot.
  5. The NEVER-close rule, verbatim: "NEVER close, quit, kill or crash the app while any generation has been sent to ComfyUI or any task is running. All tasks must have either finished or stalled. Even for a stalled task, stop and ask the orchestrator first; the orchestrator asks the user; the app is closed only after the user answers."

## Facts established from the code (read, not guessed)

AE effect (`after_effects_ma2/`):
- `MotionAlign2AE.h:28-49` enum `ParamIndex`: 0 input, 1 Target, 2 Analyse, 3 Status, 4 Results, 5 Detect cuts, 6 Whole frames, 7 Follow (hidden), 8 Priority (hidden), 9 Engine, 10..33 Pairs 1-8 (enable, Target frame, Source frame x8), 34 Hold enable, 35 Hold frame, 36 State (hidden), 37 Export (Create RIFE Retimer), 38 Storage, 39 Analysis, 40 Mask layer, 41 Mask channel, 42 Analysis-set (hidden), count 43. Disk id = `kDiskIdBase(1000)+index` (`.h:52`, `.cpp:503`). `paramsSetup` `MotionAlign2AE.cpp:501-671`; no topic group exists anywhere in the repo.
- Numeric-layout dependents: `drawOptions` `:1067-1111` (one contiguous checkout `kParamDetectCuts..kParamHoldFrame`; dock branch `:1073-1080`), `readOptions` `:780-798`, `applyAnalysisVisibility` `:938-962`, `refreshAnalysisVisibility` `:964-973`, `userChangedParam` `:3641-3718`, `updateParamsUi` `:3722-3738`, `dock::read/number/publish` `after_effects/PanelHost.inl:153-195`.
- Create RIFE Retimer: `ExportRetime.inl:3-93` `exportRetime(PF_InData*, const UiIdentity&)`; reads `stateTextForDraw(in)` at `:6`, refuses "Analyze before creating a retimer." (`:8`); ExtendScript `:53-86` adds the effect, sets mode 2, fps, `setValuesAtTimes`, linear interpolation, `r.moveTo(idx)` (Retimer at `idx`, Motion Align moves to `idx+1`), `fx(idx+1).enabled=false`. Callers: effect button `MotionAlign2AE.cpp:3649-3656`, dock action 3 `PanelAction.inl:129-132`.
- Analyse: effect button `MotionAlign2AE.cpp:3661-3698` inside `try{...}catch(const Refusal&){setStatus(kStRefused)...}`; new manifest is assigned to `params[kParamState]` inside `callbacks.switchManifest` (`:3132-3134`); dock actions 2 and 9 `PanelAction.inl:147-232` through `dock::dispatch` (`PanelHost.inl:100-109`: a throw sets `job->error` and skips `completed=true`). `analyseNow(in, params, ui, timingOnly)` `:2232`; `timingOnly` (dock action 9, "Render timing") re-renders with another engine from the saved record and refuses a stale record (`:2850-2853`). Source capture uses `AEGP_NewFromUpstreamOfEffect` (`:1951-1953`, `publishReader :2984`); capture stamp `AEGP_GetCurrentTimestamp` `:2357`, checked at `:3100-3103`. `directMovie` refuses `effectCount!=1` at `:1361-1363`.
- CEP dock (`after_effects/cep/`): `bridge.jsx` `settings()` `:75-100` (f(9), f(5), f(1), f(6), hold `f(34)/f(35)` `:85`, pairs loop `for(i=10;i<34;i+=3)` `:86`, `f(42)`, `f(39)`, `f(7)`, `f(8)`, `f(41)`, `f(40)` `:89-99`); param-number comment `:123`; `apply()` `:132-138`; `exportedRetimer()` `:141-156` (the Render timing refusal, text at `:154`); `queue()` `:166-168` validates matchName by action id; `retime` flow `:303-325`; finish `:243-245`; export dispatch `:339`; `pin()` `:404-414`. Command limit `after_effects/Panel.cpp:61` (`job.action > 10` refused). Create RIFE Retimer button `index.html:43` (`data-tabs="01"`); `panel.js` dispatches any `[data-action]` generically.
- RIFE Retimer effect (`after_effects_fr/RetimeAE.inl:8-38`): params id 1 Mode, 2 Speed, 3 Source frame (keyed), 4 Source fps; ExtendScript `r(3)`.

Nuke (`nuke/`):
- Node class `ShiftloomMotionAlign`, `nuke/Plugin.cpp:356-452`; `shiftloomRange` enum "Source/Target/User Defined" default Source (`:426`); `pairs` is one string knob (`:440`); no "Mask layer" knob (the mask is the optional third input); `recipe` hidden knob written by `endExecuting()` `:676-748` (`:735` `set_text`, `:736` `emitSummary`).
- Dock `nuke/Shiftloom/native.py`, opened by `nuke/Storage.h:11-17` (lazy `from shiftloom_native import native`). `Dock.build` `:132-256`; Create RIFE Retimer `:215-216` (shared with Frame Repair); manual-matches card `:239-252`; `create_retimer` `:258-313` (motion path uses `self.strip.mapping`, `self.output_range()`; Group `:280`, Undo `:281`); `output_range` `:398-404`; `read_rows` `:406-428` (parses `shiftloomRows` including the `@ start end view` header that sets `self.source`). `nuke/menu.py` imports only `nuke` today.
- Dirty files carrying user edits (not touched): `nuke/Shiftloom/{delivery,panel,results,widgets}.py`. Nuke Python work is confined to `native.py` and `menu.py`; C++ to `nuke/Plugin.cpp`.

## AE parameter layout (target)

Pairs move to the end inside one collapsed topic group; everything else keeps relative order. Disk id stays `1000+index`.

| idx | param | idx | param |
|---|---|---|---|
| 0-9 | unchanged (input, Target, Analyse, Status, Results, Detect cuts, Whole frames, Follow, Priority, Engine) | 17 | Mask layer |
| 10 | Hold enable | 18 | Mask channel |
| 11 | Hold frame | 19 | Analysis-set (hidden) |
| 12 | State (hidden) | 20 | group START "Manual matches (Pairs)", `PF_ParamFlag_START_COLLAPSED` |
| 13 | Create RIFE Retimer | 21..44 | Pairs 1-8, 3 params each |
| 14 | Reset to analysis (NEW) | 45 | group END |
| 15 | Storage | 46 | count |
| 16 | Analysis | | |

Indices 0-9 do not move. In ExtendScript the pair parameters are addressed with the form P2b confirms (flat `f(21)..f(44)` or nested under `f(20)`); T2 uses that answer, nothing is assumed.

## Execution steps (in order, each with its gate)

1. [debug/research, read-only, parallel allowed] P2, P2b, P3, P4. [observation] P1 runs alone on Kamino-3 (one in-app check at a time). P2b and P1 both use Kamino-3 AE, so they run one after the other.
2. [debug] T6a after P1 (no code, may run parallel with step 3).
3. [implementation, AE chain, strictly serial, one Kamino-3 build at a time] T1, T2, T3, T3b, T4, T5, T11, T12 (needs P4 DONE), T6b (needs T6a DONE).
4. [implementation, Nuke chain, serial; disjoint files from AE, may run in parallel with step 3, builds still one at a time per machine] T7, T7b (needs P3), T8, T9 (needs P3), T10.
5. [independent final review] A Reviewer who is not an implementer or debugger of these tasks reviews the exact combined diff of the AE commits (T1-T6b, T11, T12), then the Nuke commits (T7-T10), against the DONE/FAIL lines; focus on new glue only (index renumber completeness, the Retimer update branch, Analyse completion hooks, Render timing change). At most 3 rounds each; after round 3 remaining findings are fixed once, built, and reported as open.
6. [verification] V1-V7 on the post-review builds (builds installed by the orchestrator; no release build for a single feature). If any code changes after a verification step, the affected V is re-run.
7. [integration] Orchestrator records status only. Feature DONE needs every task DONE, P1-P4 answered, V1-V7 passed with screenshots, reviews approved, no FAIL/BLOCKED/INCOMPLETE item. A passing build alone is not DONE.

## Bounded prerequisite tasks (unknowns)

- [ ] **P1: Which action twirls the effect open? (observation)**
  - Purpose/expected behaviour: record, per action, whether the Motion Align 2 effect twirls open in the AE timeline.
  - Gate: debug input (observation). Owner: Tester, low-cost model, Block A inline in its prompt.
  - Scope: installed Motion Align 2 build, a copy of an existing test comp, one layer with the effect and a Target set.
  - Inputs: none. Order: first AE check; before T6a.
  - Actions: [ ] start each row with the effect collapsed in the timeline and screenshot; [ ] (a) press Analyse in Effect Controls; [ ] (b) press Analyse in the dock; [ ] (c) change the Analysis popup Face to General without Analyse; [ ] (d) press Create RIFE Retimer; [ ] screenshot the layer's Effects group after each.
  - Verification + owner: orchestrator checks the four rows and screenshots exist (evidence tracking only).
  - Deliverable: `build/council-nuke/ma2-twirl-observation.md`: per row "effect twirled open: yes/no" + screenshot path. UI observations only; no code diagnosis.
  - DONE: four rows filled, each with a screenshot.
  - FAIL/stop: AE unresponsive after 2 tries; a task is running; any step would need closing the app while a job runs (stop, ask the orchestrator, who asks the user).
  - Next gate: T6a.
- [ ] **P2: AE C++ SDK facts for the group**
  - Purpose: confirm how to declare a collapsed group in `paramsSetup`.
  - Gate: research. Owner: Researcher. Scope: AE SDK C++ headers under `SHIFTLOOM_AE_HEADERS_DIR` given by `cmake/AfterEffectsMotionAlign2.cmake:38`; no other searching.
  - Inputs: none. Order: before T1.
  - Actions: [ ] find how to declare group start/end (`PF_Param_GROUP_START`/`PF_Param_GROUP_END` or `PF_ADD_TOPIC`/`PF_END_TOPIC`) and whether the start can carry `PF_ParamFlag_START_COLLAPSED`; [ ] confirm group start and end each occupy a parameter index in `PF_Cmd_USER_CHANGED_PARAM.param_index`, `params[]` and `AEGP_GetNewEffectStreamByIndex`.
  - Verification + owner: Reviewer spot-checks the two header citations.
  - Deliverable: `build/council-nuke/ma2-ae-group-facts.md` with header file:line for (1) and (2).
  - DONE: both answered with header citations.
  - FAIL/stop: header not found or answers contradict; T1 does not start; report.
  - Next gate: T1.
- [ ] **P2b: ExtendScript indexing of an effect topic group**
  - Purpose: fix the exact `f(...)` addressing T2 uses.
  - Gate: research (read-only). Owner: Researcher using `aftereffectsmcp` read-only on Kamino-3 (low-cost model, Block A inline), after P1 finished.
  - Scope: any built-in AE effect that has a topic group (name it in the deliverable); read-only property enumeration, no layer edits kept.
  - Inputs: none. Order: before T2.
  - Actions: [ ] enumerate the effect's properties by index; [ ] state whether group children are flat siblings of the group property or nested under it, with the index of the first child and the group's own index.
  - Verification + owner: Reviewer checks the enumeration output is quoted.
  - Deliverable: `build/council-nuke/ma2-ae-group-indexing.md` with the quoted enumeration and the resulting formula for pair k (0-7) enable/Target/Source.
  - DONE: formula stated with quoted evidence. FAIL/stop: no built-in effect with a group is available or the answer is ambiguous; T2 does not start; report.
  - Next gate: T2.
- [ ] **P3: Nuke completion hook, group knob call, build host and route**
  - Purpose: pick one mechanism for "Analyze finished" and confirm the closed-group knob call.
  - Gate: research. Owner: Researcher. Scope: `nuke/Plugin.cpp:676-748`, `nuke/Storage.h`, NDK headers found by `cmake/Nuke.cmake` (`Nuke_DIR` explicit), Nuke Python docs shipped with the install.
  - Inputs: none. Order: before T7b and T9.
  - Actions: [ ] (1) does `nuke.addKnobChanged(cb, nodeClass="ShiftloomMotionAlign")` fire when C++ `set_text()` writes `recipe` (`Plugin.cpp:735`); if not, name the NDK call to run a hidden Python-script knob from `endExecuting`; [ ] (2) name the Nuke 17.1 NDK build host (Windows or Linux) and the exact command for target `ShiftloomMotionAlignNuke17_1`, plus that host's one-at-a-time process check; [ ] (3) verify the exact `BeginClosedGroup`/`EndGroup` signatures in `DDImage/Knobs.h` and that `knob("pairs")` keeps its flat name when wrapped; [ ] (4) name the host that runs the Nuke verification V5/V6 (decides tester Block B-W or B-L).
  - Verification + owner: Reviewer checks each answer carries an NDK or doc citation.
  - Deliverable: `build/council-nuke/ma2-nuke-hook-facts.md`.
  - DONE: one named mechanism, the group call signature, the build host + command, and the verification host, all with citations.
  - FAIL/stop: neither hook mechanism confirmed, or the group call missing: report BLOCKED to the orchestrator for the user; T9 (and T7b if the group call or build route is unconfirmed) do not start; T7, T8 and T10 are unaffected.
  - Next gate: T7b, T9.
- [ ] **P4: How Render timing can use the edited Retimer keys**
  - Purpose: name the smallest bounded mechanism by which dock "Render timing" (action 9, `timingOnly`) renders from the keys on the Retimer instead of the saved analysis timing.
  - Gate: research/debug from code. Owner: Reviewer (debugger role; never the implementer of T12). Scope: `MotionAlign2AE.cpp:2232-2870` (the `timingOnly` path and where per-Target-frame Source mapping is consumed), `PanelAction.inl:147-232`, `bridge.jsx:141-156,303-325`, `ExportRetime.inl:7-48` (how keys are derived from the manifest, so the inverse is known).
  - Inputs: none. Order: before T12.
  - Actions: [ ] list how the engine path reads the per-Target-frame Source mapping during `timingOnly`; [ ] name where the dock can read the edited keys (`r(3)` keys via ExtendScript) and the existing channel by which they can reach the native action (existing job fields or text) or state that none exists; [ ] state the smallest change, or that it needs an engine change.
  - Verification + owner: orchestrator checks the deliverable names one mechanism or a stated block.
  - Deliverable: `build/council-nuke/ma2-render-timing-edits.md` with file:line citations.
  - DONE: one named mechanism within `after_effects/` and `after_effects_ma2/` that needs no engine (`perf::`) change.
  - FAIL/stop: it needs an engine change or a new keyframe writer: T12 does not start and the item is reported to the user as BLOCKED with the exact reason (no guessing, no scope growth).
  - Next gate: T12.

## Implementation tasks (separate implementer agents, rules above)

### AE

- [ ] **T1: AE layout: Pairs into one collapsed group; mask and Create RIFE above it; add Reset button**
  - Purpose/behaviour: Effect Controls show Mask layer/channel, Create RIFE Retimer and Reset to analysis above one closed "Manual matches (Pairs)" group that opens only on the user's click; Pairs behave as before.
  - Gate: implementation. Owner: Implementer (hard).
  - Scope: `after_effects_ma2/MotionAlign2AE.h:28-49` (renumber per the table, add `kParamReset`, `kParamPairGroupStart`, `kParamPairGroupEnd`, `kParamCount=46`, fix the `kParamPairFirst` comment and the "never renumbered" comment); `MotionAlign2AE.cpp:501-671` `paramsSetup` (new order; group start `PF_Param_GROUP_START` + `PF_ParamFlag_START_COLLAPSED`, end `PF_Param_GROUP_END`, ids `1000+index`; Reset is a supervised `PF_Param_BUTTON` "Reset to analysis" mirroring the Export button `:620-625`); `drawOptions` `:1067-1111` (two contiguous checkouts: `kParamDetectCuts..kParamHoldFrame` and the 24 pair params; rewrite the dock-branch pair decode `:1073-1080`; keep the `ptrs[]` assembly feeding `readOptions`); any literal index (`kParamPairFirst`, `kParamHoldEnable`, `3 *`) in the three `after_effects_ma2` sources. Out of scope: `bridge.jsx`, Retimer code, `PanelAction.inl` logic.
  - Inputs: P2 DONE. Order: first AE implementation.
  - Actions: [ ] renumber enum; [ ] reorder `paramsSetup`; [ ] add group start/end; [ ] rewrite `drawOptions` blocks; [ ] search for literal indices; [ ] build `ShiftloomMotionAlign2AE`.
  - Verification + owner: build passes (worker); V1 (Tester) after T2.
  - Deliverable: commit + build log path.
  - DONE: build passes; `kParamCount` equals the number of params added plus group markers (46); no literal index left.
  - FAIL/stop: P2 shows group params do not take an index; a build error outside scope cannot be fixed within scope.
  - Next gate: T2.
- [ ] **T2: CEP dock: update effect parameter numbers**
  - Purpose: dock reads and writes the same parameters after the renumber.
  - Gate: implementation. Owner: Implementer (small).
  - Scope: `after_effects/cep/host/bridge.jsx` only: `settings()` `:75-100` (hold `f(10)/f(11)`, pairs per P2b form, analysis-set `f(19)`, analysis `f(16)`, channel `f(18)`, mask layer `f(17)`; f(1), f(5), f(6), f(7), f(8), f(9) unchanged), `pin()` `:404-414` (same addressing, slots 0-7), the parameter-number comment `:123` (lists 7, 8, 34, 35, 39-42; update it), `apply()` `:132-138` (uses 1, 5, 6, 9; unchanged).
  - Inputs: T1 DONE (final numbers), P2b DONE. Order: after T1.
  - Actions: [ ] replace numbers; [ ] update comment; [ ] re-read the file for any other literal parameter number.
  - Verification + owner: V1 (Tester).
  - Deliverable: commit.
  - DONE: no occurrence of 34, 35, 39, 40, 41, 42 or `i<34` remains as an effect parameter number; numbers match T1's table and P2b's formula.
  - FAIL/stop: P2b formula contradicts what T1 built; stop.
  - Next gate: T3.
- [ ] **T3: Retimer function takes the manifest text and can update the existing Retimer**
  - Purpose: one function writes the keys; Analyse (T4), Reset (T5, T11) reuse it; no second writer.
  - Gate: implementation. Owner: Implementer (hard).
  - Scope: `after_effects_ma2/ExportRetime.inl`; the two existing callers `MotionAlign2AE.cpp:3649-3656` and `PanelAction.inl:129-132`. New signature `void exportRetime(PF_InData*, const UiIdentity&, const std::string& manifestText, bool updateExisting)`; the text replaces the `stateTextForDraw(in)` read at `:6`; the key/time/value computation `:7-48` is untouched. In the script (`:53-86`): when `updateExisting` and `idx>1 && fx(idx-1).matchName==="Shiftloom RIFE Retimer"`, reuse it: remove all keys on `r(3)` (`while(r(3).numKeys)r(3).removeKey(1)`), `r.enabled=true`, then the same mode, rate, `setValuesAtTimes`, linear interpolation, and `fx(idx).enabled=false` (Motion Align stays at `idx`; no `addProperty`/`moveTo`/`idx+1` in this branch). Otherwise the existing create path runs unchanged. Undo name "Create RIFE Retimer" for create, "Update RIFE Retimer from analysis" for update. Existing callers pass `stateTextForDraw(in)` and `false`.
  - Inputs: T1 DONE (avoid overlapping edits). Order: after T2.
  - Actions: [ ] new signature; [ ] update branch with the `idx>1` guard; [ ] two caller edits; [ ] build.
  - Verification + owner: build (worker); V2/V3 (Tester).
  - Deliverable: commit + build log.
  - DONE: build passes; Create path unchanged except the text source; update branch exists.
  - FAIL/stop: needs a second writer or a change to key math.
  - Next gate: T3b.
- [ ] **T3b: Re-Analyse works with the Retimer above Motion Align 2**
  - Purpose: Analyse after auto-add reads the original Source in every mode.
  - Gate: implementation. Owner: Implementer (hard).
  - Scope: `MotionAlign2AE.cpp` `analyseNow` (before `AEGP_GetCurrentTimestamp(&capturedAt)` at `:2357`): if the effect directly above Motion Align 2 is an enabled "Shiftloom RIFE Retimer", disable it with the same `AEGP_ExecuteScript` pattern `exportRetime` uses, with a scope guard that re-enables it if `analyseNow` throws or is cancelled (on success T4's `exportRetime(..., true)` re-enables it); `directMovie` `:1361-1363` accepts `effectCount==2` only when the second effect is that paired Retimer directly above and disabled.
  - Inputs: T3 DONE. Order: after T3.
  - Actions: [ ] disable guard; [ ] `directMovie` accept rule; [ ] build.
  - Verification + owner: build (worker); V4 (Tester).
  - Deliverable: commit + build log.
  - DONE: build passes; with the Retimer present, a second Analyse in Face/Lips Follow RIFE and in General completes and the Retimer ends enabled and updated.
  - FAIL/stop: needs a suite other than the effect/utility suites already used in those functions, or the timestamp check at `:3100-3103` refuses because of the disable (stop, report the exact result).
  - Next gate: T4.
- [ ] **T4: AE auto-add / update the RIFE Retimer when Analyse finishes (effect button and dock)**
  - Purpose: a successful Analyse leaves the Retimer on the layer holding the analysed keys, created or updated.
  - Gate: implementation. Owner: Implementer (hard).
  - Scope: (1) effect path `MotionAlign2AE.cpp:3661-3698`: after `setStatus(params, ...)` of a successful `analyseNow`, call `exportRetime(in, ui, <new manifest text read from params[kParamState] via readHandleText as at :3701>, true)` inside its OWN nested `try{...}catch(const std::exception& e){setMessage(out, e.what());}` so Status stays `kStAnalysed`/`kStUncertain`; not on cancel or refusal. (2) dock path `PanelAction.inl` action 2 only (not 9): read `auto text = stateTextForDraw(in);` once BEFORE calling `exportRetime(in, ui, text, true)` when `analyseNow` returned (not cancelled), do not gate on `timingKey`, reuse `text` for the `mapping` serialization at `:228-270`; wrap the call in its own try/catch that surfaces a failure through `$.global.shiftloomDock.notice(...)` and still emits `mapping()` and `summary()`. The finish message "N Target frames solved (timing key XXXXXXXXXXXX)" stays byte-for-byte unchanged.
  - Inputs: T3b DONE. Order: after T3b.
  - Actions: [ ] effect path; [ ] dock path; [ ] build `ShiftloomMotionAlign2AE ShiftloomControls`.
  - Verification + owner: build (worker); V2, V4 (Tester).
  - Deliverable: commit + build log.
  - DONE: build passes; both paths call the same `exportRetime`; a Retimer failure leaves the analysis saved and Status correct.
  - FAIL/stop: the effect path cannot see the new manifest text (report the API result); AE refuses a script inside `PF_Cmd_USER_CHANGED_PARAM` after Analyse (report).
  - Next gate: T5.
- [ ] **T5: AE "Reset to analysis" on the effect**
  - Purpose: restores the analysed keys from the saved analysis instantly, no engine run.
  - Gate: implementation. Owner: Implementer (small).
  - Scope: `MotionAlign2AE.cpp` `userChangedParam` `:3641-3659`: branch for `ux->param_index == ma2::kParamReset` shaped like the `kParamExport` branch, text from `params[ma2::kParamState]->u.arb_d.value` (`readHandleText`), calling `exportRetime(in, buttonIdentity(in, hs.get()), text, true)`; refusal text when no manifest comes from `exportRetime` ("Analyze before creating a retimer.", `ExportRetime.inl:8`). Button definition comes from T1.
  - Inputs: T1, T3 DONE. Order: after T4.
  - Actions: [ ] branch; [ ] build.
  - Verification + owner: build (worker); V3 (Tester).
  - Deliverable: commit + build log.
  - DONE: build passes; Reset calls no `analyseNow` and does not change Status/State.
  - FAIL/stop: needs an engine call or a second keyframe writer.
  - Next gate: T11.
- [ ] **T11: AE dock "Reset to analysis" button (Motion Align tab only)**
  - Purpose: the dock button calls the same function.
  - Gate: implementation. Owner: Implementer (small).
  - Scope: `after_effects/Panel.cpp:61` (accept action 11); `after_effects_ma2/PanelAction.inl` (`if (job.action == 11) { auto text = stateTextForDraw(in); exportRetime(in, ui, text, true); return; }` next to action 3); `after_effects/cep/host/bridge.jsx` (`action==="resetKeys"` with a `tab===0` guard at the dispatch `:339`, `queue(l,f,11)`; finish message at `:245` for id 11 is "Retimer reset to analysis", id 3 keeps "Retimer created"; `queue()` `expected=ma` already holds for id 11); `after_effects/cep/index.html:43` (new button, `data-tabs="0"`, `data-action="resetKeys"`, next to Create RIFE Retimer). No `panel.js` edit (generic dispatch). Frame Repair actions unchanged.
  - Inputs: T3, T5 DONE. Order: after T5.
  - Actions: [ ] Panel.cpp limit; [ ] action 11; [ ] bridge.jsx branch + message; [ ] index.html button; [ ] build `ShiftloomMotionAlign2AE ShiftloomControls`.
  - Verification + owner: build (worker); V3 dock part (Tester).
  - Deliverable: commit + build log.
  - DONE: build passes; button not shown on the Frame Repair tab; dock Reset runs no analysis.
  - FAIL/stop: Frame Repair commands 5-8 handling changes.
  - Next gate: T12.
- [ ] **T12: Render timing renders the user's edited Retimer keys; remove the keys-differ refusal**
  - Purpose: dock "Render timing" uses the keyframes as edited, no "RIFE Retimer keys differ from saved timing" refusal (spec item 8).
  - Gate: implementation. Owner: Implementer (hard).
  - Scope: exactly the mechanism named in P4's deliverable, within `after_effects/cep/host/bridge.jsx` (`exportedRetimer()` `:141-156`: remove the per-key comparison that throws at `:154`; keep or drop the structural check at `:146-149` as P4 states) and the `after_effects_ma2/` files P4 names. No engine (`perf::`) change; no new keyframe writer. The stale-record refusal at `MotionAlign2AE.cpp:2851` stays.
  - Inputs: P4 DONE, T11 DONE. Order: after T11.
  - Actions: [ ] remove the refusal per P4; [ ] implement the P4 channel; [ ] build `ShiftloomMotionAlign2AE ShiftloomControls`.
  - Verification + owner: build (worker); V6 (Tester).
  - Deliverable: commit + build log.
  - DONE: build passes; Render timing with edited keys does not refuse and the rendered result follows the edited keys.
  - FAIL/stop: the P4 mechanism does not fit its stated scope or needs an engine change: stop, report BLOCKED to the orchestrator for the user.
  - Next gate: T6b.
- [ ] **T6a: Name the call that twirls the effect open (debug)**
  - Purpose: one named cause tied to a P1 row.
  - Gate: debug. Owner: Reviewer (debugger role; never the implementer of T6b).
  - Scope: from P1's table and code only. Candidate calls: `AEGP_SetDynamicStreamFlag HIDDEN` through `refreshAnalysisVisibility` (`MotionAlign2AE.cpp:964`, called from `updateParamsUi :3732`, `userChangedParam :3659`, `handleEvent :1238` on draw, and `applyDockAnalysis` ending in `applyAnalysisVisibility` in `PanelAction.inl`); `AEGP_SetStreamValue` writes (`dock::publish` `PanelHost.inl:169-195`, `dockSet`/Target/mask writes in `PanelAction.inl`); the dock's ExtendScript `setValue` calls (`bridge.jsx:132-138` `apply()`).
  - Inputs: P1 DONE. Order: after P1; may run in parallel with T1-T5.
  - Actions: [ ] map each P1 row (twirled / not twirled) to the calls it runs; [ ] name the single call(s) present only in twirling rows; [ ] state the smallest change.
  - Verification + owner: orchestrator checks the deliverable ties to a twirling and a non-twirling P1 row.
  - Deliverable: `build/council-nuke/ma2-twirl-cause.md` (calls with file:line, why, smallest change).
  - DONE: one cause tied to P1 rows.
  - FAIL/stop: P1 shows no twirl or two rows contradict: stop, report to the orchestrator for the user (no guessing).
  - Next gate: T6b.
- [ ] **T6b: Stop Analyse from twirling the effect open**
  - Purpose/behaviour: after Analyse (effect button and dock) the effect stays collapsed in the timeline.
  - Gate: implementation. Owner: Implementer (small).
  - Scope: exactly the change T6a names, nothing else.
  - Inputs: T6a DONE, T12 DONE (serial AE builds). Order: last AE implementation task.
  - Actions: [ ] apply the named change; [ ] build `ShiftloomMotionAlign2AE ShiftloomControls`.
  - Verification + owner: build (worker); V4 (Tester).
  - Deliverable: commit + build log.
  - DONE: build passes; Analysis rows (hidden Hold/Mask rows) still follow the mode.
  - FAIL/stop: the change alters Analysis visibility behaviour or needs a new mechanism.
  - Next gate: independent final review (step 5).

### Nuke

- [ ] **T7: Nuke dock: "Manual matches" collapsed by default**
  - Purpose/behaviour: the dock's Manual matches card is closed at build and opens only when the user clicks its header.
  - Gate: implementation. Owner: Implementer (small).
  - Scope: `nuke/Shiftloom/native.py:239-252` (the `edits` card) only. A small header toggle using the existing `W` Qt namespace defined in `native.py`; content and signals unchanged; Frame Repair (`not self.motion`) keeps its "Repair frames" card un-collapsed. No `widgets.py` edit.
  - Inputs: none. Order: first Nuke task.
  - Actions: [ ] header toggle; [ ] collapsed on build; [ ] Set/Remove unchanged.
  - Verification + owner: V5 (Tester).
  - Deliverable: commit.
  - DONE: pairs card hidden at build, opens on click, Set/Remove still work.
  - FAIL/stop: needs a `widgets.py` edit.
  - Next gate: T7b.
- [ ] **T7b: Nuke node properties: Manual matches in one closed group**
  - Purpose: node properties show Manual matches in a closed group below Mask channel.
  - Gate: implementation. Owner: Implementer (small).
  - Scope: `nuke/Plugin.cpp:440-442`: wrap the `pairs` String_knob in `BeginClosedGroup`/`EndGroup` with the exact signature P3 names.
  - Inputs: P3 DONE (build command and signature). Order: after T7.
  - Actions: [ ] wrap the knob; [ ] build target `ShiftloomMotionAlignNuke17_1` with P3's command on P3's host after its process check.
  - Verification + owner: build (worker); V5 (Tester).
  - Deliverable: commit + build log.
  - DONE: build passes; knob name `pairs` still resolves; group is closed.
  - FAIL/stop: wrapping changes the `pairs` knob name or script compatibility.
  - Next gate: T8.
- [ ] **T8: Nuke retimer helper shared by Create, auto-add and Reset**
  - Purpose: one module-level implementation of the keys; Create keeps its output.
  - Gate: implementation. Owner: Implementer (hard).
  - Scope: `nuke/Shiftloom/native.py` only. From `Dock.read_rows` `:406-428`, `Dock.output_range` `:398-404` and `Dock.create_retimer` `:258-313` extract module-level `motion_mapping(node, active_view=1)` returning `(mapping, source_range)` (executes `shiftloomReadMapping`, parses `shiftloomRows` including the `@` header exactly as `read_rows`), `retimer_times(node, mapping, source_range)` (the existing `lo/hi`, `first/last` and times formula; uses `source_range` when `shiftloomRange == "Source"`, as `output_range` does), and `place_retimer(node, update)` containing the parent-Group `with` and `nuke.Undo.begin/end/cancel` (labels "Create RIFE Retimer" / "Update RIFE Retimer from analysis"). With `update=True`: find the `ShiftloomRetime` node tagged for this owner and rewrite it (`setInput(0, source)`, `mode=1`, `first/last/useRange`, `curve.clearAnimated(); curve.setAnimated()`, then the same `setValueAt` loop), else create it. Only retimers made with `update=True` get the hidden String user knob `shiftloomOwner` (owner full name); `update=False` (manual Create) makes independent untagged copies. `Dock.create_retimer` calls `place_retimer(owner, False)` then `showControlPanel()`. Frame Repair branch unchanged.
  - Inputs: none. Order: after T7b.
  - Actions: [ ] extract three functions; [ ] move Group/Undo; [ ] tag rule; [ ] `create_retimer` delegates.
  - Verification + owner: V5/V6 (Tester).
  - Deliverable: commit.
  - DONE: Create gives the same keys as before for the same analysis, including Output range "Source"; module functions import without a Dock.
  - FAIL/stop: output differs from current `create_retimer` on the same node.
  - Next gate: T9.
- [ ] **T9: Nuke auto-add / update on Analyze completion**
  - Purpose/behaviour: a successful Analyze (dock open or closed) adds or updates the Retimer; Analyze again updates the same node.
  - Gate: implementation. Owner: Implementer (small to hard, set by P3).
  - Scope: only the mechanism P3 names. If the Python callback: a `nuke.addKnobChanged` handler for class `ShiftloomMotionAlign` on knob `recipe` in `nuke/menu.py` (next to the callbacks at `:15,27`) that imports lazily inside the callback (`from shiftloom_native import native`), and calls `place_retimer(node, True)` when `recipe` is non-empty. If P3 requires C++, the change is limited to `nuke/Plugin.cpp` near `:735-736` plus a hidden PyScript knob following P3's NDK citation. The dock refresh timer (`native.py:41-44`) is not used.
  - Inputs: T8, P3 DONE. Order: after T8.
  - Actions: [ ] hook; [ ] lazy import; [ ] only on a successful Analyze, not on cancel, error or script load; [ ] build if C++.
  - Verification + owner: build if C++ (worker); V5 (Tester).
  - Deliverable: commit (+ build log if C++).
  - DONE: Analyze with the dock closed adds the Retimer; Analyze again updates the same node.
  - FAIL/stop: callback fires on script load or unrelated knob writes.
  - Next gate: T10.
- [ ] **T10: Nuke dock: Reset to analysis button (Motion Align only)**
  - Purpose: restore analysed keys on the tagged Retimer without Analyze.
  - Gate: implementation. Owner: Implementer (small).
  - Scope: `native.py:215-216` area: `if self.motion and node.knob("follow_performance"): main.addWidget(self.action("Reset to analysis", self.reset_retimer))` next to Create RIFE Retimer (Frame Repair never shows it); `reset_retimer` calls `place_retimer(self.node, True)`; message "Analyze first." when `motion_mapping` is empty.
  - Inputs: T8 DONE. Order: after T9.
  - Actions: [ ] button with the guard; [ ] `reset_retimer`.
  - Verification + owner: V6 (Tester).
  - Deliverable: commit.
  - DONE: pressing it restores the analysed keys on the tagged Retimer without Analyze; no button on Frame Repair nodes.
  - FAIL/stop: needs C++ or `widgets.py`.
  - Next gate: independent final review (step 5).

## Verification (Tester, low-cost model; run after the final review on the post-review builds; each prompt contains Block A or Block B in full)

- [ ] **V1: AE layout (after T1+T2, rerun after review if code changed)**
  - Gate: verification. Owner: Tester (Block A). Inputs: T1, T2 built and installed by the orchestrator.
  - Steps: [ ] apply the effect to a layer, open Effect Controls: order is Target, Analyse, Status, Results, Detect cuts, Whole frames, Engine, [Hold in Face/Lips], Create RIFE Retimer, Reset to analysis, Storage, Analysis, Mask layer/channel (Custom Mask only), then ONE closed "Manual matches (Pairs)" group; [ ] screenshot, open the group (8 pairs), screenshot, close it; [ ] dock Read settings: no error, Engine/Cuts/Whole/Target/Hold/Analysis equal the effect's; [ ] set one manual match and read it back in the dock.
  - Verification owner: orchestrator (screenshots exist). Deliverable: `build/council-nuke/ma2-v1-report.md` + screenshot paths.
  - DONE: layout and dock round trip as stated. FAIL: wrong order, group opens by itself, or dock reads wrong values (report, no tester fixes). Next gate: V2.
- [ ] **V2: AE auto RIFE keys (after T4)**
  - Gate: verification. Owner: Tester (Block A). Inputs: T4 build.
  - Steps: [ ] press Analyse in Effect Controls, wait for finish; [ ] repeat from the dock on a second layer copy.
  - Verification owner: orchestrator. Deliverable: `ma2-v2-report.md` + screenshots.
  - DONE: a "Shiftloom RIFE Retimer" sits directly above Motion Align 2 with Source-frame keys, count equal to the saved Target frames (dock Mapping), Motion Align bypassed; the dock finish text still reads "N Target frames solved (timing key 12hex)". FAIL: no Retimer, duplicate, error dialog, or key count differs. Next gate: V3.
- [ ] **V3: AE keyframe edit then Reset (after T5, T11)**
  - Gate: verification. Owner: Tester (Block A). Inputs: T5, T11 build.
  - Steps: [ ] move one key on the Retimer; [ ] press Reset to analysis in Effect Controls; [ ] edit again, press Reset in the dock; [ ] Ctrl+Z.
  - Verification owner: orchestrator. Deliverable: `ma2-v3-report.md` + screenshots.
  - DONE: key returns to the analysed value both ways, no progress bar (no Analyse ran), no second Retimer, undo restores the edited key, dock Reset not shown on the Frame Repair tab. FAIL: any not met. Next gate: V4.
- [ ] **V4: AE no twirl and re-Analyse (after T3b, T4, T6b)**
  - Gate: verification. Owner: Tester (Block A). Inputs: T6b build.
  - Steps: [ ] repeat P1 rows (a) and (b); [ ] with the Retimer present run Analyse again in Analysis General and in Face with Follow RIFE.
  - Verification owner: orchestrator. Deliverable: `ma2-v4-report.md` + screenshots.
  - DONE: the effect stays collapsed after both Analyse paths; re-Analyse completes and updates the SAME Retimer (still enabled). FAIL: effect twirls open, re-Analyse refuses, or a second Retimer appears. Next gate: V5.
- [ ] **V5: Nuke dock + auto keys (after T7, T7b, T8, T9)**
  - Gate: verification. Owner: Tester (Block B-W or B-L per P3). Inputs: Nuke build installed on the P3 host.
  - Steps: [ ] open the dock on a Motion Align node: mask channel and Create RIFE Retimer sit above a closed "Manual matches" section that opens on click; [ ] Analyze with the dock CLOSED; [ ] Analyze again; [ ] press Create RIFE Retimer; [ ] node properties.
  - Verification owner: orchestrator. Deliverable: `ma2-v5-report.md` + screenshots.
  - DONE: a ShiftloomRetime node with `sourceFrame` keys equal to the saved mapping, the second Analyze updates the same node, node properties show a closed Manual matches group below Mask channel, Create RIFE Retimer still adds a new node with the same keys. FAIL: any not met. Next gate: V6.
- [ ] **V6: Reset (Nuke) and Render timing with edits (AE) (after T10, T12)**
  - Gate: verification. Owner: Tester (Block B for the Nuke part, Block A for the AE part, as two separate runs). Inputs: T10, T12 builds.
  - Steps: [ ] Nuke: edit one key on the tagged Retimer, press Reset to analysis in the dock; [ ] AE: edit one Retimer key, press Render timing in the dock, with engine unchanged and with another engine.
  - Verification owner: orchestrator. Deliverable: `ma2-v6-report.md` + screenshots.
  - DONE: Nuke keys equal the analysed mapping with no Analyze; AE Render timing shows no "keys differ" error and the rendered result follows the edited key. FAIL: otherwise. Next gate: V7.
- [ ] **V7: Reset button absent on Frame Repair (Nuke and AE)**
  - Gate: verification. Owner: Tester (Block B then Block A). Inputs: all builds.
  - Steps: [ ] open a Frame Repair node in the Nuke dock and the Frame Repair tab in the AE dock.
  - Verification owner: orchestrator. Deliverable: `ma2-v7-report.md` + screenshots.
  - DONE: no Reset to analysis on either. FAIL: shown on either. Next gate: integration (step 7).

## Risks (named, with where they are checked)

- Group params occupying indices (P2, T1): if AE hides them from `AEGP_GetNewEffectStreamByIndex`, every number above 20 in T1/T2 is off; T1 FAIL covers it.
- A script run inside `PF_Cmd_USER_CHANGED_PARAM` right after `analyseNow` (T4): the Create button already does this in that callback; V2 checks Status/State stay correct and Motion Align ends bypassed once.
- Disabling the Retimer during Analyse changes the composition before the capture stamp (T3b): the stamp is taken after the change; V4 checks no "composition changed" refusal.
- Render timing from edited keys may need more than a refusal removal (P4): stated as BLOCKED to the user if it needs an engine change.
- Twirl cause unknown until P1/T6a; if the twirl comes from the Retimer creation script itself (row d), T6a names that call and T6b changes only it.
- Saved AE projects from the current build lose their Motion Align 2 settings; no migration is built (user rule).
- `packaging/linux/payload.sh:15` ships committed `HEAD` copies of the Nuke Python files, so the dirty `widgets.py`/`results.py` edits are not part of this plan's deliverable; only `native.py` and `menu.py` change.
