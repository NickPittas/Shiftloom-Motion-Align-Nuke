# Plan r3: the AE panel is a controller of the Shiftloom plug-ins (Motion Align 2, Frame Repair, RIFE Retimer)

Planner output, revision r3, 2026-12-17. Repo `/home/npittas/.t3/projects/shiftloom-motion-align` (main). Supersedes r2 (`ae-panel-controller-plan-r2.md`) by applying one user correction. Not USER APPROVED: approval is recorded only from the user's explicit approval of this named revision. No further plan review runs (the single review of r1 is used up); the r1 review dispositions are kept at the end, with two rows updated.

**USER APPROVED 2026-12-17** (revision r3, explicit "approved" from the user).

## Changes from r2

User correction (verbatim): "when I add a retimer from the panel, once I have a motion analysis effect already, the motion analysis should disable itself since now control of the layer has the retimer. If I manually add an extra retimer, not by clicking the generate retimer in the panel, but as an effect on my own, that new retimer should work on top of the motion analysis and not disable it as you said."

1. Two kinds of Retimer. A plug-in-made Retimer (created by panel Create RIFE Retimer, Analyse, Reset, Frame Repair Create) takes control and Motion Align 2 is disabled (unchanged). A hand-added Retimer (Effects menu) is an extra effect: it works on top of Motion Align 2 and everything else, Motion Align 2 stays enabled, and the plug-ins and the panel never adopt, move, re-key, enable or disable it (D1).
2. Removed from r2: adoption (direction-aware `moveTo`, `adopt(l)`, `adoptPairedRetimer`, `kAdoptJs`), adoption before Effect Controls Analyse, "V11 as written", and the limitation note that a hand-added Retimer next to Motion Align 2 is switched at the next action. T1 no longer measures `moveTo` layouts for adoption.
3. How they are told apart (D1): the plug-in-made Retimer carries the effect instance name `RIFE Retimer (Shiftloom)`, written by the plug-in at creation. A hand-added Retimer keeps the AE default name (`Shiftloom RIFE Retimer`, with AE's numeric suffix when repeated). Position is not the marker. Identity = matchName `Shiftloom RIFE Retimer` AND that instance name.
4. Analyse, Create, Reset and the capture guard find only the named Retimer (anywhere on the layer) and reuse it; they never create a duplicate of it and never touch a hand-added one. `effect(l, rt, ...)` throws "Select a layer with one ... effect." on two Retimers, so every Retimer use in the bridge goes through a new non-throwing `retimerOf(l, create)` (T4, T6).
5. Engine to Interpolator sync (decisions 3, 4, 6) applies to the named Retimer only. The panel Interpolator picker edits the named Retimer when it exists, else the single Retimer on the layer (the plain manual retimer of decision 5).
6. Frame Repair Create RIFE Retimer follows the same rule (reuses only its own named Retimer; T6, T11).
7. T1 live AE probing and T19 in-app checks are owned by a "Desktop tester (low-cost model, full inline UI procedures)", not the Researcher (T1, T19; disposition 10). T2 stays a no-app Researcher fact task.
8. Tasks changed: T1, T4, T5, T6, T9, T10, T11, T15 (wording only), T17 (scope wording), T19 (V3, V5, V6, V11 rewritten, V13 added), D1, D2, D3, Overall DONE, dispositions 4 and 10. T2, T3, T7, T8, T12, T14, T16, T18 are unchanged.

Evidence (as r2): `docs/notes/ae-panel-retimer-sync-debug.md`, `ae-dock-error-text-debug.md`, `ae-retimer-s17-debug.md`, `ae-create-retimer-debug.md`, `ma2-rife-keys-ui-spec.md`, `ma2-render-timing-edits.md`, the r1 review, and the code at the lines named below (re-read against the current tree for r2). Paths are relative to the repo root. Abbreviations: panel.js = `after_effects/cep/panel.js`, index.html = `after_effects/cep/index.html`, bridge = `after_effects/cep/host/bridge.jsx` (r1 and its review sometimes dropped `host/`), MA = `after_effects_ma2/MotionAlign2AE.cpp`, ER = `after_effects_ma2/ExportRetime.inl`, PA = `after_effects_ma2/PanelAction.inl`, FR = `after_effects_fr/FrameRepairAE.cpp`, RT = `after_effects_fr/RetimeAE.inl`.

## The user's report and decisions

2026-12-17 report (verbatim):

> "If I change the engine in the panel, the retimer does not get updated. If I change the engine in the plugin nothing happens because the plugin's eye is off. If I press render timing I get an error, the engine does not get updated and the motion align 2 plugin stay enabled while shiftloom rife retimer stays as it was. If I am to control the plugins from the panel do that. If I have any layer selected that has any of the effects from shiftloom the panel should update automatically not asking for a read settings that anyway never works or apply settings that error out 99% of the time. If I change something manually on the plugin, like source frames on a retimer that should work normally without errors, unless there is a vram issue, and update the panel."

> "why do we need the motion align 2 to be enabled since it already did its work?"

> "there is no rendering bar when any of the engines is computing a frame, so the user has no idea"

Binding decisions (not re-asked):

1. The panel is a controller for the plug-ins. Selecting any layer that has a Shiftloom effect updates the panel automatically (no "Read settings" needed). Manual edits on the plug-in (for example Source frames on the Retimer) work without errors (barring VRAM) and update the panel.
2. Motion Align 2 is disabled whenever a plug-in-made RIFE Retimer exists on the layer; it has done its work. (r3 correction: a Retimer the user adds by hand is an extra effect and never disables Motion Align 2.)
3. 1a: engines the Retimer cannot use (FFmpeg, Warp / blend = Whole Frames, RIFE CPU) leave the Retimer's current Interpolator unchanged.
4. 2a: an engine change after Analyse switches the Retimer's Interpolator immediately and keeps the timing.
5. 3a: a hand-added Retimer alone on a layer (no Motion Align 2 analysis) works as a plain manual retimer.
6. Picking Automatic engine leaves the Retimer's Interpolator unchanged.
7. REMOVE the "Render timing" button from the panel, with its UI and any now-dead panel/bridge wiring; keep anything else still used.
8. Visible progress (bar / percent) while any engine is computing a frame.
9. (r3, user 2026-12-17) A hand-added Retimer works on top of Motion Align 2 and leaves it enabled; the plug-ins and panel never adopt, move, re-key, enable or disable it. Create / Analyse / Reset reuse only the plug-in-made Retimer.

Standing rules: keep features minimal; additions must not rewrite unrelated behaviour; no edge-case work beyond the review's findings; no tests written (live in-app verification only); no size caps.

## What changes on screen

- Select a layer with any Shiftloom effect: the panel fills itself within about 2 s and, when the layer is new to the panel, shows the tab of an effect that is on it. Clicking a tab whose effect is not on the layer stays on that tab and offers Add / Connect. "Read settings", "Apply settings" and "Render timing" are gone.
- Change Engine, Analysis, Target, Cuts, Whole frames, Hold, Mask in the panel: written to the effect at once. Changing Engine also sets the plug-in-made Retimer's Interpolator (D2). The RIFE Retimer tab has an Interpolator picker (plug-in-made Retimer when it exists, else the single Retimer); tabs 0 and 1 show a one-line "Retimer: <name>" caption when a plug-in-made Retimer exists.
- Change an effect by hand (Engine in Motion Align 2 or Frame Repair, Interpolator, Source frame keys, the eye): the plug-in-made Retimer follows where D2 says so and the panel follows within about 2 s. A failed action no longer freezes the refresh.
- A Retimer added by hand renders without the host-error loop, works alone as a plain retimer, and works on top of Motion Align 2 without disabling it; nothing in the plug-ins or panel adopts, moves or switches it.
- While the Retimer computes an interpolated frame the panel shows "Interpolating frame N · <engine>" with a moving bar; Analyse and Generate keep their percent bar.

## Design

### D1 Plug-in-made vs hand-added Retimer (r3)

- Marker. The plug-in-made ("own") Retimer has the AE effect instance name `RIFE Retimer (Shiftloom)` (constant `kOwnRetimerName`, one per language: ExtendScript `ownName` in the bridge, `kOwnRetimerName` in ER and RT-side native scripts). Every code path that creates a Retimer sets it right after `addProperty` (`r.name = ownName`): bridge `retimerOf(l, true)` (panel Create, no-analysis Create, Frame Repair `exportRepairs`) and the ER create branch. A hand-added Retimer keeps the AE default instance name (`Shiftloom RIFE Retimer`, numbered when repeated), so it never matches. Chosen over a hidden parameter value because it needs no new parameter or `PF_Cmd` handling, is saved with the project, survives `moveTo`, undo and reorder, and is readable from ExtendScript with `fx(i).name`. Chosen over the position rule ("directly above Motion Align 2") because a hand-added Retimer can land exactly there (T1 b measures where the Effects menu puts it), and because the user can move the own Retimer. T1 (c) confirms the rename persists. A user who renames an own Retimer by hand makes it an extra effect; that is accepted (no old-project or edge-case work).
- Lookup, written once per language. Bridge `retimerOf(l, create)`: scan `ADBE Effect Parade` for matchName `Shiftloom RIFE Retimer`; return the one with `name === ownName`; if none and `create`, `addProperty`, set the name (and the fps rule `effect()` has today); if none and not `create`, return null. Never throws on several Retimers. `shownRetimer(l)` = `retimerOf(l,false)`, else the single Retimer on the layer when exactly one exists and the layer has no Motion Align 2 (the plain manual retimer of decision 5), else null. Native/ExtendScript text in ER and MA uses the same scan (`name === own`).
- Who acts on which. Analyse, Create RIFE Retimer, Reset to analysis, the capture guard `setPairedRetimerEnabled`, the Engine to Interpolator sync (D2) and the panel Interpolator picker act on `retimerOf(l,false)` (own Retimer) only; when there is none they create one (Analyse, Create, Reset) or do nothing (guard, sync). The panel Interpolator picker and the Retimer tab's Source frame / Set frame key controls act on `shownRetimer(l)`. A hand-added Retimer next to an own Retimer is edited in Effect Controls only; the panel shows the own one.
- Enabled state, enforced only when the own Retimer exists: at the end of Analyse, Create RIFE Retimer and Reset to analysis the own Retimer is enabled and Motion Align 2 is disabled (decision 2; already the end state of `exportRetime`, ER `fx(idx).enabled=false` / `fx(idx+1).enabled=false`). During the capture inside Analyse the guard (`setPairedRetimerEnabled`, MA:2463, disarmed at MA:3336) disables the own Retimer and restores it. No code path changes the `enabled` flag, position, keys or parameters of a hand-added Retimer, and nothing sets Motion Align 2 disabled because a hand-added Retimer exists.
- Adjacency. Creation still puts the own Retimer directly above Motion Align 2 (ER `r.moveTo(idx)`, existing). The adjacency rule stays only where native code already needs it (`directMovie` MA:1386 allows a disabled paired Retimer at index 0 above Motion Align 2 at index 1 when the layer has two effects); nothing moves a Retimer to restore adjacency (adoption is removed). If the user moves the own Retimer, ER and the guard still find it by name; `directMovie` keeps its existing refusal text for layouts it does not allow. Known and unchanged: Follow RIFE Analyse refuses ("needs one movie on Source with no masks or other effects") while an extra enabled hand-added Retimer sits on the layer; the user disables it first. No change is made for this.
- Alone: a hand-added Retimer without Motion Align 2 is a plain manual retimer (decision 5): the panel shows it on selection (`shownRetimer`), edits to it write nothing but the user's own control changes. Duplicates of Motion Align 2 or Frame Repair stay unsupported ("Select a layer with one <name> effect." stays in `effect()` for those two names only).

### D2 Engine mapping (decisions 3, 4, 6; applies to the own Retimer only)

Motion Align 2 Engine popup (MA:590, `MotionAlign2AE.h:63`): 1 Automatic, 2 RIFE CPU, 3 RIFE CUDA, 4 Whole Frames, 5 FFmpeg, 6 GIMM-VFI, 7 BiM-VFI. Retimer Interpolator = param 8, `RIFE|GIMM-VFI|BiM-VFI` (RT:72-80).

| Motion Align 2 Engine | Retimer Interpolator |
| --- | --- |
| RIFE CUDA (3) | 1 RIFE |
| GIMM-VFI (6) | 2 GIMM-VFI |
| BiM-VFI (7) | 3 BiM-VFI |
| Automatic (1), RIFE CPU (2), Whole Frames (4), FFmpeg (5) | unchanged (decisions 3 and 6) |

Frame Repair Engine popup (`FFmpeg|RIFE CPU|RIFE CUDA|GIMM-VFI|BiM-VFI`, FR ~2362-2369, panel tab 1): RIFE CUDA to 1, GIMM-VFI to 2, BiM-VFI to 3, FFmpeg and RIFE CPU unchanged. Written to the own Retimer only (D1); a hand-added Retimer is never written. One mapping function per language: native `retimerInterpolatorFor(int sampling)` (returns 0 for unchanged) used by Motion Align 2 and, by value, Frame Repair; bridge `interpolatorFor(tab, value)`. `exportRetime` today maps everything unmapped to 1 (ER lines 10-15); it changes to "unchanged when 0" (decisions 3, 6).

### D3 How effect edits reach the panel

The dock polls `stamp()` (bridge:196-198 = `compId:layerId:app.project.revision`) every 1.5 s (panel.js:405-415). Whether `app.project.revision` changes on Effect Controls edits is unverified (T1 a). Two outcomes, both specified:

- Outcome A (revision changes on parameter edits, keyframe edits and the eye toggle): `stamp()` stays; only the `editing` lock goes.
- Outcome B (otherwise, for any kind): `stamp()` appends `:<n>`, an unsigned integer hash of a content signature of the selected layer's Shiftloom effects. Read ONLY these explicit parameter indices (no type-guessing, no frame reads, no native call): Motion Align 2 `1, 5, 6, 7, 8, 9, 10, 11, 16, 17, 18, 19` (the indices `settings()` bridge:88-113 reads); Frame Repair `1, 7`; Retimer `1..8` (verified against T1 d before use) for each Retimer instance; plus each effect's `enabled` (every Retimer on the layer, own or hand-added, is signed, so Effect Controls edits to a hand-added one also refresh the panel) and each of those properties' `numKeys`. A keyed property contributes its `value` (evaluated at `comp.time`) only when `comp.time` equals the time of the previous stamp call, so playback and scrubbing never change the stamp. `panel.js:412` accepts it only after the regex becomes `/^(none|[0-9]+:[0-9]+:[0-9]+(:[0-9]+)?)$/` (mandatory under B). The 1.5 s poll stays; no AE-to-panel push. Changing it must not happen while `job` runs (existing `job?"busy":stamp()`).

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
7. Verification gate: T19, in-app checks V1 to V13, one at a time.
8. Integration: the orchestrator records evidence; push or release only on the user's say.

If T18 fails to compile, the fix is a new implementation task (and a review of that fix diff within the three-round limit), then a new T18; the agent never rebuilds from scratch on its own. Nuke is out of scope; no task touches `framerepair/`, `engine/perf/` or `nuke/`.

## Rules copied into every brief

AGENTS.md binding rules go into each brief in full. Build rules: one build at a time per machine; before any build the agent runs the process check and confirms no agent is building. Kamino-3: `Get-Process cargo,rustc,zig,cmake,MSBuild,cl,link,ninja,PiPLtool -ErrorAction SilentlyContinue` (the repo `Assert-NoOtherBuild`, `scripts/windows/_common.ps1:25`, checks cargo, rustc, cmake, MSBuild, cl, link; the brief's check adds zig, ninja, PiPLtool). This Linux host, only if something would build here: `pgrep -a 'cargo|rustc|zig|cmake|msbuild|build-appimage|build-motion-align'`. A failed build stops the agent, which reports the exact error and never changes flags, linker settings or scripts, nor restarts the build; 15-minute ceiling for any build and any wait; no background watcher or `tail -F`; every non-build command under 1 minute. No tests, fixtures or probes. No edge-case work. Minimal surface. Search only inside the repo (Kamino-3 is read only through `ssh nick@kamino-3` for installed files, scripts or logs). Every committing brief says: DO NOT `git push`; commit only your own paths with `GIT_EDITOR=true git commit -m "<message>" -- <paths>`; use the commit trailer the session's attribution reminder gives, no model name is written into this plan. A conflicting or unclear instruction means stop and report. Implementers do not debug unknown causes in place (stop, report, a separate debug task follows). Testing briefs carry Block A (T19).

## Tasks

### Prerequisites

- [ ] **T1: AE facts that decide D1, D3 and the install path** (gate: debug / facts)
  - Owner: Desktop tester (low-cost model, full inline UI procedures; the T1 brief carries Block A in full), using `aftereffectsmcp` for read-only ExtendScript and `windows-mcp` for the mouse edits on Kamino-3. Fact gathering only; it edits no plug-in or repo file. (r3: this resolves the r2 role conflict with AGENTS.md "Researcher never does app testing"; see disposition 10.)
  - Purpose: record five facts, nothing else.
  - Scope: a copy of an existing test comp (no special fixtures). One in-app check, about 15 minutes. Block A (T19) is pasted into the brief.
  - Inputs: this plan.
  - Actions:
    - [ ] (a) Read `app.project.revision`; edit a Retimer Source frame in Effect Controls with the mouse; read it again; three times. Repeat for: Retimer Interpolator change, Motion Align 2 Engine change, Frame Repair Engine change, the eye toggle of an effect, a key added with the stopwatch. Record changed yes/no per edit kind. Do the Retimer rows with both a named and an unnamed Retimer on the layer.
    - [ ] (b) On a layer with Motion Align 2 apply "Shiftloom RIFE Retimer" from the Effect menu; record whether it lands above or below Motion Align 2 (`ADBE Effect Parade` order and `matchName`), and its default instance name (`fx(i).name`); apply a second one and record its name.
    - [ ] (c) In an undo group on a throw-away copy: add an effect through ExtendScript `addProperty("Shiftloom RIFE Retimer")`, set `r.name = "RIFE Retimer (Shiftloom)"`, read it back; confirm `matchName` is unchanged, the name survives `r.moveTo(n)`, an Undo and Redo, and a render of one frame. Confirm a second Retimer added from the menu keeps its own default name. Record that `r(3)` keys and `r(8)` survive `moveTo` (still needed by ER create).
    - [ ] (d) List for Motion Align 2, Frame Repair and the Retimer: `numProperties`, and each index's `matchName` and `propertyValueType`, to confirm the D3 index lists (MA2 `1,5,6,7,8,9,10,11,16,17,18,19`, FR `1,7`, RT `1..8`).
    - [ ] (e) Read-only via `ssh nick@kamino-3`: from `D:\ShiftloomBuild\fix89\build.ps1` list the CMake targets it builds (is `ShiftloomRetimeAE` among them); from `D:\ShiftloomBuild\aeinst-run.ps1` list which files it copies into the CEP extension folders (are `index.html` and `panel.css` among them) and whether it refuses while `AfterFX` runs.
  - Verification and owner: the independent reviewer of T17 checks that each of (a) to (e) has a recorded answer with the numbers read.
  - Evidence: `docs/notes/ae-panel-controller-facts.md` (observations only), committed with `GIT_EDITOR=true git commit -m "docs: AE panel controller facts" -- docs/notes/ae-panel-controller-facts.md`.
  - DONE: (a) per edit kind, (b), (c), (d) and (e) answered with the values read; the app was not closed while anything ran.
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

- [ ] **T4: bridge: inspect reads the whole layer; present / syncRetimer / retimerOf; no Read step** (gate: implementation)
  - Owner: Implementer (small). Same file as T3, after it.
  - Purpose: with any layer selected one `inspect` fills the panel from every Shiftloom effect on the layer and keeps tabs usable.
  - Scope: `bridge.jsx`: `effect()` (:34), `recoverSelection` (:50), `snapshot()` (:68), `settings()` (:88), `readTiming()` (:514), `finish()` (:244 after T3), `call()` inspect/read head (:281-309), the "Read settings" strings at :189, :206, :270, :289, :302.
  - Inputs: T1 (b, c); D1.
  - Actions:
    - [ ] Add `ownName`, `retimerOf(l,create)` and `shownRetimer(l)` per D1; `effect()` keeps its duplicate refusal for Motion Align 2 and Frame Repair only and is no longer called with the Retimer name (`effect(l,rt,...)` at :42 moves into `retimerOf`, including the fps rule). Replace every other Retimer lookup in the bridge (`readTiming` :514, `settings`, `snapshot`, the Retimer-tab actions, `connect` for tab 2) by `shownRetimer` (read) or `retimerOf` (write paths in T6).
    - [ ] `present(l)` returns which of Motion Align 2 / Frame Repair / Retimer exist (use `effect(l,name,false,true)` for the first two, `shownRetimer(l)` for the Retimer); `state.present=[...]`.
    - [ ] `syncRetimer(l)` sets `state.retimer` (true when `shownRetimer(l)` exists), `state.retimerOwn` (true when the own Retimer exists) and `state.interp=r(8).value` when `r.numProperties>=8`, else `state.retimer=false`. Called from `inspect`, from the actions of T6 (`engine`, `interp`) and from `finish()` for jobs 2, 3, 11 (after the native job, so a Retimer just created by Analyse or Create shows up; `finish()` today re-reads settings only for 2, 9 (removed), 10 and does not set `state.retimer`).
    - [ ] In `call`, capture `var prevLayer=state.layer;` BEFORE `state={tab:tab,...}` is reset. For `inspect`: keep the requested tab when `prevLayer===l.id` (an absent effect shows "Click Add / Connect to apply <effect>."); when the layer changed and the requested tab's effect is absent, use the first present of Motion Align, Frame Repair, RIFE Retimer; if none is present show the same Add / Connect message for the requested tab. Tab clicks therefore never snap back.
    - [ ] Replace `read`: `inspect` is the only read; delete `recoverSelection` and the `action==="read"` path; `connect` keeps working (it creates the effect and reads it).
    - [ ] Replace the five "Read settings" messages with "Select one footage layer." (:189, :289), "Selection changed. Try again." (:206, :270, :302).
  - Verification and owner: reviewer reads diff; V1, V3, V12.
  - Evidence: commit with only bridge.jsx.
  - DONE: `inspect` on a layer with only a Retimer returns tab 2 with timing; on a layer with Motion Align 2 and an own Retimer returns the requested tab with `interp`, `retimer` and `retimerOwn` set; on a layer with Motion Align 2, an own Retimer and a hand-added Retimer returns the own one and does not throw; clicking tab 1 or 2 on a layer without that effect stays on that tab; no reference to `recoverSelection` or `read` remains.
  - FAIL: any write to an effect or the layer on `inspect`; a throw because two Retimers exist; a thrown error replaces the whole state because one effect is missing.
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
    - [ ] Add `<select id="interp">` with options `1 RIFE`, `2 GIMM-VFI`, `3 BiM-VFI` in the tab-2 section, and a read-only caption `<small id="retimerUses">` under Engine on tabs 0 and 1; `render()` sets `$("interp").value=data.interp`, shows the caption ("Retimer: GIMM-VFI") only when `data.retimerOwn` (a plug-in-made Retimer follows Engine; a hand-added one does not).
    - [ ] `onchange` of `#engine` calls `invoke("engine")`; `#interp` calls `invoke("interp")`. `render(data,"engine")` keeps the VRAM warning: if `!data.error && !data.notice && engineRed(engineName())` call `message(WARN+name+".")` (today :236 only restores it for `inspect`/`read`).
    - [ ] `onchange` of `#target`, `#analysis`, `#maskLayer`, `#maskChannel`, `#cuts`, `#whole`, `#hold`, `#at` runs `invoke("apply")` after a 400 ms pause with no further change, skipped while `locked`. Skip it when tab 0 and `Number($("analysis").value)===6` and `Number($("maskLayer").value)===0` (status: "Choose a mask layer.") so Custom Mask does not error before a mask layer is picked. Clear the pending timer at the start of every `invoke()` and on tab change.
    - [ ] A refusal stays on the status line (existing `kept` logic :228-231 stays).
  - Verification and owner: reviewer reads diff; V1, V2, V8.
  - Evidence: commit with only panel.js and index.html.
  - DONE: no reference to `editing` or the removed buttons; engine and interpolator selects call the new actions; after a deliberately failing action (Analyse with no Target) the panel still follows a later selection change within about 2 s; Custom Mask shows no error until a mask layer is chosen.
  - FAIL: the refresh overwrites a field that has focus; a control applies while a job runs; a pending apply fires after Analyse or a tab click.
  - Next gate: T6.

- [ ] **T6: bridge: engine / interp actions, own-Retimer reuse, Frame Repair Create** (gate: implementation)
  - Owner: Implementer (small). Same file as T3 and T4, after them.
  - Purpose: panel edits write the own Retimer (decisions 3, 4, 5, 6, 9); Create and Reset never touch a hand-added Retimer.
  - Scope: `bridge.jsx` `call()` action chain (:310-356 after T3), `apply()` (:145-151), `exportRepairs` (:424-445), `finish()` (:244-264).
  - Inputs: T1 (b, c), D1, D2; T4 (`retimerOf`, `shownRetimer`, `syncRetimer`).
  - Actions:
    - [ ] `interpolatorFor(tab,value)`: tab 0: 3 to 1, 6 to 2, 7 to 3, else 0; tab 1: 3 to 1, 4 to 2, 5 to 3, else 0.
    - [ ] `engine` action (tab 0 or 1, no job): write `f(a?9:1)` with `input.engine`; `r=retimerOf(l,false)` (own only); if `r` exists and `interpolatorFor` is non-zero, write `r(8)`; never touch Mode, keys, fps, `enabled` or position; a hand-added Retimer is never written; then `settings(l,f)` and `syncRetimer(l)` (no native `queue`). One undo group "Shiftloom" (existing wrapper).
    - [ ] `interp` action (tab 2): `r=shownRetimer(l)` (own when it exists, else the single manual Retimer); write `r(8)` from `input.value`, then `syncRetimer(l)`.
    - [ ] Actions 2 (Analyse), 3 (Create) and 11 (Reset): no adoption, no `moveTo`, no change of any hand-added Retimer. `queue(...)` stays as today (index of Motion Align 2 at queue time; the existing index-changed check in `request()` stays). The native side (T9) reuses or creates the own Retimer. `finish()` calls `syncRetimer(l)` for jobs 2, 3, 11.
    - [ ] `export` on tab 0 with `state.rows.length===0` (no analysis): do not queue native action 3; `retimerOf(l,true)` creates or reuses the own Retimer (name set, fps set), `state.tab=2`, `readTiming`, message "Retimer added. Edit its Source frame keys or run Analyse for timing." (decision 5). A hand-added Retimer already on the layer is left as it is; the new own one is added next to it.
    - [ ] `exportRepairs` (Frame Repair "Create RIFE Retimer"): `retimerOf(l,true)` (reuse the own Retimer, else create and name it) instead of `fx.addProperty(rt)`; no adoption or move (Frame Repair has no adjacency rule); write `r(8)` only when `interpolatorFor(1,eng)` is non-zero (today `eng===4?2:(eng===5?3:1)`, line ~439, overwrites with 1 for FFmpeg / RIFE CPU). If the own Retimer already holds Source-frame timing (Mode 2 with keys) refuse with "This layer's RIFE Retimer already holds timing. Use it from the RIFE Retimer tab." (planner resolution: one own Retimer cannot be both timing and repair spans).
  - Verification and owner: reviewer reads diff; V3, V5, V6, V11, V13.
  - Evidence: commit with only bridge.jsx.
  - DONE: panel Engine change on a layer with an own Retimer sets `r(8)` per D2 and leaves Mode, keys, fps, enabled flags and a hand-added Retimer untouched; Create RIFE Retimer on a layer with no analysis no longer reports "Analyze before creating a retimer."; Create never adds a second own Retimer and never modifies a hand-added one.
  - FAIL: Mode, Source frame keys, fps, enabled flag or position of any Retimer change on an `engine` action; any code path writes to a Retimer whose name is not `ownName` (other than the user-driven `interp` / key controls on `shownRetimer` of a Retimer-alone layer); `moveTo` or `enabled=` applied to a hand-added Retimer.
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

- [ ] **T9: ExportRetime: reuse only the own Retimer; Interpolator mapping per D2** (gate: implementation)
  - Owner: Implementer (hard). Same implementer.
  - Purpose: Analyse, Create and Reset never add a second own Retimer, never touch a hand-added one, keep the Interpolator for engines the Retimer cannot render, end in the D1 enabled state.
  - Scope: `ExportRetime.inl` only: the sampling-to-model code (ER lines 10-15), the script text (reuse / create / `!upd` early return ER script lines).
  - Inputs: D1, D2, T1 (b, c).
  - Actions:
    - [ ] Add `int retimerInterpolatorFor(int sampling)`: 3 to 1, 6 to 2, 7 to 3, else 0 (declared where MA and FR can include it; T10 and T11 use it). Replace the inline map.
    - [ ] In the script, replace the position test `fx(idx-1).matchName===name` (`reuse`, `!upd` early return) by a scan for the own Retimer: matchName `Shiftloom RIFE Retimer` AND `.name==="RIFE Retimer (Shiftloom)"` anywhere on the layer (first match, `kOwnRetimerName` constant in ER). Motion Align 2 is still located by `idx` / matchName (existing check). No adoption, no extra `moveTo` beyond the existing create-branch `r.moveTo(idx)`.
    - [ ] Create branch: after `fx.addProperty(name)` set `r.name = ownName`; keep `r.moveTo(idx)` and `fx(idx+1).enabled=false` (Motion Align 2 is at idx+1 after the move). Reuse branch and `!upd` early return: own Retimer `enabled=true`, Motion Align 2 `enabled=false`, no key writes in the early return. Locate Motion Align 2 again by matchName after any move; do not assume `idx+1`.
    - [ ] Move the `!upd` early return inside `app.beginUndoGroup(...)` / `try { ... } finally { app.endUndoGroup(); }`.
    - [ ] Write `r(8)` only when the model is non-zero in both the create and reuse branches; the create branch keeps the effect default (1) when it is 0.
    - [ ] No path reads or writes a Retimer whose name is not the own name.
  - Verification and owner: reviewer reads diff; V5, V6, V11, V13.
  - Evidence: commit with only ER.
  - DONE (source): the behaviours exist; the helper is declared for MA / FR; a layer holding only a hand-added Retimer plus Motion Align 2 gets a new own Retimer and the hand-added one is unchanged.
  - FAIL: a second own Retimer can still be created when one exists; the reuse branch changes `r(8)` for an unmapped engine; the script matches on position alone or on matchName alone; any hand-added Retimer is moved, keyed or enabled/disabled.
  - Next gate: T10.

- [ ] **T10: Motion Align 2: Engine edit updates the own Retimer; capture guard by name** (gate: implementation)
  - Owner: Implementer (hard).
  - Purpose: "If I change the engine in the plugin nothing happens" (the eye being off must not matter); hand-added Retimers are ignored by the guard.
  - Scope: MA `paramsSetup` MA:590, `userChangedParam` MA:3824-3870, new `setPairedRetimerInterpolator` next to `setPairedRetimerEnabled` (MA:2293), and the script text of `setPairedRetimerEnabled` (MA:2299-2325).
  - Inputs: T9 (`retimerInterpolatorFor`, `kOwnRetimerName`), D1, D2.
  - Actions:
    - [ ] `MotionAlign2AE.cpp:590`: change the Engine popup to `supervised = true`, so AE sends `PF_Cmd_USER_CHANGED_PARAM` for it (`PF_ParamFlag_SUPERVISE`, `AE_Effect.h` ~471-473, 1197-1203). Without this the handler never runs (review finding 1).
    - [ ] In `userChangedParam` add a branch for `ux->param_index == ma2::kParamSampling` before the generic tail: read `params[ma2::kParamSampling]->u.pd.value`, map it, and when non-zero call `setPairedRetimerInterpolator`; do not `return` before the generic tail. `setPairedRetimerInterpolator` finds the own Retimer (matchName and name, anywhere on the layer), sets `r(8)`, returns "0"/"1" like `setPairedRetimerEnabled`; no own Retimer is not an error (a hand-added one is not touched); a failure uses `setMessage(out, ...)` like the Export branch.
    - [ ] `setPairedRetimerEnabled`: in its script replace `var r=fx(idx-1); if(r.matchName!=="Shiftloom RIFE Retimer"||r.enabled===on)return "0";` by a scan for the own Retimer by matchName and name; return "0" when none or already in the requested state. The enabled flag of a hand-added Retimer directly above Motion Align 2 is never touched by Analyse. (The native `directMovie` probe MA:1386-1420 is unchanged.)
    - [ ] No adoption and no `moveTo` anywhere in MA.
  - Verification and owner: reviewer reads diff; V6, V11, V13.
  - Evidence: commit with only MA.
  - DONE (source): Engine is supervised; the branch exists; the guard acts on the own Retimer only; no Mode, key, enabled-flag or position change happens in the Engine branch.
  - FAIL: the branch throws on a layer without an own Retimer; the branch runs `analyseNow`; the guard disables a hand-added Retimer.
  - Next gate: T11.

- [ ] **T11: Frame Repair: Engine edit updates the Retimer** (gate: implementation)
  - Owner: Implementer (hard). Same implementer.
  - Purpose: the same behaviour for Frame Repair Effect Controls (review finding 7; r1 scoped it out on a false premise), own Retimer only.
  - Scope: FR Engine param definition (FR:~2362-2370, flags today `CANNOT_TIME_VARY` only), `userChangedParam` (FR:2471), the existing owner lookup `dock::buttonOwner(in, ae::kEffectName, ae::kParamEngine)` (FR:1276) and `storage::script` use (FR:1261, :2573); `PanelHost.inl` is already included (FR:132).
  - Inputs: T9 (`retimerInterpolatorFor` by value, `kOwnRetimerName`), D1, D2.
  - Actions:
    - [ ] Add `PF_ParamFlag_SUPERVISE` to the Engine param flags.
    - [ ] In `userChangedParam`, add a `ae::kParamEngine` branch: map the Frame Repair engine (3 to 1, 4 to 2, 5 to 3, else 0) and, when non-zero and the layer has an own Retimer (matchName and name `kOwnRetimerName`; a hand-added Retimer is never written), set `r(8)` with the same `AEGP_ExecuteScript` pattern as MA's helper (the layer / comp identity from the existing owner lookup; the implementer verifies from FR:1261-1290 that it yields layer and comp ids, else stops and reports).
    - [ ] Failure text uses `setMessage(out, ...)`; the existing Analyse / Generate branches are untouched.
  - Verification and owner: reviewer reads diff; V6.
  - Evidence: commit with only FR.
  - DONE (source): the branch exists; no key or enabled change.
  - FAIL: the branch throws on a layer without an own Retimer; it writes a hand-added Retimer.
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
  - Scope: `panel.js` (`progress()` :251, status line, `#monitor` handling, a 400 ms timer next to the poll :405-415); `bridge.jsx` `snapshot()` (:68-79; the status file is per machine, not per Retimer, so own and hand-added Retimers both show it); `index.html:46` (`#monitor` contains `#percent` and `#cancel`).
  - Inputs: T14, D4.
  - Actions:
    - [ ] `snapshot()` adds `state.retimerStatus` only when `$.getenv("LOCALAPPDATA")` is non-empty (same guard as :75-78): `local ? local+"\\ShiftloomPlugins\\logs\\retimer-status.txt" : ""`.
    - [ ] A 400 ms timer runs only while `!document.hidden && state.retimer && !locked` (`state.retimer` is true for any Retimer shown, own or hand-added); it reads the file with `window.cep.fs.readFile` (as the job `.progress` read, panel.js:298) and ignores read errors and empty or unparsable content.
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
  - Purpose: review the diff of T3 to T16 against every DONE / FAIL line and decisions 1 to 9; confirm no code path moves, re-keys, enables or disables a Retimer whose name is not the own name.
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

- [ ] **T19: in-app verification V1 to V13** (gate: verification and integration)
  - Owner: Desktop tester (low-cost model, full inline UI procedures; `aftereffectsmcp` + `windows-mcp` on Kamino-3). The orchestrator writes the brief; the brief carries Block A inline (below), not as a link. A brief missing any part of Block A means no test starts.
  - Purpose: observe each decision on the freshly installed plug-ins.
  - Scope: a copy of an existing test comp only, no fixtures; one in-app check at a time, about 15 minutes; testers fix nothing; observations are written as on-screen behaviour with screenshot paths; the panel screenshots are looked at for cropped or hidden UI.
  - Inputs: T18 DONE.
  - **Block A (paste verbatim into every T1 and T19 brief):** How to exit After Effects: only when no Analyse, render, Generate or RIFE job is running and no progress bar is visible, use File > Exit (Ctrl+Q); if "Save changes?" appears click "Don't Save"; never Task Manager and never kill the process. How to close dialog boxes: click the X at the top right of the dialog, or press Esc. How to accept a dialog: click OK, Yes or Continue, or press Enter. How to reject: click Cancel or No, or press Esc; prefer rejecting anything that saves, deletes or overwrites. How to use the mouse for things you cannot control another way (`windows-mcp`): take a Snapshot, find the pixel position of the control in the screenshot, Click at x,y; a double-click is two clicks in a row; Drag from x1,y1 to x2,y2; Scroll at x,y; Type for text; Shortcut for key combinations; look again after every click. NEVER close, quit, kill or crash the app while any generation has been sent to ComfyUI or any task is running. All tasks must have either finished or stalled. Even for a stalled task, stop and ask the orchestrator first; the orchestrator asks the user; the app is closed only after the user answers. The app's own job list showing nothing running is not proof that a ComfyUI generation finished.
  - Actions (checks, each names the quote it answers):
    - [ ] V1 "has any of the effects ... update automatically": select a layer with only Motion Align 2, one with only a Retimer, one with only Frame Repair, one with Motion Align 2 and a Retimer: the panel fills and shows the matching tab without any button.
    - [ ] V2 "not asking for a read settings ... or apply settings": the Read settings and Apply settings buttons are absent; change Analysis, Target, Cuts in the panel and Effect Controls shows it with no error; choose Custom Mask: no error until a mask layer is picked.
    - [ ] V3 decision 5 (3a): apply a Retimer by hand from the Effects menu to a plain layer (no analysis, no Motion Align 2): it shows in the panel Timing tab, its enabled flag, position and name are unchanged by selecting the layer; type a Source frame, press Set frame key: the viewer shows the frame, no dialog; the Interpolator picker changes the effect's Interpolator.
    - [ ] V4 decision 7: the Render timing button is absent on every tab; nothing else on the panel moved or disappeared (Analyse, Create RIFE Retimer, Reset to analysis, Storage present).
    - [ ] V5 decision 2: Analyse a layer with only Motion Align 2: the own Retimer (name `RIFE Retimer (Shiftloom)`) exists directly above, enabled, Motion Align 2 disabled; press Create RIFE Retimer and Reset to analysis again: still one own Retimer.
    - [ ] V6 decisions 3, 4, 6: on an analysed layer set Engine to GIMM-VFI in the panel: Retimer Interpolator shows GIMM-VFI, keys unchanged; BiM-VFI; RIFE CUDA; then FFmpeg, RIFE CPU, Whole Frames and Automatic each leave the Interpolator as it was. With the Motion Align 2 eye OFF, change Engine in Effect Controls: the Interpolator follows and the panel shows it. Repeat once with the Frame Repair Engine in Effect Controls and the panel. Add a second Retimer by hand first: its Interpolator never changes in any of these steps.
    - [ ] V7 "If I change something manually on the plugin ... update the panel": edit Retimer Source frame, Interpolator, add a key, toggle an eye, change Motion Align 2 Engine in Effect Controls: the panel reflects each within about 2 s (also the result record for T7).
    - [ ] V8 after a deliberately failed action (Analyse with no Target) select another layer and back: the panel still updates.
    - [ ] V9 Retimer edits render without a dialog (except a real VRAM refusal) and `retimer-ae.log` (read through `ssh nick@kamino-3`) has no new `host error 517` line.
    - [ ] V10 decision 8: pick a GIMM-VFI or BiM-VFI Retimer frame that is not cached: the status line shows "Interpolating frame N · <engine>" with a moving bar, then returns to ready; during Analyse the percent bar still works; note in AE whether a progress indicator also appears (only if T14 called `PF_PROGRESS`).
    - [ ] V11 hand-added extra Retimer stays extra (user correction, decision 9): on a layer with an enabled Motion Align 2 add a Retimer by hand from the Effects menu, once above and once below Motion Align 2 (and once directly above it): Motion Align 2 stays enabled, the hand-added Retimer works on top (its Source frame edit changes the viewer), the panel shows it as the layer's Retimer with no error, and its position, enabled flag, keys and name stay as they were after selecting the layer and after pressing panel Engine changes. Then press Analyse in the panel and Analyse in Effect Controls: an own Retimer `RIFE Retimer (Shiftloom)` is created directly above Motion Align 2 (exactly one own, never a duplicate on the second Analyse), Motion Align 2 is disabled by the own Retimer, and the hand-added Retimer is untouched (same name, position relative to the others, enabled flag, keys). (If Follow RIFE is selected and the extra enabled Retimer makes Analyse refuse with the existing "needs one movie on Source with no masks or other effects", disable the extra one by hand and retry; record it.)
    - [ ] V12 on a layer with only Motion Align 2, click the Frame Repair and RIFE Retimer tabs: the panel stays on the clicked tab and offers Add / Connect.
    - [ ] V13 own vs extra with both present: on an analysed layer (own Retimer, Motion Align 2 disabled) add a hand-added Retimer by hand: Motion Align 2 stays as it was (disabled), nothing else changes; the panel RIFE Retimer tab shows and edits the own Retimer (Interpolator picker changes the own one only); Frame Repair Create RIFE Retimer on a layer with a Frame Repair effect reuses the own Retimer and never the hand-added one.
  - Verification and owner: the Desktop tester's observations are checked by the independent reviewer of T17 reading the evidence (the Desktop tester does not mark its own result DONE).
  - Evidence: observations and screenshot paths per V; build log from T18; log files read through `ssh nick@kamino-3` read-only.
  - DONE: every V recorded PASS with evidence. A V not run or blocked stays BLOCKED / INCOMPLETE naming the missing gate; nothing is faked.
  - FAIL: any V fails, a dialog error appears on a Retimer manual edit without a VRAM cause, or the app is closed while a task runs. A failure becomes a bug-fix task under the fix-straight-away rule (a separate debug first if the cause is unknown), then a new review and build.
  - Next gate: integration; one consolidated report to the user.

## Overall DONE

All of T1 to T19 DONE (there is no T13; numbering skips it), T17 approved, no FAIL / BLOCKED / INCOMPLETE left. A passing build alone does not meet DONE. Not covered: old-project migration (own Retimers made before r3 carry the default name and count as hand-added), duplicate Motion Align 2 or Frame Repair, a user who renames the own Retimer by hand, Follow RIFE Analyse while an extra enabled Retimer sits on the layer (existing refusal).

## Review dispositions (r1 review; rows 4 and 10 updated in r3)

| # | Finding (r1 review) | Disposition | Reason | Where applied |
| --- | --- | --- | --- | --- |
| 1 | `kParamSampling` has no `PF_ParamFlag_SUPERVISE`, `userChangedParam` never runs | Accepted | Verified: MA:590 passes `supervised=false` to `popup`; the lambda adds the flag only when true (MA:519-531) | T10 first action (MA:590); D5 not affected |
| 2 | Build targets (`ShiftloomRetimeAE`), `index.html` not installed, host-local scripts unverified, process check lacks cargo / rustc | Accepted | Verified: `install-ae.ps1:20-21,31` copy only bridge.jsx and panel.js; `build-ae.ps1:19` builds four targets incl. ShiftloomRetimeAE; `_common.ps1:25` checks cargo, rustc | T16 (install script, plus host script if T1 e says so), T18 (four targets, AfterFX closed precondition), T1 (e), "Rules copied" process check. The user-specified host scripts `fix89\build.ps1` and `aeinst-run.ps1` are kept as the commands, with T1 (e) verifying they match the repo scripts |
| 3 | Outcome B regex rejects the stamp, throws on non-value rows, fires `inspect` during playback | Accepted | Verified regex at panel.js:412; MA2 has 46 params with buttons / arbitrary data / group rows | D3 (explicit index lists, `numKeys`, keyed value only at an unchanged comp time, hashed `:<n>`), T7 (regex mandatory), T1 (d) extended to all three effects |
| 4 | `moveTo` direction wrong when Retimer is above, stale references, no adoption before Effect Controls Analyse, `!upd` outside undo group | Superseded in r3 | r2 accepted it and added adoption. The user's r3 correction removes adoption (a hand-added Retimer is never moved). The valid parts remain: `!upd` early return goes inside the undo group, references are re-fetched by matchName after the one remaining `moveTo` (ER create) | D1 (marker rule), T9 (undo group, name scan, re-fetch), T10 (guard by name), T6 (no adoption). `exportedRetimer` concern still vanishes with Render timing (D5, T3) |
| 5 | Tab lockout, `state.layer` wiped before comparison, stale `state.retimer` / `interp` after native jobs, stale "Read settings" text | Accepted | Verified: `state=` reset at bridge:285 before `state.layer` is compared; `finish()` calls `settings()` only for 2, 9, 10 | T4 (`prevLayer`, tab rule, `syncRetimer` in inspect / engine / interp / finish jobs 2, 3, 11, five message edits), T6 (engine action reads, no native queue) |
| 6 | Auto-apply errors on Custom Mask, missing `invoke()` packing and `#interp` options, guard at :276, VRAM warning clobbered, uncancelled debounce | Accepted | Verified panel.js:211-212, :232-239, :262-287 | T5 (all five items) |
| 7 | Frame Repair Effect Controls scoped out on a false premise; `exportRepairs` adds a duplicate Retimer and overwrites `r(8)` | Accepted | Verified: FR includes `PanelHost.inl` (FR:132), has `dock::buttonOwner` (FR:1276), `userChangedParam` (FR:2471); bridge:437-440 writes `eng===4?2:(eng===5?3:1)` | T11 (FR SUPERVISE + branch), T6 (`exportRepairs` reuse and mapping; planner added a refusal when the existing Retimer already holds Mode-2 timing, since one Retimer cannot be both); D2 table |
| 8 | Retimer progress: missing `at` in `RetimeData`, MFR race on the status file, `#monitor` / `#cancel` / `locked` clobbering, `$.getenv` guard | Accepted | Verified RT:7-12 has no `at`; RT:280 sets the MFR flag; `index.html:46` holds `#percent` and `#cancel` | T14 (`at`, mutex and counter, `idle` at global setup), T15 (`!locked` gate, edge-only save and restore, hide `#cancel` / `#percent`, `LOCALAPPDATA` guard, ignore bad reads) |
| 9 | Inaccurate RT line numbers (68-74, 127, ~163, ~150) | Accepted | Re-read: Interpolator RT:72-80, `retimePreview` RT:221-224, `retimeRender` RT:192-254, rect RT:143, `PF_Cmd_SMART_RENDER` RT:286 | D2, D4, T12, T14 |
| 10 | T1 role (Researcher never app-tests), Block A undefined, missing PLAN APPROVAL GATE fields, hard-coded model trailer | Partly accepted | Missing fields, Block A label, verification owners, T11 / T12 ordering and trailer removal all applied. The role part is resolved in r3 by the user's instruction: T1 live AE probing and T19 in-app checks are owned by a Desktop tester (low-cost model, full inline UI procedures, Block A inline); T2 stays a no-app Researcher task | Every task now has Inputs, Actions checklists, Evidence, a non-root verification owner; Block A defined in T19 and pasted into T1 and T19 briefs; order changed to review (T17) then one build (T18); trailer text removed from "Rules copied" |
