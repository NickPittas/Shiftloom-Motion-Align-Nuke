# Plan r1: the AE panel is a controller of the Shiftloom plug-ins (Motion Align 2, Frame Repair, RIFE Retimer)

Planner output, revision r1, 2026-12-17. Repo `/home/npittas/.t3/projects/shiftloom-motion-align` (main), HEAD 6bd35fa at the time of writing. Not USER APPROVED. USER APPROVED is recorded only from the user's explicit approval of a named revision of this plan. The one review allowed for this scope has not run yet; the review dispositions table below stays empty until it does.

Evidence read: `docs/notes/ae-panel-retimer-sync-debug.md` (cause per behaviour, file:line), `ae-dock-error-text-debug.md`, `ae-retimer-s17-debug.md`, `ae-create-retimer-debug.md`, `ma2-rife-keys-ui-spec.md`, `ma2-render-timing-edits.md`, and the code named in each task. Paths are relative to the repo root. Abbreviations: panel.js = `after_effects/cep/panel.js`, index.html = `after_effects/cep/index.html`, bridge = `after_effects/cep/host/bridge.jsx`, MA = `after_effects_ma2/MotionAlign2AE.cpp`, ER = `after_effects_ma2/ExportRetime.inl`, PA = `after_effects_ma2/PanelAction.inl`, RT = `after_effects_fr/RetimeAE.inl`.

## The user's report and decisions (verbatim)

2026-12-17, report:

> "If I change the engine in the panel, the retimer does not get updated. If I change the engine in the plugin nothing happens because the plugin's eye is off. If I press render timing I get an error, the engine does not get updated and the motion align 2 plugin stay enabled while shiftloom rife retimer stays as it was. If I am to control the plugins from the panel do that. If I have any layer selected that has any of the effects from shiftloom the panel should update automatically not asking for a read settings that anyway never works or apply settings that error out 99% of the time. If I change something manually on the plugin, like source frames on a retimer that should work normally without errors, unless there is a vram issue, and update the panel."

> "why do we need the motion align 2 to be enabled since it already did its work?"

> "there is no rendering bar when any of the engines is computing a frame, so the user has no idea"

Decisions (2026-12-17, binding, not re-asked):

1. The panel is a CONTROLLER of the plug-ins. Selecting a layer with any Shiftloom effect updates the panel automatically (no "Read settings" step). Edits made on the effects show in the panel. Panel edits apply to the effects.
2. Motion Align 2 is disabled whenever the RIFE Retimer exists on the layer after Analyse / Render timing / Create; the Retimer is enabled and renders.
3. 1a: when the Motion Align 2 engine is one the Retimer cannot render (FFmpeg, Warp / blend = "Whole Frames", RIFE CPU), the Retimer keeps its current Interpolator.
4. 2a: changing the engine after Analyse switches the Retimer's Interpolator immediately (RIFE CUDA to RIFE, GIMM-VFI, BiM-VFI) and keeps the existing timing; no re-Analyse.
5. 3a: a Retimer added by hand to a layer with no analysis works as a plain manual retimer (Speed / Source frame keys, interpolating with its chosen Interpolator) and shows in the panel.
6. Progress: while an engine computes a frame the user must see that work is happening (research what the AE SDK allows; the panel can show "Interpolating frame N · <engine>").

Standing rules that shape this plan: keep features minimal; additions must not rewrite unrelated behaviour; no edge-case work; no tests in the plan (live in-app verification only); no size caps; fixes for real defects only.

## What the plan changes (summary of on-screen behaviour)

- Select a layer that has any Shiftloom effect: the panel fills itself within about 1.5 s and jumps to the tab of an effect that is there (Motion Align, Frame Repair, RIFE Retimer). "Read settings" and "Apply settings" buttons are gone.
- Change Engine, Analysis, Target, Cuts, Whole frames, Hold, Mask in the panel: it is written to the effect at once. Changing Engine also sets the layer's Retimer Interpolator (3 choices) per decisions 3 and 4. The RIFE Retimer tab gets an Interpolator picker that writes the Retimer; on the other tabs a one-line caption shows what the Retimer uses.
- Change something on the effects (Engine, Interpolator, Source frame keys, the eye): the panel follows. A failed action no longer freezes the refresh.
- Render timing: a plain message when there is nothing to render; on success the Retimer is enabled with the engine's Interpolator and Motion Align 2 is disabled.
- A Retimer added by hand renders without the host-error loop (pre-render rectangle fix), is adopted as the pair when an Analyse / Create / Render timing needs it, and works alone.
- While the Retimer computes an interpolated frame, the panel shows "Interpolating frame N · RIFE" with a moving bar.

## Design (what the tasks implement)

### D1 Pairing model

- Pair = the single Motion Align 2 effect and the single Retimer effect on the same layer. Position is not part of the identity; adjacency is only a render/capture rule that the existing native code already assumes ("Retimer directly above Motion Align 2": `directMovie` MA:1396-1419, `setPairedRetimerEnabled` MA:2293, Render-timing key read MA:2926-2942, `exportedRetimer` bridge:154-163).
- Adoption: a hand-added Retimer is moved directly above Motion Align 2 (`moveTo`, the call ER already uses) the first time an action needs the pair: Analyse, Render timing, Create RIFE Retimer, Reset to analysis, and the Effect Controls buttons of the same names. Adoption never runs on a read (no writes on select). Adoption must run BEFORE the native code reacquires the effect index; `reacquire` (MA:2105) finds Motion Align 2 by its Detect cuts stream id, not by position, so a move before it is safe, a move inside `analyseNow` is not.
- A second Retimer is never added when one exists anywhere on the layer (Create, Analyse auto-create, Reset all reuse it). Duplicate Retimers or duplicate Motion Align 2 effects are not supported: the panel states the existing refusal text ("Select a layer with one <name> effect.") and nothing else is done for that.
- Which effect is enabled:

| State | Motion Align 2 | Retimer |
| --- | --- | --- |
| Only Retimer on layer (3a, plain manual retimer) | absent | enabled, whatever the user set |
| Only Motion Align 2, or both without an analysis | as the user set it | as the user set it (renders as a manual retimer, Mode default) |
| After Analyse, Render timing, Create RIFE Retimer, Reset to analysis (existing analysis) | disabled | enabled |
| During the capture inside Analyse and Render timing | enabled where the engine needs it (existing behaviour) | disabled (existing `setPairedRetimerEnabled` guard / bridge toggle) |

The "after" row is the existing end state of `exportRetime` (ER: Retimer enabled, Motion Align 2 disabled) and is now also the end state of Render timing and of a failed or cancelled Render timing (existing `restoreExport` bridge:165-169, no change to it).

### D2 Engine mapping (decisions 3 and 4)

Motion Align 2 Engine popup (`MotionAlign2AE.h:63`): 1 Automatic, 2 RIFE CPU, 3 RIFE CUDA, 4 Whole Frames, 5 FFmpeg, 6 GIMM-VFI, 7 BiM-VFI. Retimer Interpolator (param 8, RT:68-74): 1 RIFE, 2 GIMM-VFI, 3 BiM-VFI.

| Motion Align 2 Engine | Retimer Interpolator becomes |
| --- | --- |
| RIFE CUDA (3) | 1 RIFE |
| GIMM-VFI (6) | 2 |
| BiM-VFI (7) | 3 |
| RIFE CPU (2), Whole Frames (4), FFmpeg (5) | unchanged (decision 3) |
| Automatic (1) | unchanged. Not named by the user; planner assumption, see Open question Q2. Today `exportRetime` writes 1 for it. |

Frame Repair engine popup (panel tab 1, effect param 1; `exportRepairs` bridge:440): 1 FFmpeg, 2 RIFE CPU, 3 RIFE CUDA, 4 GIMM-VFI, 5 BiM-VFI. Same table by name: RIFE CUDA to 1, GIMM-VFI to 2, BiM-VFI to 3, the rest unchanged. One mapping function per language: native `retimerInterpolatorFor(int sampling)` in ER (returns 0 for "unchanged") and `interpolatorFor(tab, value)` in bridge. The panel writes the Frame Repair case; the Effect Controls handler (T7) covers Motion Align 2 only (a Frame Repair Effect Controls engine edit is out of scope: no complaint, no plumbing in `FrameRepairAE.cpp`).

### D3 How effect edits reach the panel

Today: the dock polls `stamp()` (bridge:194-198 = `compId:layerId:app.project.revision`) every 1.5 s (panel.js:405-415). Whether `app.project.revision` changes on an Effect Controls edit is unverified (diagnosis section 4, B2). Prerequisite T1 answers it with a concrete check. Two outcomes, both specified so T8 has no open choice:

- Outcome A (revision changes on parameter edits, keyframe edits and the eye toggle): `stamp()` stays as is; only the `editing` lock goes (T4).
- Outcome B (it does not, for any of those): `stamp()` appends a content signature of the selected layer's Shiftloom effects: for each effect whose matchName is one of the three, `enabled` and `numKeys` and `value` of every parameter that is not the arbitrary-data one (ids per T1's listing). Signature is built from property reads only (no frame reads, no native call), at most about 30 properties. The 1.5 s poll stays the notification route; no AE-to-panel push is built (user rule: minimal). If T1 shows some edit kinds change `revision` and others not, outcome B applies.

### D4 Render timing after this plan

Kept as "bake the saved timing with the chosen engine" (native action 9, `analyseNow(..., timingOnly, useRetimer)`, unchanged): it still validates that the engine can run on the footage (for example the GIMM-VFI runtime check) and fills Motion Align 2's disk cache. What changes: the panel gate and messages, the Retimer Interpolator is written from the engine, and on success the pair is restored to the D1 "after" state. Because decision 4 already switches the Interpolator on every engine change, Render timing is no longer needed to make the Retimer follow the engine; see Open question Q1.

### D5 Progress (decision 6)

The AE SDK has `PF_PROGRESS(in_data, current, total)` (`third_party/ae-sdk/AfterEffectsSDK/Examples/Headers/AE_Effect.h:2729-2733, 2821`): "display a progress bar while you are processing the image", and it also returns non-zero on user interrupt. Not verified: whether it is permitted from a SmartFX render thread (the Retimer renders in `PF_Cmd_SMART_RENDER`, RT:127) and where AE shows it. The Retimer's heavy call `fr::RifeSession::retimePreview` (RT:~163) is a single worker call with no internal percentage, so any bar is "started / finished", not a percentage.
Plan: primary route is independent of AE UI. The Retimer writes a one-line status file before and after `retimePreview` (engine name, Source frame, busy or idle) next to its log (`%LOCALAPPDATA%\ShiftloomPlugins\logs\`, same directory `retimeLog` RT:15-35 uses); the panel reads that file every 400 ms while visible and shows "Interpolating frame N · <engine>" with an indeterminate bar. Secondary route: `PF_PROGRESS` around the same call, only if prerequisite T2 finds it allowed from the render thread; T10 states both outcomes. Motion Align 2 engines already show percent progress during Analyse / Render timing (existing monitor); nothing changes there, and at AE render time Motion Align 2 only reads cached frames (nothing computes).

## Open questions for the user (UX only; defaults let the plan proceed)

- Q1. After this plan, engine changes already reach the Retimer instantly, so "Render timing" only bakes the engine's frames into Motion Align 2's cache (not shown while Motion Align 2 is disabled) and then restores the pair. Default in this plan: keep the button with that meaning, fix its error, restore the pair. Alternative: remove the button. Which?
- Q2. Engine "Automatic" in Motion Align 2: default here is "Retimer Interpolator unchanged". Alternative: Automatic sets RIFE. Which?

## Execution steps (in order, each names its gate)

1. Prerequisite gate (debug / facts, no code): T1 (AE facts on Kamino-3), T2 (SDK progress facts, no app). T1 and T2 may run together; T1 is one in-app check at a time.
2. Implementation, wave A (dock files only, one implementer, sequential because they share files): T3, T4, T5, T8 (T8 after T1), T10b (after T10a).
3. Implementation, wave B (native, one implementer, sequential: T6, T7, T9, T10a). Waves A and B touch disjoint files and may run in parallel by two writers in the same checkout, each committing only its own paths with `GIT_EDITOR=true git commit -m "..." -- <paths>`.
4. Build gate: T11, one AE build on Kamino-3 after all implementation tasks are source-complete (build rule 3: no build for a single feature).
5. Independent final review gate: T12, final diff only, at most three rounds (AGENTS.md review limit); after round three, fix once, build once, report what is open.
6. Verification gate: T13, the in-app checks V1 to V12 below, one at a time, by a low-cost tester model with the orchestrator's brief.
7. Integration: orchestrator records evidence; push or release only on the user's say.

Nuke is out of scope. No task changes `framerepair/`, `engine/perf/` or `nuke/`. If an implementer finds it must, it stops and reports; then `scripts/build-nuke-linux.sh` must also pass.

## Rules copied into every brief

AGENTS.md binding rules apply and go into each brief in full: build rules (one build at a time per machine, process check before building: Kamino-3 `Get-Process cmake,msbuild,cl,link,ninja,PiPLtool -ErrorAction SilentlyContinue`, and confirm no agent builds; a failed build stops the agent, which reports the exact error and never changes flags or starts the build again; 15-minute ceiling; no background watcher; every non-build command under 1 minute); no tests, fixtures or probes; no edge-case work; minimal surface; search only inside the repo (Kamino-3 reads only via `ssh nick@kamino-3` for installed files or logs); DO NOT `git push`; commit only own paths with `GIT_EDITOR=true git commit -m "..." -- <paths>` and end the message with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`; a conflicting or unclear instruction means stop and report; implementers do not debug unknown causes in place (stop, report, a separate debug task follows). Testing briefs carry the inline UI procedures (see T13).

## Tasks

### Prerequisites

- [ ] **T1: AE facts that decide D1 and D3** (gate: debug / facts)
  - Owner: Researcher (low-cost model; desktop work low-cost only), using `aftereffectsmcp` for read-only ExtendScript and `windows-mcp` for the real Effect Controls edits on Kamino-3.
  - Purpose and expected behaviour: record four facts, nothing else.
  - Scope: none of the repo is edited. Uses a copy of an existing test comp (no special fixtures). One in-app check, about 15 minutes.
  - Inputs: this plan; Block A UI procedures from T13 pasted into its brief.
  - Actions: (a) read `app.project.revision`, edit a Retimer Source frame value in Effect Controls with the mouse, read `revision` again, three times; repeat for: Retimer Interpolator change, Motion Align 2 Engine change, the eye toggle of an effect, a keyframe added by clicking the stopwatch/key button. Record per edit kind: changed yes/no. (b) On a layer that already has Motion Align 2, apply "Shiftloom RIFE Retimer" from the Effect menu; read the effect names in order (`l.property("ADBE Effect Parade")` index, matchName) and record whether the new effect is above or below Motion Align 2. (c) On that layer run `fx.property(retimerIndex).moveTo(motionAlignIndex)` in an undo group, read the order again, then undo; record whether Motion Align 2's `propertyIndex` shifted by one and whether the Retimer's `r(3)` values and `r(8)` survived. (d) List `numProperties` and the `propertyValueType`/`matchName` of Motion Align 2 properties 1 to 20 (needed only to exclude the arbitrary-data parameter from the D3 signature).
  - Verification and owner: its own observations; the orchestrator checks that each of (a) to (d) has a recorded answer.
  - Evidence: `docs/notes/ae-panel-controller-facts.md` (observations only, committed with `-- docs/notes/ae-panel-controller-facts.md`).
  - DONE: the note answers (a) per edit kind, (b), (c), (d) with the numbers read; the app was not closed while anything ran.
  - FAIL / stop: any answer missing, a job running when the app would have to close, or the tester changes plug-in files. Stop and report; ask the orchestrator before closing anything.
  - Next gate: T3 (uses (b), (c)), T8 (uses (a), (d)).

- [ ] **T2: SDK facts for progress** (gate: debug / facts)
  - Owner: Researcher. No app, no build.
  - Purpose: decide whether `PF_PROGRESS` may be called from `PF_Cmd_SMART_RENDER` and what AE shows.
  - Scope: read `third_party/ae-sdk/AfterEffectsSDK/Examples/Headers/AE_Effect.h` (around 2680-2830), `AE_EffectCB.h`, and the SDK's `Examples` folder (search only that directory) for a SmartFX sample that calls `PF_PROGRESS`, `PF_ABORT` or `progress` inside render.
  - Actions: quote the header text on allowed calling context (UI thread, render thread, multi-frame rendering) and any sample usage; state yes / no / unknown for "callable from SmartRender with `PF_OutFlag2_SUPPORTS_THREADED_RENDERING`" (the Retimer sets out_flags2 0x08021400, RT:~281).
  - Verification and owner: reviewer reads the quoted lines.
  - Evidence: `docs/notes/ae-panel-controller-progress-facts.md`.
  - DONE: a clear yes / no / unknown with quoted source lines. "Unknown" is a valid answer and selects the panel-only route in T10a.
  - FAIL: a claim without a quoted line.
  - Next gate: T10a.

### Wave A: dock files (bridge.jsx, panel.js, index.html)

- [ ] **T3: bridge: inspect reads the whole layer; pair helper; no Read step** (gate: implementation)
  - Owner: Implementer (small). Reviewer: T12.
  - Purpose: with any layer selected, one `inspect` fills the panel from every Shiftloom effect on that layer and chooses the tab.
  - Scope: `after_effects/cep/host/bridge.jsx` only. Symbols: `effect()` (:34), `recoverSelection` (:50, delete, along with the `read` action branch in `call` :282, :307-309 that only the removed button used), `settings()` (:88), `readTiming()` (:514), `call()` inspect branch (:281-309), `snapshot()`.
  - Inputs: T1 (b), (c).
  - Actions:
    - [ ] New `present(l)` returning which of ma / fr / rt exist (use `effect(l,name,false,true)`; a duplicate still throws the existing text).
    - [ ] `call("inspect", tab)`: set `state.present=[ma?,fr?,rt?]`; keep the requested tab if its effect exists and the layer did not change since the last reply (`state.layer===l.id` before `snapshot`), otherwise use the first present of Motion Align, Frame Repair, RIFE Retimer; if none is present keep the existing message "Click Add / Connect to apply <effect>." for the requested tab. Read the chosen tab's effect with the existing `settings` / `readTiming` and native read (`queue(l,f,1|8)`) exactly as today.
    - [ ] Whenever a Retimer exists on the layer, set `state.interp=r(8).value` and `state.retimer=true` in the same reply (tab 2 reads it through `readTiming`; tabs 0 and 1 read it additionally).
    - [ ] Add `pairOf(l)`: returns `{ma,rt}` when exactly one of each exists, else null. Used by T5.
    - [ ] Remove the `read` action and `recoverSelection`; `inspect` is the only read.
  - Verification and owner: reviewer reads the diff; in-app V1, V2, V3 (T13).
  - Evidence: commit hash with only `after_effects/cep/host/bridge.jsx`.
  - DONE: `inspect` on a layer with only a Retimer while tab 0 was shown returns tab 2 with timing; on a layer with Motion Align 2 and a Retimer returns the requested tab with `interp` set; no code path references `recoverSelection` or action `read`.
  - FAIL: any write to an effect or the layer on an `inspect`; a thrown error that replaces the whole state because one effect is missing.
  - Next gate: T4.

- [ ] **T4: panel: controller behaviour, no editing lock, no Read / Apply buttons** (gate: implementation)
  - Owner: Implementer (small).
  - Purpose: the panel refreshes by itself and its controls apply when changed.
  - Scope: `after_effects/cep/panel.js`, `after_effects/cep/index.html`. Symbols: `editing` (panel.js:6, 309-310, 326-328, 405), `readyToRefresh` (:405), `invoke()` (:256-320), `$("controls").onchange` (:327), `render()` (:197-244), buttons `read` and `apply` (index.html:10, 21).
  - Inputs: T3 reply fields (`present`, `interp`, `retimer`, `tab`).
  - Actions:
    - [ ] Delete `editing` entirely. `readyToRefresh` keeps its other conditions (no job, no seek, no pointer, document visible, no focused input or select) so a number the user is typing is not overwritten.
    - [ ] Delete the "Read settings" and "Apply settings" buttons and the message "Read settings before choosing an Analysis mode." (:276); the placeholder text "Read settings to load frames" (:226, index.html:34) becomes "Select a footage layer with a Shiftloom effect".
    - [ ] `onchange` of `#engine`: `invoke("engine")` (new, T5). `onchange` of `#interp` (new select on tab 2, `RIFE|GIMM-VFI|BiM-VFI`): `invoke("interp")` (new, T5). `onchange` of `#target`, `#analysis`, `#maskLayer`, `#maskChannel`, `#cuts`, `#whole`, `#hold`, `#at`: `invoke("apply")` (existing action) after a 400 ms pause with no further change; skipped while locked. A refusal stays visible on the status line (existing `kept` logic :228-231 stays).
    - [ ] New read-only caption `#retimerUses` ("Retimer: GIMM-VFI") under Engine on tabs 0 and 1, shown when `data.retimer`; tab 2 shows the picker instead, set from `data.interp`.
    - [ ] Render timing gate (:263-264): when there is no saved mapping the message is "Render timing needs a saved analysis. Press Analyse first."; the other gates keep their text.
  - Verification and owner: reviewer reads diff; V1, V2, V4, V5, V6.
  - Evidence: commit with only those two files.
  - DONE: no reference to `editing` remains; after a deliberately failing action (for example Analyse without a Target) the panel still follows a later selection change within about 2 s; buttons gone; engine and interpolator selects call the new actions.
  - FAIL: the refresh overwrites a field that has focus; a control that applies while a job runs (`locked`).
  - Next gate: T5.

- [ ] **T5: bridge: engine and interpolator actions; Render timing restore; clear messages** (gate: implementation)
  - Owner: Implementer (small). Same file as T3, runs after it.
  - Purpose: panel edits write the effects and Render timing ends in the D1 state.
  - Scope: `after_effects/cep/host/bridge.jsx`: `call()` action chain (:310-356), `exportedRetimer` (:154-164), `restoreExport` (:165-169), `finish()` (:244-264), `apply()` (:145-151).
  - Inputs: T3 (`pairOf`, `present`), D1, D2.
  - Actions:
    - [ ] `engine` action (tab 0 or 1, no job): write `f(a?9:1)` with `input.engine`; if `pairOf`-style lookup finds a Retimer on the layer (a Retimer alone also qualifies for tab 1) and `interpolatorFor(tab, engine)` is non-zero, write `r(8)`. Return after `settings()` and a re-read. One undo group "Shiftloom" (existing `call` wrapper).
    - [ ] `interp` action (tab 2): write `r(8)` from `input.value`.
    - [ ] `exportedRetimer`: stop returning null because Motion Align 2 is enabled or the Retimer is disabled; use `pairOf`; keep the structure check (Mode 2, native fps) but change its text to "Render timing needs the RIFE Retimer in Source frame mode at the Source rate."
    - [ ] Adoption: before queueing actions 2, 3, 9 and 11 when `rt` exists but is not directly above Motion Align 2 (`rt.propertyIndex !== f.propertyIndex-1`), `moveTo` it to Motion Align 2's index and re-fetch `f` (T1 (c) fixes the exact index arithmetic; state the result in the code comment).
    - [ ] `finish()`: on success of job id 9 with `job.pair`, call `restoreExport(job.pair)` and set `r(8)` from the engine through `interpolatorFor`; failure and cancel paths unchanged.
    - [ ] Action `export` on tab 0 when `state.rows.length===0` (no analysis): do not queue native action 3; create or reuse a plain Retimer (`effect(l,rt,true)`, existing code sets its fps), set `state.tab=2`, `readTiming`, message "Retimer added. Edit its Source frame keys or run Analyse for timing." (decision 5; no analysis, no keys). With an analysis the existing native action 3 runs (T6 makes it reuse the Retimer).
  - Verification and owner: reviewer reads diff; V3, V4, V5, V6, V7.
  - Evidence: commit with only bridge.jsx.
  - DONE: panel Engine change on a layer with a Retimer sets `r(8)` per D2 and leaves Mode and keys untouched; Render timing that succeeds leaves Retimer enabled, Motion Align 2 disabled; Create RIFE Retimer on a layer with no analysis no longer reports "Analyze before creating a retimer.".
  - FAIL: Mode, Source frame keys or fps of the Retimer change on an `engine` action; an effect left enabled in the wrong state after a Render timing error (existing `restoreExport` must still run).
  - Next gate: T8 (wave A), T12.

- [ ] **T8: change notification (per T1)** (gate: implementation)
  - Owner: Implementer (small).
  - Purpose: effect edits (decision 1) reach the panel.
  - Scope: `bridge.jsx` `stamp()` (:194-198), `bridge.stamp` (:200); `panel.js` poll (:405-415) only if needed.
  - Inputs: T1 (a), (d), D3.
  - Actions: Outcome A: no code change; record "revision changes on all edit kinds" in the commit message of T4 or a one-line note. Outcome B: build the signature of D3 into `stamp()` with the existing `job?"busy":stamp()` rule untouched; keep the 1.5 s poll interval.
  - Verification and owner: V8, V9.
  - Evidence: commit (or the recorded Outcome A line).
  - DONE: each edit kind of V8 changes the stamp or is covered by the signature, observed in the panel within about 2 s.
  - FAIL: the signature reads frame pixels or calls native code; the poll fires during a running job.
  - Next gate: T12.

### Wave B: native files

- [ ] **T6: ExportRetime: reuse and adopt the Retimer; Interpolator mapping per D2** (gate: implementation)
  - Owner: Implementer (hard). Native, Kamino-3 build later (T11).
  - Purpose: Analyse, Create and Reset never add a second Retimer, adopt a hand-added one, keep the Interpolator for engines the Retimer cannot render, and end in the D1 state.
  - Scope: `after_effects_ma2/ExportRetime.inl` only (the script text and the model map at ER:10-15, :55-100). Out of scope: any other file.
  - Inputs: D1, D2, T1 (b), (c).
  - Actions:
    - [ ] Add `int retimerInterpolatorFor(int sampling)`: 3 to 1, 6 to 2, 7 to 3, else 0. Replace the inline map (ER:10-15) with it.
    - [ ] Script: look for an existing "Shiftloom RIFE Retimer" anywhere on the layer (first match); if found and not at `idx-1`, `moveTo(idx)` and recompute the Motion Align 2 index (Motion Align 2 sits at `idx+1` afterwards, the same arithmetic the create branch already uses). The `!upd` early return (ER script line `if(!upd&&idx>1&&...)return "OK"`) must also set Retimer enabled and Motion Align 2 disabled before returning, and must not touch keys.
    - [ ] Write `r(8)` only when `model !== 0` in both the create and the reuse branch; the create branch keeps the effect's default (1) when `model` is 0 (decision 3).
  - Verification and owner: reviewer reads diff; V3, V5, V7.
  - Evidence: commit with only ER.
  - DONE (source): the three behaviours exist in the script and the helper compiles in T11; with an existing adjacent Retimer an Analyse updates it and keeps its Interpolator when the engine is FFmpeg, RIFE CPU or Whole Frames.
  - FAIL: a second Retimer can still be created when one exists on the layer; the reuse branch changes `r(8)` for an unmapped engine.
  - Next gate: T7.

- [ ] **T7: Motion Align 2 engine edit in Effect Controls updates the Retimer** (gate: implementation)
  - Owner: Implementer (hard). Same implementer as T6.
  - Purpose: "If I change the engine in the plugin nothing happens" (the eye being off must not matter).
  - Scope: `after_effects_ma2/MotionAlign2AE.cpp` `userChangedParam` (:3824), new function `setPairedRetimerInterpolator(in, ui, model)` next to `setPairedRetimerEnabled` (:2293) using the same `AEGP_ExecuteScript` pattern (:2293-2325). `buttonIdentity` (:3815-3823) supplies `ui`.
  - Inputs: T6 (`retimerInterpolatorFor`), D1, D2.
  - Actions:
    - [ ] In `userChangedParam`, add a branch `ux->param_index == ma2::kParamSampling` before the generic "Any other edit" tail: read `params[ma2::kParamSampling]->u.pd.value`, map it; if non-zero call `setPairedRetimerInterpolator`; the generic tail (Status pending line) still runs afterwards (do not `return` before it).
    - [ ] The script finds the single Retimer on the layer (anywhere), sets `r(8)`, returns "0"/"1" like `setPairedRetimerEnabled`; no Retimer on the layer is not an error (returns "0"). Failure text uses `setMessage(out, ...)` like the Export branch (:3837).
  - Verification and owner: V6.
  - Evidence: commit with only MA.
  - DONE (source): the branch exists; no Mode, key, enabled-flag or adjacency change happens in that function.
  - FAIL: the branch throws on a layer without a Retimer; the branch runs `analyseNow`.
  - Next gate: T9.

- [ ] **T9: Retimer pre-render rectangle and error logging** (gate: implementation)
  - Owner: Implementer (hard).
  - Purpose: a hand-added or edited Retimer renders without host errors (diagnosis A5: log line `host error 517 ... req=(0,0,1920,1080) result=(0,0,113,64)`).
  - Scope: `after_effects_fr/RetimeAE.inl` `retimePre` (:~150, `req.rect = {0,0,in->width,in->height}`), `retimeRender` catch path via `EffectMain` (:~292-299).
  - Inputs: diagnosis section "Behaviour 5".
  - Actions:
    - [ ] Request `x->input->output_request.rect` for each `checkout_layer` instead of the full layer size; keep `preserve_rgb_of_zero_alpha`.
    - [ ] In the `fr::Error` / `std::exception` catch of `EffectMain`, write the text with `retimeLog` before `setMessage` so a dialog error leaves a log line.
  - Verification and owner: V10, log file read after V10.
  - Evidence: commit with only RT.
  - DONE (source): both changes exist and compile in T11; after V10 `retimer-ae.log` has no new `host error 517` line for the viewer render.
  - FAIL: the rect is wider than the layer or ignores the request; an error that was silent before now shows a dialog (log only, plus the existing `setMessage` for real failures such as VRAM).
  - Next gate: T10a.

- [ ] **T10a: Retimer status file (and PF_PROGRESS if T2 allows)** (gate: implementation)
  - Owner: Implementer (hard). Same file as T9, after it.
  - Purpose: decision 6, the producer side.
  - Scope: `after_effects_fr/RetimeAE.inl` only: around the `fr::RifeSession::retimePreview` call (RT:~163-168), one helper like `retimeLog`.
  - Inputs: T2, D5.
  - Actions:
    - [ ] Helper `retimeStatus(busy, model, frame)` that overwrites `%LOCALAPPDATA%\ShiftloomPlugins\logs\retimer-status.txt` with one line `busy|idle <engine name> <Source frame at>`; never throws; written before and after `retimePreview`, also on exception (RAII).
    - [ ] Only if T2 says `PF_PROGRESS` is allowed from SmartRender: call `PF_PROGRESS(in, 0, 2)` before and `PF_PROGRESS(in, 2, 2)` after; honour a non-zero return like the existing `PF_ABORT` lambda. If T2 says no or unknown: do not call it.
  - Verification and owner: V11.
  - Evidence: commit with only RT.
  - DONE (source): file written on both edges; no call to `PF_PROGRESS` unless T2 allowed it.
  - FAIL: any wait or I/O error blocks the render; the status write is inside the RIFE worker call.
  - Next gate: T10b.

- [ ] **T10b: panel shows the Retimer status** (gate: implementation)
  - Owner: Implementer (small). Wave A file ownership: after T4 and T5.
  - Scope: `panel.js` (`progress()` :251, status line, a 400 ms timer next to the poll :407); `bridge.jsx` `snapshot()` (:68) adds `state.retimerStatus=$.getenv("LOCALAPPDATA")+"\\ShiftloomPlugins\\logs\\retimer-status.txt"`.
  - Actions:
    - [ ] While the document is visible and the layer in `state` has a Retimer (`state.retimer`), read the status file with `window.cep.fs.readFile` (the same call that reads the job `.progress` file, panel.js:298) every 400 ms; on `busy` show "Interpolating frame N · <engine>" on the status line with the monitor bar in indeterminate mode (remove the `value` attribute); on `idle` restore the previous status text. No timer runs when no Retimer is on the layer.
    - [ ] Do not touch the existing job progress monitor.
  - Verification and owner: V11.
  - Evidence: commit with only those two files.
  - DONE: during a GIMM-VFI or BiM-VFI frame the status line shows the engine and frame within about 0.5 s of the render starting and returns to the prior text afterwards.
  - FAIL: the timer runs for layers without a Retimer; the job progress bar of Analyse changes behaviour.
  - Next gate: T11.

### Build, review, verification

- [ ] **T11: AE build on Kamino-3** (gate: verification / integration)
  - Owner: Build agent (low-cost). One build; no other build running (process check first).
  - Scope: sync changed files into `D:\ShiftloomBuild\ma-ae-src-bc64ee17`; run `D:\ShiftloomBuild\fix89\build.ps1` then `D:\ShiftloomBuild\aeinst-run.ps1` (incremental, targets `ShiftloomMotionAlign2AE`, `ShiftloomFrameRepairAE` (Retimer lives there), `ShiftloomControls` for dock files, per `docs/notes/kamino-ae-build-recipe.md` and `build-install-bc64ee17.md`). Nuke is not built.
  - Pre-conditions (build rule 4): T3 to T10b committed; disk space checked; tools present; nothing else building.
  - Evidence: build log path, installed file timestamps.
  - DONE: both scripts exit 0 within 15 minutes; installed plug-in and panel files updated.
  - FAIL / stop: any compile or link error, or 15 minutes reached. The agent stops and reports the exact error; it changes no flags and does not rebuild from scratch; the fix is a new task.
  - Next gate: T12 (review may run on the diff while the build runs; it is the same diff).

- [ ] **T12: independent final review of the exact diff** (gate: independent final review)
  - Owner: Reviewer (never an implementer of T3 to T10b). At most three rounds; findings fixed once after round three.
  - Scope: the diff of T3 to T10b only, against every DONE / FAIL line above and decisions 1 to 6. Out of scope: unrelated behaviour, edge cases, items not in this plan.
  - DONE: no acceptance-blocking finding left open; report names the commit range.
  - FAIL: a decision is not implemented, a stub or disabled control stands in for behaviour, or an unrelated behaviour changed.
  - Next gate: T13.

- [ ] **T13: in-app verification V1 to V12** (gate: verification and integration)
  - Owner: Tester (low-cost model; `aftereffectsmcp` + `windows-mcp` on Kamino-3). The orchestrator writes the brief; the brief MUST carry, pasted inside the prompt and not linked: how to exit the application (only when no Analyse / render / RIFE job runs and no progress bar is visible: File > Exit (Ctrl+Q); if "Save changes?" appears click "Don't Save"; never Task Manager or kill), how to close dialog boxes (X button top-right or Esc), how to accept (OK / Yes / Continue or Enter) or reject (Cancel / No or Esc; prefer reject for saving, deleting, overwriting) dialog boxes, how to use the mouse (windows-mcp snapshot, find pixel, Click at x,y, double-click = two clicks, Drag, Scroll, Type), and the sentence: "NEVER close, quit, kill or crash the app while any generation has been sent to ComfyUI or any task is running. All tasks must have either finished or stalled. Even for a stalled task, stop and ask the orchestrator first; the orchestrator asks the user; the app is closed only after the user answers." Also: one in-app check at a time, about 15 minutes, a copy of an existing test comp only, no fixtures, testers fix nothing, report observations as on-screen behaviour with screenshot paths, look at the panel screenshot for cropped or hidden UI. A brief missing any of these means no test starts.
  - Checks (each on the freshly built and installed plug-ins; each names the quote it answers):
    - V1 "has any of the effects ... update automatically": select a layer with only Motion Align 2, then one with only a Retimer, then one with Frame Repair; the panel fills and jumps to the matching tab without any button press.
    - V2 "not asking for a read settings ... or apply settings": the two buttons are absent; change Analysis or Target in the panel and the effect shows it in Effect Controls, no error.
    - V3 3a: apply a Retimer by hand to a plain layer (no analysis, no Motion Align 2): it shows in the panel (Timing tab); type a Source frame and press Set frame key: the viewer shows the frame, no dialog; Interpolator picker changes the effect's Interpolator.
    - V4 "render timing I get an error": on a layer with no analysis, Render timing shows "Render timing needs a saved analysis. Press Analyse first." and nothing else changes.
    - V5 decisions 2 and 3: Analyse a layer; Retimer enabled, Motion Align 2 disabled; Create RIFE Retimer pressed again adds no second Retimer.
    - V6 "If I change the engine in the panel": on an analysed layer set Engine to GIMM-VFI in the panel: Retimer Interpolator shows GIMM-VFI, keys unchanged; then BiM-VFI; then RIFE CUDA; then FFmpeg: Interpolator stays as it was. Then, with the Motion Align 2 eye OFF, change the Engine in Effect Controls: Retimer Interpolator follows and the panel shows it.
    - V7 Render timing after V6: press it with an engine the runtime supports; on success Retimer enabled, Motion Align 2 disabled, Interpolator equals the engine's mapping; a refusal (for example missing GIMM-VFI runtime) shows its text on the panel and leaves the same enabled state.
    - V8 "If I change something manually on the plugin ... update the panel": edit Retimer Source frame, Interpolator, add a key, toggle the eye, change Motion Align 2 Engine in Effect Controls; the panel reflects each within about 2 s (this is also the result record for T8).
    - V9 after a deliberately failed action (Analyse without a Target) select another layer and back: the panel still updates.
    - V10 Retimer edits render without a dialog (except a real VRAM refusal) and `retimer-ae.log` has no new `host error 517` line.
    - V11 pick a GIMM-VFI or BiM-VFI Retimer frame that is not cached: status line shows "Interpolating frame N · <engine>" with a moving bar, then returns to ready; in AE note whether a progress indicator also appears (only if T10a called `PF_PROGRESS`).
    - V12 Hand-added pair: add Motion Align 2 and a Retimer by hand in either order, press Analyse: the Retimer ends directly above Motion Align 2, a single Retimer exists, Analyse finishes, Retimer enabled, Motion Align 2 disabled.
  - Evidence: observations and screenshot paths per V; build log from T11; log files read through `ssh nick@kamino-3` read-only.
  - DONE: every V recorded PASS with evidence; no BLOCKED / INCOMPLETE. A V not run or blocked stays BLOCKED, naming the missing gate (never faked).
  - FAIL: any V fails, a dialog error appears on a Retimer manual edit without a VRAM cause, or the app is closed while a task runs. A failure becomes a bug fix task under the fix-straight-away rule (separate debug first if the cause is unknown).
  - Next gate: integration; the orchestrator reports to the user, one consolidated report.

## Overall DONE

All of T1 to T13 DONE, T12 approved, no FAIL / BLOCKED / INCOMPLETE left. A passing build alone does not meet DONE. Items the plan does not cover: Frame Repair Effect Controls engine edits (T7 is Motion Align 2 only), old-project migration, edge cases of duplicate effects.

## Review dispositions

None yet. The single review of this plan is not run. The orchestrator dispatches one reviewer; the planner then records accepted / rejected per finding here and sends the corrected plan to the user with no further review round.
