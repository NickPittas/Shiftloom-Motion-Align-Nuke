# Plan r2: the AE panel is a controller of the Shiftloom plug-ins (Motion Align 2, Frame Repair, RIFE Retimer)

Planner output, revision r2, 2026-12-17. Repo `/home/npittas/.t3/projects/shiftloom-motion-align` (main). Supersedes r1 (`ae-panel-controller-plan-r1.md`) after its single review (`ae-panel-controller-plan-r1-review.md`, commit c1ed40f). Not USER APPROVED: approval is recorded only from the user's explicit approval of this named revision. No further plan review runs (one review per scope); every review finding has a disposition at the end.

Evidence: `docs/notes/ae-panel-retimer-sync-debug.md`, `ae-dock-error-text-debug.md`, `ae-retimer-s17-debug.md`, `ae-create-retimer-debug.md`, `ma2-rife-keys-ui-spec.md`, `ma2-render-timing-edits.md`, the r1 review, and the code at the lines named below (re-read against the current tree for r2). Paths are relative to the repo root. Abbreviations: panel.js = `after_effects/cep/panel.js`, index.html = `after_effects/cep/index.html`, bridge = `after_effects/cep/host/bridge.jsx` (r1 and its review sometimes dropped `host/`), MA = `after_effects_ma2/MotionAlign2AE.cpp`, ER = `after_effects_ma2/ExportRetime.inl`, PA = `after_effects_ma2/PanelAction.inl`, FR = `after_effects_fr/FrameRepairAE.cpp`, RT = `after_effects_fr/RetimeAE.inl`.

## The user's report and decisions

2026-12-17 report (verbatim):

> "If I change the engine in the panel, the retimer does not get updated. If I change the engine in the plugin nothing happens because the plugin's eye is off. If I press render timing I get an error, the engine does not get updated and the motion align 2 plugin stay enabled while shiftloom rife retimer stays as it was. If I am to control the plugins from the panel do that. If I have any layer selected that has any of the effects from shiftloom the panel should update automatically not asking for a read settings that anyway never works or apply settings that error out 99% of the time. If I change something manually on the plugin, like source frames on a retimer that should work normally without errors, unless there is a vram issue, and update the panel."

> "why do we need the motion align 2 to be enabled since it already did its work?"

> "there is no rendering bar when any of the engines is computing a frame, so the user has no idea"

Binding decisions (not re-asked):

1. The panel is a controller for the plug-ins. Selecting any layer that has a Shiftloom effect updates the panel automatically (no "Read settings" needed). Manual edits on the plug-in (for example Source frames on the Retimer) work without errors (barring VRAM) and update the panel.
2. Motion Align 2 is disabled whenever a RIFE Retimer exists on the layer; it has done its work.
3. 1a: engines the Retimer cannot use (FFmpeg, Warp / blend = Whole Frames, RIFE CPU) leave the Retimer's current Interpolator unchanged.
4. 2a: an engine change after Analyse switches the Retimer's Interpolator immediately and keeps the timing.
5. 3a: a hand-added Retimer (no Motion Align 2 analysis) works as a plain manual retimer.
6. Picking Automatic engine leaves the Retimer's Interpolator unchanged.
7. REMOVE the "Render timing" button from the panel, with its UI and any now-dead panel/bridge wiring; keep anything else still used.
8. Visible progress (bar / percent) while any engine is computing a frame.

Standing rules: keep features minimal; additions must not rewrite unrelated behaviour; no edge-case work beyond the review's findings; no tests written (live in-app verification only); no size caps.

## What changes on screen

- Select a layer with any Shiftloom effect: the panel fills itself within about 2 s and, when the layer is new to the panel, shows the tab of an effect that is on it. Clicking a tab whose effect is not on the layer stays on that tab and offers Add / Connect. "Read settings", "Apply settings" and "Render timing" are gone.
- Change Engine, Analysis, Target, Cuts, Whole frames, Hold, Mask in the panel: written to the effect at once. Changing Engine also sets the layer's Retimer Interpolator (D2). The RIFE Retimer tab has an Interpolator picker; tabs 0 and 1 show a one-line "Retimer: <name>" caption.
- Change an effect by hand (Engine in Motion Align 2 or Frame Repair, Interpolator, Source frame keys, the eye): the Retimer follows where D2 says so and the panel follows within about 2 s. A failed action no longer freezes the refresh.
- A Retimer added by hand renders without the host-error loop, is adopted as the pair when an action needs it, and works alone.
- While the Retimer computes an interpolated frame the panel shows "Interpolating frame N · <engine>" with a moving bar; Analyse and Generate keep their percent bar.

## Design

### D1 Pairing model

- Pair = the single Motion Align 2 and the single Retimer on one layer. Adjacency ("Retimer directly above Motion Align 2", AE effect index = Motion Align 2 index minus 1) is the rule the native code already relies on: `directMovie` MA:1386, `setPairedRetimerEnabled` MA:2293-2325 (`fx(idx-1)`), the capture guard MA:2460-2463, `reacquire` MA:2105 (finds Motion Align 2 by stream id, not by position).
- Adoption (direction-aware, review finding 4). A shared ExtendScript snippet, written once: find the single Retimer R (matchName `Shiftloom RIFE Retimer`) and Motion Align 2 M on the layer (1-based `propertyIndex`, 1 = top). If R does not exist, nothing. If R below M (`R.index > M.index`): `R.moveTo(M.index)`. If R above M but not adjacent (`R.index < M.index - 1`): `R.moveTo(M.index - 1)`. Already adjacent: nothing. After any move, discard every held effect reference and fetch both again by matchName (a move invalidates `PropertyGroup` references). The whole adoption runs inside the caller's undo group. Adoption never runs on a read (no writes on select).
- Adoption runs BEFORE any code that holds an effect index: in the bridge before `queue(...)` for actions 2, 3, 11 (queue stores `job.index = f.propertyIndex`, and `request()` bridge:204-206 rejects an index that changed); in native before `analyseNow` / `exportRetime` for the Effect Controls buttons (T11, T10).
- A second Retimer is never added when one exists anywhere on the layer (Create, Analyse auto-create, Reset, Frame Repair "Create RIFE Retimer" all reuse it). Duplicates of either effect are unsupported: the existing refusal "Select a layer with one <name> effect." (bridge:34-39) stays.
- Enabled state, enforced at the end of Analyse, Create RIFE Retimer, Reset to analysis and adoption: when both effects exist, Retimer enabled and Motion Align 2 disabled (decision 2; this is already the end state of `exportRetime`, ER lines `fx(idx).enabled=false` / `fx(idx+1).enabled=false`). During the capture inside Analyse the existing guard (`setPairedRetimerEnabled`, MA:2463; the guard is disarmed at MA:3336) still disables the Retimer and restores it. Only a Retimer on the layer (decision 5): no Motion Align 2, Retimer enabled, as the user set it. A hand-added Retimer next to an enabled Motion Align 2 is switched to the end state the next time one of those four actions runs; nothing writes on select.

### D2 Engine mapping (decisions 3, 4, 6)

Motion Align 2 Engine popup (MA:590, `MotionAlign2AE.h:63`): 1 Automatic, 2 RIFE CPU, 3 RIFE CUDA, 4 Whole Frames, 5 FFmpeg, 6 GIMM-VFI, 7 BiM-VFI. Retimer Interpolator = param 8, `RIFE|GIMM-VFI|BiM-VFI` (RT:72-80).

| Motion Align 2 Engine | Retimer Interpolator |
| --- | --- |
| RIFE CUDA (3) | 1 RIFE |
| GIMM-VFI (6) | 2 GIMM-VFI |
| BiM-VFI (7) | 3 BiM-VFI |
| Automatic (1), RIFE CPU (2), Whole Frames (4), FFmpeg (5) | unchanged (decisions 3 and 6) |

Frame Repair Engine popup (`FFmpeg|RIFE CPU|RIFE CUDA|GIMM-VFI|BiM-VFI`, FR ~2362-2369, panel tab 1): RIFE CUDA to 1, GIMM-VFI to 2, BiM-VFI to 3, FFmpeg and RIFE CPU unchanged. One mapping function per language: native `retimerInterpolatorFor(int sampling)` (returns 0 for unchanged) used by Motion Align 2 and, by value, Frame Repair; bridge `interpolatorFor(tab, value)`. `exportRetime` today maps everything unmapped to 1 (ER lines 10-15); it changes to "unchanged when 0" (decisions 3, 6).

### D3 How effect edits reach the panel

The dock polls `stamp()` (bridge:196-198 = `compId:layerId:app.project.revision`) every 1.5 s (panel.js:405-415). Whether `app.project.revision` changes on Effect Controls edits is unverified (T1 a). Two outcomes, both specified:

- Outcome A (revision changes on parameter edits, keyframe edits and the eye toggle): `stamp()` stays; only the `editing` lock goes.
- Outcome B (otherwise, for any kind): `stamp()` appends `:<n>`, an unsigned integer hash of a content signature of the selected layer's Shiftloom effects. Read ONLY these explicit parameter indices (no type-guessing, no frame reads, no native call): Motion Align 2 `1, 5, 6, 7, 8, 9, 10, 11, 16, 17, 18, 19` (the indices `settings()` bridge:88-113 reads); Frame Repair `1, 7`; Retimer `1..8` (verified against T1 d before use); plus each effect's `enabled` and each of those properties' `numKeys`. A keyed property contributes its `value` (evaluated at `comp.time`) only when `comp.time` equals the time of the previous stamp call, so playback and scrubbing never change the stamp. `panel.js:412` accepts it only after the regex becomes `/^(none|[0-9]+:[0-9]+:[0-9]+(:[0-9]+)?)$/` (mandatory under B). The 1.5 s poll stays; no AE-to-panel push. Changing it must not happen while `job` runs (existing `job?"busy":stamp()`).

### D4 Progress (decision 8, "any engine")

Where an engine computes a frame: (1) Retimer at render time (`fr::RifeSession::retimePreview`, RT:221-224, inside `retimeRender` RT:192-254, `PF_Cmd_SMART_RENDER` RT:286); (2) Motion Align 2 and Frame Repair Analyse / Generate jobs, which already drive the panel's percent bar (`progress()` panel.js:251, `.progress` file) and AE's dialog (MA:1299-1372); Motion Align 2 at render time only reads cached frames. T2 confirms no other render-time compute site. Only (1) is missing a bar.
`retimePreview` is one worker call with no internal percentage, so the bar is "working" (indeterminate) with the engine name and Source frame; a percent exists only if T2 finds the worker reports one. Primary route (independent of AE UI): the Retimer writes a one-line status file before and after `retimePreview` next to its log (`%LOCALAPPDATA%\ShiftloomPlugins\logs\retimer-status.txt`, same folder as `retimeLog` RT:15-35); the panel reads it every 400 ms while visible and shows "Interpolating frame N · <engine>". Secondary route: `PF_PROGRESS` (`AE_Effect.h` ~2729-2733, 2821) only if T2 finds it allowed from SmartRender with `PF_OutFlag2_SUPPORTS_THREADED_RENDERING` (RT:280 sets `out_flags2 0x08021400`).

### D5 What "remove Render timing" removes, and what stays (decision 7)

Render timing is native action 9 (`analyseNow(..., timingOnly=true, useRetimer)`), started only by the panel button. With decisions 3, 4 and 6 the Retimer follows engine changes directly, so nothing needs it. Exactly what goes:

- index.html:21: `<button data-tabs="0" data-action="retime" ...>Render timing</button>` (the "Apply settings" button on the same line also goes, T5).
- panel.js: the `retime` block in `invoke()` (:262-267, "Select the analysed Source layer before rendering timing."), the `"retime"` entries in the lists at :269, :273 and :319 (`measure`), the `bridge`-bound `state.sourceLayer/sourceComp` inputs it sets.
- bridge.jsx: `exportedRetimer` (:154-164), `restoreExport` (:165-169), the `pair` parameter of `queue` and `job.pair` (:170, :178), `useRetimer` (:201), the `id===9` text in `queue` (:183), in `mapping` (:231) and in `finish` (:252), the cancel/error pair restores in `finish` (:248, :257), and in `call` every `action==="retime"` branch (:294-299, the `retime` entries at :311-313, the Render-timing block :314-339 with the `pair` try/catch), plus the comments naming action 9 (:136, :210).
- Native: PA:153 (`|| job.action == 9`) and PA:212-214 (`useRetimer` script, `job.action == 9` argument); MA `analyseNow` parameters `timingOnly` / `useRetimer` (MA:2330-2331) with their uses MA:2791, the whole `if (timingOnly && useRetimer)` block (MA:2926-~2960), the `if (timingOnly) refuse(...)` at MA:3031-3033, and MA:3336 (becomes unconditional `retimerGuard.armed = false`); `engineOnly`'s `allowSame` parameter and its comment (MA:999-1010) with MA:2791 passing nothing; the status text at MA:1189 ("Engine changed. Use Render timing in the dock or Analyse here to reuse timing" becomes "Engine changed. Analyse here to reuse timing"); the comment at `Panel.cpp:55-56` (action numbers are NOT renumbered; the `job.action > 11` range check stays).
- Stays (still used by Analyse / Apply / Create / Reset): `wanted()` (bridge:137-142), `apply()` (:145-151), `maskIndex`, `targetIndex`, `analyseNow` with its default behaviour, `setPairedRetimerEnabled` and the retimer guard, `exportRetime`, `engineOnly` itself (the Analyse engine-only restage path at MA:2791 stays), native actions 2, 3, 10, 11.

## Execution steps (in order, each names its gate)

1. Prerequisite gate (debug / facts, no code): T1 (live AE facts on Kamino-3, read-only) and T2 (SDK / code facts, no app). T1 is one in-app check at a time.
2. Implementation, wave A (dock files, one implementer, sequential, same checkout): T3, T4, T5, T6, T7 (T7 after T1), then T15 after T14.
3. Implementation, wave B (native, one implementer, sequential): T8, T9, T10, T11, T12, T14. Waves A and B touch disjoint files and may run in parallel; each writer commits only its own paths.
4. Install-script gate: T16.
5. Independent final review gate: T17, final diff of T3 to T16, at most three rounds (AGENTS.md review limit); after round three, fix once, then T18, and report what is open.
6. Build gate: T18, one AE build on Kamino-3 after the review rounds, then install.
7. Verification gate: T19, in-app checks V1 to V12, one at a time.
8. Integration: the orchestrator records evidence; push or release only on the user's say.

If T18 fails to compile, the fix is a new implementation task (and a review of that fix diff within the three-round limit), then a new T18; the agent never rebuilds from scratch on its own. Nuke is out of scope; no task touches `framerepair/`, `engine/perf/` or `nuke/`.

## Rules copied into every brief

AGENTS.md binding rules go into each brief in full. Build rules: one build at a time per machine; before any build the agent runs the process check and confirms no agent is building. Kamino-3: `Get-Process cargo,rustc,zig,cmake,MSBuild,cl,link,ninja,PiPLtool -ErrorAction SilentlyContinue` (the repo `Assert-NoOtherBuild`, `scripts/windows/_common.ps1:25`, checks cargo, rustc, cmake, MSBuild, cl, link; the brief's check adds zig, ninja, PiPLtool). This Linux host, only if something would build here: `pgrep -a 'cargo|rustc|zig|cmake|msbuild|build-appimage|build-motion-align'`. A failed build stops the agent, which reports the exact error and never changes flags, linker settings or scripts, nor restarts the build; 15-minute ceiling for any build and any wait; no background watcher or `tail -F`; every non-build command under 1 minute. No tests, fixtures or probes. No edge-case work. Minimal surface. Search only inside the repo (Kamino-3 is read only through `ssh nick@kamino-3` for installed files, scripts or logs). Every committing brief says: DO NOT `git push`; commit only your own paths with `GIT_EDITOR=true git commit -m "<message>" -- <paths>`; use the commit trailer the session's attribution reminder gives, no model name is written into this plan. A conflicting or unclear instruction means stop and report. Implementers do not debug unknown causes in place (stop, report, a separate debug task follows). Testing briefs carry Block A (T19).

## Tasks

### Prerequisites

- [ ] **T1: AE facts that decide D1, D3 and the install path** (gate: debug / facts)
  - Owner: Researcher (low-cost model; desktop work low-cost only), using `aftereffectsmcp` for read-only ExtendScript and `windows-mcp` for the mouse edits on Kamino-3. This is read-only fact gathering, not a feature test; it edits no plug-in or repo file. (Role note: the user's brief assigns live probing to the Researcher role; AGENTS.md "Team assignments" says Researcher never does app testing. See disposition 10.)
  - Purpose: record five facts, nothing else.
  - Scope: a copy of an existing test comp (no special fixtures). One in-app check, about 15 minutes. Block A (T19) is pasted into the brief.
  - Inputs: this plan.
  - Actions:
    - [ ] (a) Read `app.project.revision`; edit a Retimer Source frame in Effect Controls with the mouse; read it again; three times. Repeat for: Retimer Interpolator change, Motion Align 2 Engine change, Frame Repair Engine change, the eye toggle of an effect, a key added with the stopwatch. Record changed yes/no per edit kind.
    - [ ] (b) On a layer with Motion Align 2 apply "Shiftloom RIFE Retimer" from the Effect menu; record whether it lands above or below Motion Align 2 (`ADBE Effect Parade` order and `matchName`).
    - [ ] (c) In an undo group run `retimer.moveTo(n)` for three layouts: Retimer below Motion Align 2; Retimer above with one effect between; already adjacent. Record each effect's `propertyIndex` after the move, whether `fx(i).matchName` reads correctly when re-fetched, and whether the old `PropertyGroup` references still read (valid / "Object is invalid"). Undo afterwards. Record that the Retimer's `r(3)` keys and `r(8)` survive.
    - [ ] (d) List for Motion Align 2, Frame Repair and the Retimer: `numProperties`, and each index's `matchName` and `propertyValueType`, to confirm the D3 index lists (MA2 `1,5,6,7,8,9,10,11,16,17,18,19`, FR `1,7`, RT `1..8`).
    - [ ] (e) Read-only via `ssh nick@kamino-3`: from `D:\ShiftloomBuild\fix89\build.ps1` list the CMake targets it builds (is `ShiftloomRetimeAE` among them); from `D:\ShiftloomBuild\aeinst-run.ps1` list which files it copies into the CEP extension folders (are `index.html` and `panel.css` among them) and whether it refuses while `AfterFX` runs.
  - Verification and owner: the independent reviewer of T17 checks that each of (a) to (e) has a recorded answer with the numbers read.
  - Evidence: `docs/notes/ae-panel-controller-facts.md` (observations only), committed with `GIT_EDITOR=true git commit -m "docs: AE panel controller facts" -- docs/notes/ae-panel-controller-facts.md`.
  - DONE: (a) per edit kind, (b), (c) for the three layouts, (d) and (e) answered with the values read; the app was not closed while anything ran.
  - FAIL / stop: any answer missing; a job running when the app would have to close (stop and ask the orchestrator first); any plug-in or repo file changed. Report and stop.
  - Next gate: T4, T6 (b, c), T7 (a, d), T9, T16 (e).

- [ ] **T2: facts for progress** (gate: debug / facts)
  - Owner: Researcher. No app, no build.
  - Purpose: decide whether `PF_PROGRESS` may be called from SmartRender, and whether the worker can report a percentage, and confirm no other render-time compute site exists.
  - Scope: read-only: `third_party/ae-sdk/AfterEffectsSDK/Examples/Headers/AE_Effect.h` (~2680-2830), `AE_EffectCB.h`, the SDK `Examples` folder for SmartFX samples that call `PF_PROGRESS` / `PF_ABORT` in render; `framerepair/Rife.cpp` around `retimePreview` (~1089) and the worker script `framerepair/rife_worker.py`; `after_effects_fr/FrameRepairAE.cpp` render path (FR:2601-2603) and `after_effects_ma2/MotionAlign2AE.cpp` render path (MA:3959-3961) for any engine call.
  - Inputs: this plan (D4).
  - Actions:
    - [ ] Quote the header text on allowed calling context; state yes / no / unknown for "callable from SmartRender with threaded rendering".
    - [ ] State whether the worker protocol returns any progress value during one `retimePreview` call (quote the lines).
    - [ ] State, with quoted lines, whether Frame Repair or Motion Align 2 render paths compute an engine frame at AE render time.
  - Verification and owner: the independent reviewer of T17 reads the quoted lines.
  - Evidence: `docs/notes/ae-panel-controller-progress-facts.md`, committed with its own path.
  - DONE: three answers with quoted source lines; "unknown" is valid and selects the panel-only route in T14.
  - FAIL: a claim without a quoted line.
  - Next gate: T14.

### Wave A: dock files (bridge.jsx, panel.js, index.html), one implementer, in this order

- [ ] **T3: remove Render timing from the dock** (gate: implementation)
  - Owner: Implementer (small).
  - Purpose: decision 7, dock side.
  - Scope: exactly the dock items listed in D5 (index.html:21 button; panel.js `retime` block and list entries; bridge items). Out of scope: any other behaviour.
  - Inputs: D5.
  - Actions:
    - [ ] Delete the items listed in D5 for index.html, panel.js and bridge.jsx. `queue()` loses its `pair` parameter; update its callers (`queue(l,f,2,...)`, `10`, `6`, `4/7`, `1/8`, `3`, `11`).
    - [ ] Search all three files for `retime`, `pair`, `restoreExport`, `exportedRetimer`, `useRetimer`, `id===9`, `Rendering saved timing` and confirm no reference remains (the Retimer tab's own words "retimer" for Create RIFE Retimer stay).
  - Verification and owner: the independent reviewer (T17) reads the diff; in-app V4 (T19).
  - Evidence: commit with only those three files.
  - DONE: the Render timing button is gone; Analyse, Apply, Create RIFE Retimer, Reset still queue their native actions unchanged.
  - FAIL: any removed code is still referenced; Analyse or Apply behaviour changes.
  - Next gate: T4.

- [ ] **T4: bridge: inspect reads the whole layer; present / syncRetimer; no Read step** (gate: implementation)
  - Owner: Implementer (small). Same file as T3, after it.
  - Purpose: with any layer selected one `inspect` fills the panel from every Shiftloom effect on the layer and keeps tabs usable.
  - Scope: `bridge.jsx`: `effect()` (:34), `recoverSelection` (:50), `snapshot()` (:68), `settings()` (:88), `readTiming()` (:514), `finish()` (:244 after T3), `call()` inspect/read head (:281-309), the "Read settings" strings at :189, :206, :270, :289, :302.
  - Inputs: T1 (b, c) for the adoption notes only; D1.
  - Actions:
    - [ ] `present(l)` returns which of Motion Align 2 / Frame Repair / Retimer exist (use `effect(l,name,false,true)`); `state.present=[...]`.
    - [ ] `syncRetimer(l)` sets `state.retimer` and `state.interp=r(8).value` when exactly one Retimer exists and `r.numProperties>=8`, else `state.retimer=false`. Called from `inspect`, from the actions of T6 (`engine`, `interp`) and from `finish()` for jobs 2, 3, 11 (after the native job, so a Retimer just created by Analyse or Create shows up; `finish()` today re-reads settings only for 2, 9 (removed), 10 and does not set `state.retimer`).
    - [ ] In `call`, capture `var prevLayer=state.layer;` BEFORE `state={tab:tab,...}` is reset. For `inspect`: keep the requested tab when `prevLayer===l.id` (an absent effect shows "Click Add / Connect to apply <effect>."); when the layer changed and the requested tab's effect is absent, use the first present of Motion Align, Frame Repair, RIFE Retimer; if none is present show the same Add / Connect message for the requested tab. Tab clicks therefore never snap back.
    - [ ] Replace `read`: `inspect` is the only read; delete `recoverSelection` and the `action==="read"` path; `connect` keeps working (it creates the effect and reads it).
    - [ ] Replace the five "Read settings" messages with "Select one footage layer." (:189, :289), "Selection changed. Try again." (:206, :270, :302).
  - Verification and owner: reviewer reads diff; V1, V3, V12.
  - Evidence: commit with only bridge.jsx.
  - DONE: `inspect` on a layer with only a Retimer returns tab 2 with timing; on a layer with Motion Align 2 and a Retimer returns the requested tab with `interp` and `retimer` set; clicking tab 1 or 2 on a layer without that effect stays on that tab; no reference to `recoverSelection` or `read` remains.
  - FAIL: any write to an effect or the layer on `inspect`; a thrown error replaces the whole state because one effect is missing.
  - Next gate: T5.

- [ ] **T5: panel: no editing lock, no Read / Apply, auto-apply** (gate: implementation)
  - Owner: Implementer (small).
  - Purpose: decision 1, panel side.
  - Scope: `panel.js` (`editing` :6, :310, :326-328, :405; `readyToRefresh` :405; `invoke()` :256-320; `onchange` :327; `render()` :197-244; tab clicks :321-325), `index.html` (buttons at :10 and :21, placeholder :34, tab-2 section :23-30, tab 0/1 section :11-22).
  - Inputs: T4 reply fields (`present`, `interp`, `retimer`, `tab`).
  - Actions:
    - [ ] Delete `editing` entirely (`oninput`, `onchange`, both resets, the `readyToRefresh` clause). `readyToRefresh` keeps no job / no seek / no pointer / visible / no focused input or select, so a number being typed is not overwritten.
    - [ ] Delete the "Read settings" and "Apply settings" buttons (index.html:10, :21) and the `read` action name in `render()` (`action==="read"` branches :211-236 become `inspect` only). Placeholder text (:226, index.html:34) becomes "Select a footage layer with a Shiftloom effect".
    - [ ] `invoke()` input packing: `if(action==="engine")input.engine=number("engine");` and `if(action==="interp")input.value=number("interp");`. Replace the deleted message at :276 with "Select a layer with Motion Align 2 first." (guard: no `mode` of 0 is sent).
    - [ ] Add `<select id="interp">` with options `1 RIFE`, `2 GIMM-VFI`, `3 BiM-VFI` in the tab-2 section, and a read-only caption `<small id="retimerUses">` under Engine on tabs 0 and 1; `render()` sets `$("interp").value=data.interp`, shows the caption ("Retimer: GIMM-VFI") only when `data.retimer`.
    - [ ] `onchange` of `#engine` calls `invoke("engine")`; `#interp` calls `invoke("interp")`. `render(data,"engine")` keeps the VRAM warning: if `!data.error && !data.notice && engineRed(engineName())` call `message(WARN+name+".")` (today :236 only restores it for `inspect`/`read`).
    - [ ] `onchange` of `#target`, `#analysis`, `#maskLayer`, `#maskChannel`, `#cuts`, `#whole`, `#hold`, `#at` runs `invoke("apply")` after a 400 ms pause with no further change, skipped while `locked`. Skip it when tab 0 and `Number($("analysis").value)===6` and `Number($("maskLayer").value)===0` (status: "Choose a mask layer.") so Custom Mask does not error before a mask layer is picked. Clear the pending timer at the start of every `invoke()` and on tab change.
    - [ ] A refusal stays on the status line (existing `kept` logic :228-231 stays).
  - Verification and owner: reviewer reads diff; V1, V2, V8.
  - Evidence: commit with only panel.js and index.html.
  - DONE: no reference to `editing` or the removed buttons; engine and interpolator selects call the new actions; after a deliberately failing action (Analyse with no Target) the panel still follows a later selection change within about 2 s; Custom Mask shows no error until a mask layer is chosen.
  - FAIL: the refresh overwrites a field that has focus; a control applies while a job runs; a pending apply fires after Analyse or a tab click.
  - Next gate: T6.

- [ ] **T6: bridge: engine / interp actions, adoption, Frame Repair Create** (gate: implementation)
  - Owner: Implementer (small). Same file as T3 and T4, after them.
  - Purpose: panel edits write the effects (decisions 3, 4, 5, 6) and adoption follows D1.
  - Scope: `bridge.jsx` `call()` action chain (:310-356 after T3), `apply()` (:145-151), `exportRepairs` (:424-445), `finish()` (:244-264), `effect()` (:34).
  - Inputs: T1 (b, c), D1, D2; T4 (`syncRetimer`).
  - Actions:
    - [ ] `interpolatorFor(tab,value)`: tab 0: 3 to 1, 6 to 2, 7 to 3, else 0; tab 1: 3 to 1, 4 to 2, 5 to 3, else 0.
    - [ ] `engine` action (tab 0 or 1, no job): write `f(a?9:1)` with `input.engine`; if a Retimer exists on the layer (a Retimer alone qualifies for tab 1) and `interpolatorFor` is non-zero, write `r(8)`; never touch Mode, keys or fps; then `settings(l,f)` and `syncRetimer(l)` (no native `queue`). One undo group "Shiftloom" (existing wrapper).
    - [ ] `interp` action (tab 2): write `r(8)` from `input.value`, then `syncRetimer(l)`.
    - [ ] `adopt(l)` implementing the D1 direction-aware rule in ExtendScript; call it before queueing actions 2 (Analyse), 3 (Create) and 11 (Reset) when a Retimer exists, then re-fetch Motion Align 2 by `effect(l,ma)` and use that fresh `f` for `queue`; at the end set Retimer enabled and Motion Align 2 disabled where D1 says so. Use T1 (c) for the exact index arithmetic; state the result in a code comment.
    - [ ] `export` on tab 0 with `state.rows.length===0` (no analysis): do not queue native action 3; `effect(l,rt,true)` creates or reuses a plain Retimer (existing code sets its fps), `state.tab=2`, `readTiming`, message "Retimer added. Edit its Source frame keys or run Analyse for timing." (decision 5).
    - [ ] `exportRepairs` (Frame Repair "Create RIFE Retimer"): reuse the layer's Retimer instead of `fx.addProperty(rt)` (use `effect(l,rt,true)`, then adopt above Frame Repair is not required, Frame Repair has no adjacency rule); write `r(8)` only when `interpolatorFor(1,eng)` is non-zero (today `eng===4?2:(eng===5?3:1)`, line ~439, overwrites with 1 for FFmpeg / RIFE CPU). If the existing Retimer already holds Source-frame timing (Mode 2 with keys) refuse with "This layer's RIFE Retimer already holds timing. Use it from the RIFE Retimer tab." (planner resolution: a single Retimer cannot be both timing and repair spans).
  - Verification and owner: reviewer reads diff; V3, V5, V6, V11.
  - Evidence: commit with only bridge.jsx.
  - DONE: panel Engine change on a layer with a Retimer sets `r(8)` per D2 and leaves Mode, keys and fps untouched; Create RIFE Retimer on a layer with no analysis no longer reports "Analyze before creating a retimer."; Create never adds a second Retimer.
  - FAIL: Mode, Source frame keys or fps change on an `engine` action; a stale effect reference is used after a `moveTo`.
  - Next gate: T7.

- [ ] **T7: change notification (per T1)** (gate: implementation)
  - Owner: Implementer (small).
  - Purpose: effect edits (decision 1) reach the panel.
  - Scope: `bridge.jsx` `stamp()` (:196-198) and the exposed `stamp` (:200); `panel.js` poll regex :412.
  - Inputs: T1 (a, d), D3.
  - Actions:
    - [ ] Outcome A: no code change; record "revision changes on every edit kind" in the commit message of T6.
    - [ ] Outcome B: build the D3 signature into `stamp()` with the explicit index lists, `numKeys` always, keyed `value` only when `comp.time` is unchanged since the previous stamp call; change `panel.js:412` to accept the extra `:<n>`; leave the 1.5 s interval and the `job?"busy":stamp()` rule untouched.
  - Verification and owner: V7, V8.
  - Evidence: commit with the files it touched.
  - DONE: each edit kind of V7 changes the stamp and reaches the panel within about 2 s; scrubbing or playing a comp with a keyed Retimer does not change the stamp.
  - FAIL: a property read throws for a non-value row (indices outside the T1 lists); the signature reads pixels or calls native code; the poll fires during a job.
  - Next gate: T15 (after T14).

### Wave B: native files, one implementer, in this order

- [ ] **T8: remove native Render timing (action 9 path)** (gate: implementation)
  - Owner: Implementer (hard).
  - Purpose: decision 7, native side; no dead code left behind.
  - Scope: PA:153, PA:212-214; `Panel.cpp:55-56` comment; MA:999-1010 (`engineOnly` `allowSame`), MA:1189, MA:2330-2331, MA:2791, the `timingOnly && useRetimer` block MA:2926-~2960, MA:3031-3033, MA:3336. Exactly D5's native list.
  - Inputs: D5; T3 committed (the dock no longer sends action 9).
  - Actions:
    - [ ] Apply D5's native removals. `analyseNow(in, params, ui)` keeps its current Analyse behaviour byte for byte (the `else` branch of MA:3030 loses only its `timingOnly` refusal).
    - [ ] Update MA:1189 text and the Panel.cpp comment as D5 states.
  - Verification and owner: reviewer reads diff; V5 (Analyse still works and ends in the D1 state).
  - Evidence: commit with only PA, `Panel.cpp`, MA (if T9 and T10 edit MA / ER in the same sitting, separate commits per path set).
  - DONE (source): no `timingOnly` or `useRetimer` token remains in MA, PA, Panel.cpp; the file compiles in T18.
  - FAIL: any Analyse, Apply (10), Create (3) or Reset (11) path changed.
  - Next gate: T9.

- [ ] **T9: ExportRetime: reuse and adopt the Retimer; Interpolator mapping per D2** (gate: implementation)
  - Owner: Implementer (hard). Same implementer.
  - Purpose: Analyse, Create and Reset never add a second Retimer, adopt a hand-added one (direction-aware), keep the Interpolator for engines the Retimer cannot render, end in the D1 state.
  - Scope: `ExportRetime.inl` only: the sampling-to-model code (ER lines 10-15), the script text (reuse / create / `!upd` early return ER script lines).
  - Inputs: D1, D2, T1 (b, c).
  - Actions:
    - [ ] Add `int retimerInterpolatorFor(int sampling)`: 3 to 1, 6 to 2, 7 to 3, else 0 (declared where MA can include it, T10 and T11 use it). Replace the inline map.
    - [ ] Put the D1 adoption snippet in one raw-string constant in ER (`kAdoptJs`) so T10 can reuse it. In the export script find the Retimer anywhere on the layer (first match), adopt it direction-aware, then fetch Motion Align 2 and the Retimer again by matchName; do not assume `idx+1`.
    - [ ] Move the `!upd` early return inside `app.beginUndoGroup(...)` / `try { ... } finally { app.endUndoGroup(); }`; it sets Retimer enabled and Motion Align 2 disabled (it must not touch keys). The adoption `moveTo` is inside the same group.
    - [ ] Write `r(8)` only when the model is non-zero in both the create and reuse branches; the create branch keeps the effect default (1) when it is 0.
  - Verification and owner: reviewer reads diff; V5, V6, V11.
  - Evidence: commit with only ER.
  - DONE (source): the three behaviours exist; the helper is declared for MA / FR.
  - FAIL: a second Retimer can still be created when one exists; the reuse branch changes `r(8)` for an unmapped engine; a `moveTo` runs outside an undo group.
  - Next gate: T10.

- [ ] **T10: Motion Align 2: Engine edit updates the Retimer; adopt before Effect Controls Analyse** (gate: implementation)
  - Owner: Implementer (hard).
  - Purpose: "If I change the engine in the plugin nothing happens" (the eye being off must not matter) and D1 adoption for the Effect Controls Analyse button.
  - Scope: MA `paramsSetup` MA:590, `userChangedParam` MA:3824-3870, new `setPairedRetimerInterpolator` and `adoptPairedRetimer` next to `setPairedRetimerEnabled` (MA:2293), `buttonIdentity` (MA:3815-3823).
  - Inputs: T9 (`retimerInterpolatorFor`, `kAdoptJs`), D1, D2.
  - Actions:
    - [ ] `MotionAlign2AE.cpp:590`: change the Engine popup to `supervised = true`, so AE sends `PF_Cmd_USER_CHANGED_PARAM` for it (`PF_ParamFlag_SUPERVISE`, `AE_Effect.h` ~471-473, 1197-1203). Without this the handler never runs (review finding 1).
    - [ ] In `userChangedParam` add a branch for `ux->param_index == ma2::kParamSampling` before the generic tail: read `params[ma2::kParamSampling]->u.pd.value`, map it, and when non-zero call `setPairedRetimerInterpolator`; do not `return` before the generic tail (the Status pending line still runs). `setPairedRetimerInterpolator` finds the single Retimer anywhere on the layer, sets `r(8)`, returns "0"/"1" like `setPairedRetimerEnabled`; no Retimer is not an error; a failure uses `setMessage(out, ...)` like the Export branch.
    - [ ] `adoptPairedRetimer(in, ui)` (AEGP_ExecuteScript with `kAdoptJs`, inside an undo group) called at MA:~3855 before `analyseNow` in the `kParamAnalyze` branch, so the capture guard (`setPairedRetimerEnabled(..., re.index, ...)` MA:2463) and `directMovie` (MA:1386-1420) find the Retimer at `re.index - 1`. The Export and Reset branches already go through `exportRetime` (T9).
  - Verification and owner: reviewer reads diff; V6, V11.
  - Evidence: commit with only MA.
  - DONE (source): Engine is supervised; the branch exists; no Mode, key, enabled-flag or adjacency change happens in the Engine branch.
  - FAIL: the branch throws on a layer without a Retimer; the branch runs `analyseNow`; adoption runs outside an undo group.
  - Next gate: T11.

- [ ] **T11: Frame Repair: Engine edit updates the Retimer** (gate: implementation)
  - Owner: Implementer (hard). Same implementer.
  - Purpose: the same behaviour for Frame Repair Effect Controls (review finding 7; r1 scoped it out on a false premise).
  - Scope: FR Engine param definition (FR:~2362-2370, flags today `CANNOT_TIME_VARY` only), `userChangedParam` (FR:2471), the existing owner lookup `dock::buttonOwner(in, ae::kEffectName, ae::kParamEngine)` (FR:1276) and `storage::script` use (FR:1261, :2573); `PanelHost.inl` is already included (FR:132).
  - Inputs: T9 (`retimerInterpolatorFor` by value), D2.
  - Actions:
    - [ ] Add `PF_ParamFlag_SUPERVISE` to the Engine param flags.
    - [ ] In `userChangedParam`, add a `ae::kParamEngine` branch: map the Frame Repair engine (3 to 1, 4 to 2, 5 to 3, else 0) and, when non-zero and the layer has exactly one Retimer, set `r(8)` with the same `AEGP_ExecuteScript` pattern as MA's helper (the layer / comp identity from the existing owner lookup; the implementer verifies from FR:1261-1290 that it yields layer and comp ids, else stops and reports).
    - [ ] Failure text uses `setMessage(out, ...)`; the existing Analyse / Generate branches are untouched.
  - Verification and owner: reviewer reads diff; V6.
  - Evidence: commit with only FR.
  - DONE (source): the branch exists; no key or enabled change.
  - FAIL: the branch throws on a layer without a Retimer.
  - Next gate: T12.

- [ ] **T12: Retimer pre-render rectangle and error logging** (gate: implementation)
  - Owner: Implementer (hard).
  - Purpose: a hand-added or edited Retimer renders without host errors (diagnosis A5: `host error 517 ... req=(0,0,1920,1080) result=(0,0,113,64)`).
  - Scope: RT `retimePre` (the checkout rect `req.rect = {0, 0, in->width, in->height}` at RT:143), the `fr::Error` / `std::exception` catch in `EffectMain` (RT:~286-299).
  - Inputs: `ae-panel-retimer-sync-debug.md` "Behaviour 5".
  - Actions:
    - [ ] Request the host's `x->input->output_request.rect` for each `checkout_layer` instead of the full layer size; keep `preserve_rgb_of_zero_alpha`.
    - [ ] Write the error text with `retimeLog` before `setMessage` in the catch so a dialog leaves a log line.
  - Verification and owner: reviewer reads diff; V9 and the log file read after V9.
  - Evidence: commit with only RT (T12 and T14 share the file; commit after each, own path).
  - DONE (source): both changes exist.
  - FAIL: the rect is wider than the layer or ignores the request; a previously silent error now shows a dialog.
  - Next gate: T14.

- [ ] **T14: Retimer status file, and PF_PROGRESS if T2 allows** (gate: implementation)
  - Owner: Implementer (hard). Same file as T12, after it.
  - Purpose: decision 8, producer side.
  - Scope: RT only: `RetimeData` (RT:7-12), `retimePre` (RT:~123 where `data->info` is built), `retimeRender` around `fr::RifeSession::retimePreview` (RT:221-224), `PF_Cmd_GLOBAL_SETUP`.
  - Inputs: T2, D4.
  - Actions:
    - [ ] Add `double at = 0;` to `RetimeData`; set it in `retimePre`.
    - [ ] Helper `retimeStatus(busy, model, frame)` overwriting `%LOCALAPPDATA%\ShiftloomPlugins\logs\retimer-status.txt` with one line `busy|idle <engine name> <frame>`; never throws; a `static std::mutex` and an active-render counter: write `busy <engine> <frame>` on entry, write `idle` on RAII exit only when the counter reaches 0 (the MFR flag RT:280 allows concurrent renders); write `idle` once in `PF_Cmd_GLOBAL_SETUP` so an abnormal AE exit does not leave `busy` on disk.
    - [ ] Only if T2 says `PF_PROGRESS` is allowed from SmartRender: `PF_PROGRESS(in, 0, 2)` before and `PF_PROGRESS(in, 2, 2)` after the call, honouring a non-zero return like the existing `PF_ABORT` lambda. If T2 says no or unknown: do not call it.
  - Verification and owner: reviewer reads diff; V10.
  - Evidence: commit with only RT.
  - DONE (source): file written on both edges, under a mutex, with the counter; `PF_PROGRESS` called only if T2 allowed it.
  - FAIL: any wait or I/O error blocks the render; a finishing thread writes `idle` while another still computes.
  - Next gate: T15.

- [ ] **T15: panel shows the Retimer status** (gate: implementation)
  - Owner: Implementer (small). Wave A file ownership: after T5, T6, T7 and T14.
  - Purpose: decision 8, panel side.
  - Scope: `panel.js` (`progress()` :251, status line, `#monitor` handling, a 400 ms timer next to the poll :405-415); `bridge.jsx` `snapshot()` (:68-79); `index.html:46` (`#monitor` contains `#percent` and `#cancel`).
  - Inputs: T14, D4.
  - Actions:
    - [ ] `snapshot()` adds `state.retimerStatus` only when `$.getenv("LOCALAPPDATA")` is non-empty (same guard as :75-78): `local ? local+"\\ShiftloomPlugins\\logs\\retimer-status.txt" : ""`.
    - [ ] A 400 ms timer runs only while `!document.hidden && state.retimer && !locked`; it reads the file with `window.cep.fs.readFile` (as the job `.progress` read, panel.js:298) and ignores read errors and empty or unparsable content.
    - [ ] On the `idle -> busy` edge only: save the current status text and error class, show `#monitor`, hide `#cancel` and `#percent`, remove the `value` attribute of its `<progress>` (indeterminate), and show "Interpolating frame N · <engine>". On `busy -> idle`: hide `#monitor`, restore `#cancel` and `#percent`, restore the saved text and class. `progress(n)` (a job starting) restores `#cancel` and `#percent`.
    - [ ] Do not change the existing job progress monitor logic.
  - Verification and owner: reviewer reads diff; V10.
  - Evidence: commit with only those three files.
  - DONE: during an uncached GIMM-VFI or BiM-VFI frame the status line shows engine and frame within about 0.5 s of the render starting and returns to the previous text afterwards.
  - FAIL: the timer runs for layers without a Retimer or during a job; the job percent bar or Cancel button misbehaves after a busy period.
  - Next gate: T16.

### Install, review, build, verification

- [ ] **T16: install scripts copy index.html** (gate: implementation)
  - Owner: Implementer (small).
  - Purpose: the dock files that change (T5 edits `index.html`) are all installed; today `scripts/windows/install-ae.ps1:18-43` copies only `bridge.jsx` and `panel.js` (:20-21, :31) and does not copy `after_effects\cep\index.html`.
  - Scope: `scripts/windows/install-ae.ps1`; and, only if T1 (e) says `D:\ShiftloomBuild\aeinst-run.ps1` does not copy `index.html` (and `panel.css` if T5 touched it), that Kamino-3 script too (a text edit sent with scp; it deletes nothing under `D:\ShiftloomBuild`).
  - Inputs: T1 (e).
  - Actions:
    - [ ] Add `$index = ...\after_effects\cep\index.html` next to `$bridge` / `$panel`, copy it into both CEP extension directories, and print `index.html $d match=$(...)` with the same hash comparison.
    - [ ] Same edit to the Kamino-3 `aeinst-run.ps1` if T1 (e) requires it.
  - Verification and owner: reviewer reads the diff; T18 output shows the `index.html ... match=True` lines.
  - Evidence: commit with only `scripts/windows/install-ae.ps1`.
  - DONE: both CEP folders get `index.html`; the script still refuses while AfterFX runs (`install-ae.ps1:15`).
  - FAIL: the edit changes build flags, targets or any other install behaviour.
  - Next gate: T17.

- [ ] **T17: independent final review of the exact diff** (gate: independent final review)
  - Owner: Reviewer (never an implementer of T3 to T16). At most three rounds; after round three the findings are fixed once, then T18 runs.
  - Purpose: review the diff of T3 to T16 against every DONE / FAIL line and decisions 1 to 8.
  - Scope: the exact commit range of T3 to T16 only. Out of scope: unrelated behaviour, edge cases, items not in this plan.
  - Inputs: this plan, T1 and T2 notes, the commit range.
  - Actions:
    - [ ] Check each task's DONE and FAIL conditions against the diff; confirm D5's removal list is complete and nothing still used was removed.
    - [ ] Confirm no stub, disabled control, unconditional refusal or unrelated behaviour change.
  - Verification and owner: the reviewer's own report.
  - Evidence: `docs/notes/ae-panel-controller-final-review.md` (commit range and findings), committed with its own path.
  - DONE: no acceptance-blocking finding left open; the report names the commit range.
  - FAIL: a decision is not implemented, or a stub, disabled control or unrelated change stands in for behaviour.
  - Next gate: T18.

- [ ] **T18: AE build and install on Kamino-3** (gate: verification / integration, build)
  - Owner: Build agent (low-cost).
  - Purpose: one build of all four AE targets and one install, after T17.
  - Scope: copy the changed files into `D:\ShiftloomBuild\ma-ae-src-bc64ee17` with scp to `nick@kamino-3`, run the Kamino-3 build script, then the install script. Targets are `ShiftloomMotionAlign2AE`, `ShiftloomFrameRepairAE`, `ShiftloomRetimeAE` (the Retimer is its own CMake target, compiled from `RetimeAE.inl` under `SHIFTLOOM_RETIME_AE`, FR:2528-2529, `cmake/AfterEffectsFrameRepair.cmake`) and `ShiftloomControls`. The dock files (`bridge.jsx`, `panel.js`, `index.html`) are installed by the install script, not built. Nuke is not built.
  - Inputs: T17 DONE; T1 (e) (the host script builds `ShiftloomRetimeAE`; if it does not, STOP: a separate task fixes the script, rule 4).
  - Actions:
    - [ ] Process check (build rule 1): the Kamino-3 `Get-Process` line from "Rules copied into every brief" returns nothing, and the orchestrator confirms no agent is building. Disk space checked; `cmake`, VS Build Tools present.
    - [ ] Run `ssh nick@kamino-3 "powershell -NoProfile -ExecutionPolicy Bypass -File D:\ShiftloomBuild\fix89\build.ps1"`; ceiling 15 minutes; it stops at 15 minutes and reports.
    - [ ] Install with AfterFX CLOSED: `D:\ShiftloomBuild\aeinst-run.ps1` (the repo `install-ae.ps1` refuses while `AfterFX` runs). If AfterFX is open, the agent does not close it: it stops and asks the orchestrator, who asks the user (testing rule 2: the app is closed only when no task or ComfyUI job runs and the user has answered).
    - [ ] Capture the printed `installed-match` and `match=` lines, including `index.html`.
  - Verification and owner: the independent reviewer reads the build log (`D:\ShiftloomBuild\...\build.log` path as printed) and the hash lines.
  - Evidence: log path, installed file timestamps, hash lines.
  - DONE: both scripts exit 0 within 15 minutes; four `.aex` and the three dock files installed and hash-matched.
  - FAIL / stop: any compile or link error, or 15 minutes reached: the agent stops and reports the exact error; it changes no flags or scripts and does not rebuild; the fix is a new task.
  - Next gate: T19.

- [ ] **T19: in-app verification V1 to V12** (gate: verification and integration)
  - Owner: Tester (low-cost model; `aftereffectsmcp` + `windows-mcp` on Kamino-3). The orchestrator writes the brief; the brief carries Block A inline (below), not as a link. A brief missing any part of Block A means no test starts.
  - Purpose: observe each decision on the freshly installed plug-ins.
  - Scope: a copy of an existing test comp only, no fixtures; one in-app check at a time, about 15 minutes; testers fix nothing; observations are written as on-screen behaviour with screenshot paths; the panel screenshots are looked at for cropped or hidden UI.
  - Inputs: T18 DONE.
  - **Block A (paste verbatim into every T1 and T19 brief):** How to exit After Effects: only when no Analyse, render, Generate or RIFE job is running and no progress bar is visible, use File > Exit (Ctrl+Q); if "Save changes?" appears click "Don't Save"; never Task Manager and never kill the process. How to close dialog boxes: click the X at the top right of the dialog, or press Esc. How to accept a dialog: click OK, Yes or Continue, or press Enter. How to reject: click Cancel or No, or press Esc; prefer rejecting anything that saves, deletes or overwrites. How to use the mouse for things you cannot control another way (`windows-mcp`): take a Snapshot, find the pixel position of the control in the screenshot, Click at x,y; a double-click is two clicks in a row; Drag from x1,y1 to x2,y2; Scroll at x,y; Type for text; Shortcut for key combinations; look again after every click. NEVER close, quit, kill or crash the app while any generation has been sent to ComfyUI or any task is running. All tasks must have either finished or stalled. Even for a stalled task, stop and ask the orchestrator first; the orchestrator asks the user; the app is closed only after the user answers. The app's own job list showing nothing running is not proof that a ComfyUI generation finished.
  - Actions (checks, each names the quote it answers):
    - [ ] V1 "has any of the effects ... update automatically": select a layer with only Motion Align 2, one with only a Retimer, one with only Frame Repair, one with Motion Align 2 and a Retimer: the panel fills and shows the matching tab without any button.
    - [ ] V2 "not asking for a read settings ... or apply settings": the Read settings and Apply settings buttons are absent; change Analysis, Target, Cuts in the panel and Effect Controls shows it with no error; choose Custom Mask: no error until a mask layer is picked.
    - [ ] V3 decision 5 (3a): apply a Retimer by hand to a plain layer (no analysis, no Motion Align 2): it shows in the panel Timing tab; type a Source frame, press Set frame key: the viewer shows the frame, no dialog; the Interpolator picker changes the effect's Interpolator.
    - [ ] V4 decision 7: the Render timing button is absent on every tab; nothing else on the panel moved or disappeared (Analyse, Create RIFE Retimer, Reset to analysis, Storage present).
    - [ ] V5 decision 2: Analyse a layer: Retimer enabled, Motion Align 2 disabled; press Create RIFE Retimer again: no second Retimer.
    - [ ] V6 decisions 3, 4, 6: on an analysed layer set Engine to GIMM-VFI in the panel: Retimer Interpolator shows GIMM-VFI, keys unchanged; BiM-VFI; RIFE CUDA; then FFmpeg, RIFE CPU, Whole Frames and Automatic each leave the Interpolator as it was. With the Motion Align 2 eye OFF, change Engine in Effect Controls: the Interpolator follows and the panel shows it. Repeat once with the Frame Repair Engine in Effect Controls and the panel.
    - [ ] V7 "If I change something manually on the plugin ... update the panel": edit Retimer Source frame, Interpolator, add a key, toggle an eye, change Motion Align 2 Engine in Effect Controls: the panel reflects each within about 2 s (also the result record for T7).
    - [ ] V8 after a deliberately failed action (Analyse with no Target) select another layer and back: the panel still updates.
    - [ ] V9 Retimer edits render without a dialog (except a real VRAM refusal) and `retimer-ae.log` (read through `ssh nick@kamino-3`) has no new `host error 517` line.
    - [ ] V10 decision 8: pick a GIMM-VFI or BiM-VFI Retimer frame that is not cached: the status line shows "Interpolating frame N · <engine>" with a moving bar, then returns to ready; during Analyse the percent bar still works; note in AE whether a progress indicator also appears (only if T14 called `PF_PROGRESS`).
    - [ ] V11 hand-added pair: add Motion Align 2 and a Retimer by hand, once with the Retimer below Motion Align 2 and once above with another effect between; press Analyse in the panel, then Analyse in Effect Controls: the Retimer ends directly above Motion Align 2, one Retimer exists, Retimer enabled, Motion Align 2 disabled, no dialog.
    - [ ] V12 on a layer with only Motion Align 2, click the Frame Repair and RIFE Retimer tabs: the panel stays on the clicked tab and offers Add / Connect.
  - Verification and owner: the Tester's observations are checked by the independent reviewer of T17 reading the evidence (the Tester does not mark its own result DONE).
  - Evidence: observations and screenshot paths per V; build log from T18; log files read through `ssh nick@kamino-3` read-only.
  - DONE: every V recorded PASS with evidence. A V not run or blocked stays BLOCKED / INCOMPLETE naming the missing gate; nothing is faked.
  - FAIL: any V fails, a dialog error appears on a Retimer manual edit without a VRAM cause, or the app is closed while a task runs. A failure becomes a bug-fix task under the fix-straight-away rule (a separate debug first if the cause is unknown), then a new review and build.
  - Next gate: integration; one consolidated report to the user.

## Overall DONE

All of T1 to T19 DONE (there is no T13; numbering skips it), T17 approved, no FAIL / BLOCKED / INCOMPLETE left. A passing build alone does not meet DONE. Not covered: old-project migration, duplicate-effect edge cases, a Retimer added by hand being switched to the D1 end state before the next Shiftloom action runs (nothing writes on select).

## Review dispositions

| # | Finding (r1 review) | Disposition | Reason | Where applied |
| --- | --- | --- | --- | --- |
| 1 | `kParamSampling` has no `PF_ParamFlag_SUPERVISE`, `userChangedParam` never runs | Accepted | Verified: MA:590 passes `supervised=false` to `popup`; the lambda adds the flag only when true (MA:519-531) | T10 first action (MA:590); D5 not affected |
| 2 | Build targets (`ShiftloomRetimeAE`), `index.html` not installed, host-local scripts unverified, process check lacks cargo / rustc | Accepted | Verified: `install-ae.ps1:20-21,31` copy only bridge.jsx and panel.js; `build-ae.ps1:19` builds four targets incl. ShiftloomRetimeAE; `_common.ps1:25` checks cargo, rustc | T16 (install script, plus host script if T1 e says so), T18 (four targets, AfterFX closed precondition), T1 (e), "Rules copied" process check. The user-specified host scripts `fix89\build.ps1` and `aeinst-run.ps1` are kept as the commands, with T1 (e) verifying they match the repo scripts |
| 3 | Outcome B regex rejects the stamp, throws on non-value rows, fires `inspect` during playback | Accepted | Verified regex at panel.js:412; MA2 has 46 params with buttons / arbitrary data / group rows | D3 (explicit index lists, `numKeys`, keyed value only at an unchanged comp time, hashed `:<n>`), T7 (regex mandatory), T1 (d) extended to all three effects |
| 4 | `moveTo` direction wrong when Retimer is above, stale references, no adoption before Effect Controls Analyse, `!upd` outside undo group | Accepted | Reasoned from AE index semantics (`moveTo(i)` takes index i; removing a higher-up effect shifts Motion Align 2 up by one); T1 (c) measures it before use | D1 (rule), T6 (`adopt` before `queue`, re-fetch), T9 (`kAdoptJs`, undo group), T10 (`adoptPairedRetimer` before `analyseNow` MA:~3855), T1 (c) three layouts. `exportedRetimer` ordering concern vanishes: it is removed with Render timing (D5, T3) |
| 5 | Tab lockout, `state.layer` wiped before comparison, stale `state.retimer` / `interp` after native jobs, stale "Read settings" text | Accepted | Verified: `state=` reset at bridge:285 before `state.layer` is compared; `finish()` calls `settings()` only for 2, 9, 10 | T4 (`prevLayer`, tab rule, `syncRetimer` in inspect / engine / interp / finish jobs 2, 3, 11, five message edits), T6 (engine action reads, no native queue) |
| 6 | Auto-apply errors on Custom Mask, missing `invoke()` packing and `#interp` options, guard at :276, VRAM warning clobbered, uncancelled debounce | Accepted | Verified panel.js:211-212, :232-239, :262-287 | T5 (all five items) |
| 7 | Frame Repair Effect Controls scoped out on a false premise; `exportRepairs` adds a duplicate Retimer and overwrites `r(8)` | Accepted | Verified: FR includes `PanelHost.inl` (FR:132), has `dock::buttonOwner` (FR:1276), `userChangedParam` (FR:2471); bridge:437-440 writes `eng===4?2:(eng===5?3:1)` | T11 (FR SUPERVISE + branch), T6 (`exportRepairs` reuse and mapping; planner added a refusal when the existing Retimer already holds Mode-2 timing, since one Retimer cannot be both); D2 table |
| 8 | Retimer progress: missing `at` in `RetimeData`, MFR race on the status file, `#monitor` / `#cancel` / `locked` clobbering, `$.getenv` guard | Accepted | Verified RT:7-12 has no `at`; RT:280 sets the MFR flag; `index.html:46` holds `#percent` and `#cancel` | T14 (`at`, mutex and counter, `idle` at global setup), T15 (`!locked` gate, edge-only save and restore, hide `#cancel` / `#percent`, `LOCALAPPDATA` guard, ignore bad reads) |
| 9 | Inaccurate RT line numbers (68-74, 127, ~163, ~150) | Accepted | Re-read: Interpolator RT:72-80, `retimePreview` RT:221-224, `retimeRender` RT:192-254, rect RT:143, `PF_Cmd_SMART_RENDER` RT:286 | D2, D4, T12, T14 |
| 10 | T1 role (Researcher never app-tests), Block A undefined, missing PLAN APPROVAL GATE fields, hard-coded model trailer | Partly accepted | Missing fields, Block A label, verification owners, T11 / T12 ordering and trailer removal all applied. The role part is NOT resolved: the review proposes a Tester, the orchestrator's brief for r2 says T1 is a Researcher task; I kept Researcher (read-only probing, no plug-in change) and flagged the conflict with AGENTS.md "Researcher never app testing" for the orchestrator or user to settle | Every task now has Inputs, Actions checklists, Evidence, a non-root verification owner; Block A defined in T19 and pasted into T1 and T19 briefs; order changed to review (T17) then one build (T18); trailer text removed from "Rules copied" |
