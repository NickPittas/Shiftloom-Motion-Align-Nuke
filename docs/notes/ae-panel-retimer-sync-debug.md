# AE panel / Retimer sync debug (new layer, plug-ins added by hand)

Debug from code and existing logs only. No reproduction, no code change. HEAD 2cc15eb. Paths are relative to the repo root.
Abbreviations: panel.js = `after_effects/cep/panel.js`, bridge = `after_effects/cep/host/bridge.jsx`,
PA = `after_effects_ma2/PanelAction.inl`, MA = `after_effects_ma2/MotionAlign2AE.cpp`, ER = `after_effects_ma2/ExportRetime.inl`,
RT = `after_effects_fr/RetimeAE.inl`, PH = `after_effects/PanelHost.inl`.

## User report (verbatim, 2026-12-17, Kamino-3, new layer with the plug-ins added)

> So I do not understand how the new rife retimer works when we add the plugin to a new layer.
> If I change the engine in the panel, the retimer does not get updated.
> If I change the engine in the plugin nothing happens because the plugin's eye is off
> If I press render timing I get an error, the engine does not get updated and the motion align 2 plugin stay enabled while shiftloom rife retimer stays as it was.
> If I am to control the plugins from the panel do that. If the panel is for show, just say it, and I will not use it anymore.
> If I have any layer selected that has any of the effects from shiftloom the panel should update automatically not asking for a read settings that anyway never works or apply settings that error out 99% of the time.
> If I change something manually on the plugin, like source frames on a retimer that should work normally without errors, unless there is a vram issue, and update the panel. It makes zero sense for the current workflow

## Log evidence (what exists and what does not)

Folder `C:\Users\Nick\AppData\Local\ShiftloomPlugins\logs` on Kamino-3 holds two files: `motion-align-ae.log` (last write 12:27 local)
and `retimer-ae.log` (last write 12:51 local). Log time stamps are UTC; Kamino-3 local time is UTC+2 (file time 12:51 = entry 10:51Z).
Kamino-3 clock when read: 14:18 local.

- **There is no entry after 10:51Z (12:51 local).** The user's session (after about 13:40 local = 11:40Z) left no line in either log.
  So the exact text the user saw cannot be read from a log. It is derived from code below; each such statement says so.
- Why nothing is logged for Render timing: the MA2 log only gets a line `dock action N: <text>` when an exception is thrown inside the
  native dock action (PH:103-109). Everything the panel/bridge refuses before the native action starts (panel.js guards, bridge.jsx
  `throw Error`) is shown on the panel status line only and is never logged.
- `motion-align-ae.log` earlier entries (all before the user's session), relevant to "errors out":
  - `02:31:36Z dock action 2: Target row 1, Source pair 0/1: RIFE needs opaque Source frames` (also 02:51:16Z, 02:51:56Z).
  - `02:29:41Z / 02:30:30Z dock action 2: the GIMM-VFI / BiM-VFI runtime is not set up (...vfi\venv\Scripts\python.exe is missing)`.
  - `02:32:03Z dock action 3: Analyze before creating a retimer.` (Create RIFE Retimer on a layer with no analysis).
  - Analyse runs at 03:22Z, 09:47Z, 10:26Z all finished (`publish done`). No `dock action 1`, `9` or `10` line exists at all.
- `retimer-ae.log` has two lines, identical in shape (10:43:51Z and 10:51:02Z):
  `render checkout_layer_pixels failed: param id 1 host error 517 | mode=2 at=0.000000 a=0.000000 b=0.000000 t=0.000000 fps=25.000000 | layer1 frame=0.000000 time=0/25 step=1 req=(0,0,1920,1080) result=(0,0,113,64) max=(0,0,113,64)`.
  A fresh Retimer at time 0 (default Mode 2, Source frame 0), a 113x64 checkout (a thumbnail-size render) against a 1920x1080
  request. `retimeRender` returns the host error to AE unchanged on purpose (RT:203-213, commit 80f3643), so this is silent, not a dialog.
  It is not a user Source-frame edit (time 0, a=b=0, defaults).

## Current model: who owns which value

| Value | Where it lives | Written by | Read by |
| --- | --- | --- | --- |
| MA2 Engine (param 9, 7 choices Automatic, RIFE CPU, RIFE CUDA, Whole frames, FFmpeg, GIMM-VFI, BiM-VFI) | MA2 effect param | bridge `apply()` (bridge:145-151) or `retime` (bridge:325-326), only when the panel runs Apply / Analyse / Render timing; or the user in Effect Controls | MA `readOptions`; panel `settings()` (bridge:90) |
| Stored analysis | MA2 arbitrary param (`kParamState`), manifest with setting `sampling` = the engine at analyse time | Analyse (native) | `exportRetime` (ER:10-15), Render timing reuse (MA:999-1010) |
| Retimer Interpolator (param 8: RIFE, GIMM-VFI, BiM-VFI) | Retimer effect param | ONLY `exportRetime` (ER:83, ER:91, from the stored analysis `sampling`: GIMM to 2, BiM to 3, every other engine to 1) and FR `exportRepairs` (bridge:440) | RT:118-121 at pre-render |
| Retimer Mode / Source frame, fps, span, interpolation % | Retimer params 1..7 | the user in Effect Controls, panel RIFE Retimer tab actions (bridge `writeTiming`, `setFPS`, `setSpan`, `setMix`), `exportRetime` (keys from the analysis) | RT render; panel `readTiming` (bridge:514) |
| Which effect is "the pair" | stack position only: Retimer directly above MA2 | `exportRetime` moves the Retimer to `idx` and disables MA2 (ER:95-96) | bridge `exportedRetimer` (bridge:154-163), MA `setPairedRetimerEnabled` (MA:2293), `directMovie` (MA:1396-1419), native Render-timing reuse (MA:2926-2942) |
| Panel state | `state` in bridge (host script context) and `state`/`points`/`editing` in panel.js | `inspect`/`read` (bridge `call`) | the panel only |

Intended link, in code: MA2 Engine and Retimer Interpolator are linked at exactly one moment, when the Retimer is created or
updated from an analysis (`exportRetime`, called by native Analyse action 2 at PA:217-229, the MA2 Analyse button at
MA:3851-3869, "Create RIFE Retimer" (action 3, MA:3831-3838 and PA:129-132), "Reset to analysis" (action 11)). The Retimer then copies the engine
that was used for the analysis, collapsed to 3 values (RIFE CPU, RIFE CUDA, Automatic, Whole frames and FFmpeg all become "RIFE").
There is no code that carries a later engine change to the Retimer. The Retimer renders live RIFE on CUDA
(`framerepair/Rife.cpp:1098`, `Backend::Cuda`); MA2 renders disk-cached frames made by the chosen engine. "Render timing" (action 9)
is the bridge between them: it disables the Retimer, enables MA2, re-bakes the Retimer's edited Source-frame keys with the panel's engine
(PA:212-214, MA:2926-2966), and, on success, leaves MA2 enabled (see 3).

## Behaviour 1: panel engine change does not update the Retimer

Data flow: `$("controls").onchange` (panel.js:327-337) sets `editing=true`, repaints the memory warning and does nothing else. No
`evalScript`. The engine select is in the section `data-tabs="01"` (index.html:11-20), so it exists only on the Motion Align and
Frame Repair tabs; it is hidden on the RIFE Retimer tab.
The value reaches an effect only when a button is pressed: Apply settings / Analyse (bridge `apply()` writes `f(9)`, bridge:145-151,
where `f` is the Motion Align 2 effect on tab 0), Render timing (bridge:325-326). Every one of those writes the MA2 engine and never
touches the Retimer. The only writer of the Retimer Interpolator is `exportRetime` (ER:83/91) from the stored analysis, and it runs
only on Analyse, Create RIFE Retimer or Reset to analysis.

Failure point and root cause: there is no code path from the panel Engine control to the Retimer Interpolator at all. Engine and
Interpolator are two unrelated parameters with different value sets (7 versus 3). On a new layer with no analysis it is worse: `exportRetime`
refuses (`Analyze before creating a retimer.`, ER:7-8; logged 02:32Z), so the Retimer is never even created by the panel.
Also, a manually added Retimer (Effect menu) is created by AE at the stack position AE chooses, not "directly above MA2", so it is not
recognised as the pair by `exportedRetimer` / `directMovie` / `setPairedRetimerEnabled` (they all test the effect at index-1).
Unverified: where AE inserts a hand-applied effect relative to an existing one.

## Behaviour 2: MA2 engine change on the effect while MA2 is disabled

Data flow: Effect Controls edit triggers `PF_Cmd_USER_CHANGED_PARAM` -> `userChangedParam` (MA:3824). For the engine param (index 9)
no branch matches (only Storage, Export, Reset, Analysis (16), Analyze buttons are special). The generic tail (MA:3892-3912) runs only if
Status is Analysed/Uncertain/Pending and then only compares the manifest with the live settings and sets Status to Pending. A new
layer has Status "not analysed", so even that does nothing. `updateParamsUi` (MA:3918-3932) only handles the Analysis row name and
visibility. MA2 being disabled does not stop `USER_CHANGED_PARAM` from arriving; it simply has no engine-related reaction.
Nothing refreshes the panel either: the plug-in never notifies the dock (the dock only polls, see 4).

Failure point and root cause: `userChangedParam` has no handler for `kParamSampling`; no write to the paired Retimer, no panel
event. This is a missing feature, not a bug in an existing handler. A proven building block exists: `exportRetime` is already called from
`userChangedParam` (MA:3831-3848) and writes the Retimer through `AEGP_ExecuteScript`; `setPairedRetimerEnabled` does
the same for the enabled flag.

## Behaviour 3: "Render timing" on a new layer

Data flow: button `data-action="retime"` (index.html:21, tab 0 only) -> `invoke("retime")` (panel.js:256).
Exact first gate, panel.js:262-264:

```
if(action==="retime"){
  if(tab!==0 || !state.layer || !state.comp || !points.length)
    return message("Select the analysed Source layer before rendering timing.",true);
```

`points` is `data.rows`, the saved Target-to-Source rows of the stored analysis. A new layer has none, so `points.length` is 0.
**Error text (derived from code; not in any log): `Select the analysed Source layer before rendering timing.`** The function returns
before `evalScript`, so no write happens: engine not applied, MA2 not disabled, Retimer untouched, nothing logged. This matches the
user's description exactly (error, engine not updated, MA2 still enabled, Retimer as it was).

If an analysis existed, the next gates are: bridge `call` retime (bridge:294-300) "Select the Source layer shown in Motion Align to
render its timing."; `targetIndex` (bridge:120, 312) "Choose a Target for this Source."; `exportedRetimer` (bridge:154-163) "Check the active
RIFE Retimer. Bypass it and enable Motion Align to render saved timing." when a pair exists with a mode/fps structure that is not
Mode 2/native fps; "Timing controls changed. Restore them or use Analyse." (bridge:323) when any of Target, Whole frames, Detect cuts,
Analysis mode, hold or mask differ from the live effect (so any unsaved panel change blocks it); then native
`Choose a different Target.` (PA:157-158) and the render refusals.

Why even a successful Render timing does not give the user's wanted end state:
- Render timing is only "MA2 renders the saved timing with this engine". It disables the Retimer and enables MA2 (bridge:329-336) and
  on success `finish()` does NOT restore the pair (`restoreExport` runs only on cancel or error, bridge:248 and 255). So the result is
  MA2 enabled, Retimer disabled: the opposite of the user's expectation.
- It never writes the Retimer Interpolator or keys (native action 9 calls no `exportRetime`; only action 2 does, PA:217-229).
- With a hand-added pair (MA2 enabled, no analysis, Retimer not above MA2) `exported` is null (bridge:330) so nothing toggles.

## Behaviour 4: panel sync, Read settings, Apply settings

How the panel learns state (all in panel.js / bridge):
- One read per request: `invoke("inspect")` -> bridge `call("inspect")` -> `settings(l,f)` for the CURRENT TAB's effect only
  (`effect(l,[ma,fr,rt][tab],...)`, bridge:~306) and, on tabs 0/1, a native read action (`queue(l,f,1|8)`, bridge:309). The tab is
  chosen by the user (panel.js:322-325); the panel never switches to the tab whose effect is present. On a layer with only a
  Retimer while tab 0 is shown the reply is `Click Add / Connect to apply Shiftloom Motion Align 2.` (bridge:306).
- Automatic refresh: panel.js:404-415, every 1.5 s `stamp()` (`compId:selectedLayerId:app.project.revision`, bridge:194-199); if it
  differs and `readyToRefresh()`, run `inspect`.
- `readyToRefresh` (panel.js:405) requires `!editing` and no focused input/select. `editing` becomes true on ANY input or change in the panel
  (panel.js:326, 328) and becomes false only after an action that returned without error, or with `applied` (panel.js:309-310). So
  after the user changes Engine (or any field) and the next action errors, `editing` stays true and the automatic refresh is off for
  the rest of the session. This is the most likely reason "the panel never updates". (Derived from code, no log.)
- The stamp depends on `app.project.revision`. The code comment assumes that edits bump it (bridge:194). Unverified whether
  a plain parameter edit in Effect Controls changes `revision`; if it does not, edits on the effects can never trigger a refresh.
- The refresh reads only the active tab's effect. Retimer parameters are read only on tab 2 (`readTiming`), MA2 parameters only on
  tab 0. Interpolator (Retimer param 8) is never read by the panel; MA2 Engine and Retimer values are never shown together.

Read settings: action `read` (bridge:`call`, `recoverSelection`, then `settings`, then `queue`). It has more than one failure source
and none is logged unless the native action itself throws (PH:103): `Select one Source layer.` / `Select unlocked footage.`
(bridge:29-30); `Select a layer with one <effect> effect.` for duplicates (bridge:~38 (`effect()`)); `Install Shiftloom Controls and restart After
Effects.` (bridge:177); `AE did not receive the panel command.` after 5 s (bridge:214); native `AE could not match this effect to the
selected layer...` (PH:85) or `Select the layer containing this effect in the timeline.` (PH:35, 48). There is no `dock action 1`
line in the log, so no native read failure was recorded. The exact error the user saw is not available.

Apply settings: `apply` (panel.js:256-290, bridge `apply()`):
- panel.js:276 throws `Read settings before choosing an Analysis mode.` when the Analysis popup is empty. That popup is filled only
  after a successful MA2 read (panel.js:204-214, data.analysis defined). On a layer whose last read found no MA2 (Add / Connect not pressed,
  or only a Retimer present) the popup is empty, so Apply fails at once. This is a likely 99% error on a new layer. (Derived from code.)
- bridge:302 `Selection changed. Read settings for this layer.` when the panel tab or `state.layer` differs from the selection
  (any selection change not yet refreshed, which is common because auto refresh is blocked by `editing`).
- bridge:44 `Use Add / Connect to apply Shiftloom Motion Align 2.` when MA2 is absent.
- `wanted()`/native `applyDockAnalysis` (PA:61-116): `Choose a mask layer in this comp.`, `Choose an Analysis mode.`, etc.
Apply writes only MA2 (engine, cuts, whole, target, analysis, hold). It does not touch the Retimer.

Root cause: the panel is a request/response form around ONE effect (the one of the selected tab). It is not a live view of the effect
stack: no event from AE to the panel exists (the dock polls a coarse stamp), edits flag the form as dirty and block the poll, the
tab is user-chosen, and actions refuse on any mismatch instead of reading the current effect.

## Behaviour 5: manual Retimer edit (Source frame etc.)

Data flow: Effect Controls edit of Source frame (Retimer param 3, `CANNOT_TIME_VARY` set only on Mode and Interpolator, so it may be
keyed). AE re-renders: `retimePre` (RT:84-190) checks out param values (RT:86-93) and Source layers a=floor, b=ceil of the frame;
`retimeRender` (RT:192-253) checks out the two Source frames and runs RIFE (CUDA) through `fr::RifeSession::retimePreview`. The Retimer
has no `USER_CHANGED_PARAM` / `UPDATE_PARAMS_UI` handler (`EffectMain` switch, RT:270-290 handles only sequence setup/setdown, params
setup, pre-render and render), so nothing notifies the panel.

Errors that can occur and where they surface:
- Pre-render: `Check Source fps.` (fps outside 0..1000), `Invalid source time`; host `checkout_layer` error returned to AE and logged
  `pre-render checkout_layer failed ...` (RT:156).
- Render: `RIFE input origins differ.`, `Missing RIFE render context/output`, worker errors (VRAM, runtime not set up) thrown as
  `fr::Error`/`std::exception` -> `setMessage(out, "Shiftloom RIFE Retimer: ...")` (RT:292-299) which AE shows as an error dialog and
  does NOT log. Host checkout failures go back to AE and are logged (retimer-ae.log).
- The two logged lines (host error 517 at time 0, thumbnail size 113x64 against a 1920x1080 request) show the pre-render requests the
  rectangle `{0,0,in->width,in->height}` (RT:143), which is the full layer size, not the downsampled `output_request.rect`. The checkout
  returns the downsampled bounds (113x64) and the pixel checkout then fails with 517. AE retries, so this is silent. It is not
  evidence for the user's edit errors (time 0, defaults). Whether it explains a visible error on a manual edit is unverified.
- No log line exists for the user's own manual edits, so any dialog error text from `setMessage` was not captured.

Does the panel reflect Retimer edits? Only on tab 2 and only through the same stamp poll (4). The Interpolator is never shown.
Panel actions on tab 2 (Set frame key, Use speed, Apply fps, Set span) call `effect(l,rt)` and `writeTiming` etc. and refuse with
`Selection changed. Read settings for this layer.` (bridge:302) when out of date.

Root cause (supported by code, not by a log of the user's edits): no feedback path from the Retimer to the panel; the render path
requests the layer rectangle in full-resolution units even when AE renders at lower resolution; render errors are shown as AE dialogs
without a log entry.

## Consolidated current model and why the user's workflow cannot work

1. Three loosely coupled things: the panel (a form), MA2 (analysis plus baked engine render, enabled or disabled), the Retimer (live
   RIFE on CUDA). The only automatic coupling is one-directional and one-time: Analyse / Create / Reset copy the analysis (keys and
   engine class) into a Retimer placed directly above MA2 and disable MA2.
2. The panel controls MA2 only (tab 0), Frame Repair (tab 1), or Retimer keys (tab 2). It never controls the Retimer Interpolator,
   never carries an engine change between MA2 and the Retimer, and never toggles Enable except inside Render timing (and does not
   restore it).
3. "New layer with both plug-ins added by hand" is not a state the code treats as a pair: no analysis (Create/Render timing refuse),
   possible wrong stack order, panel Analysis popup empty.
4. The panel is a poll with a dirty flag; edits on effects do not reach it unless `app.project.revision` changes and `editing` is false.

## Minimal fix direction (meets the user's stated behaviour)

Principle: one owner for "engine" and "enabled": the panel writes, the effects stay editable, and the panel re-reads the whole
Shiftloom effect set of the selected layer on any change.

A. Small fixes (each bounded, one file area, no new design):
- A1. Remove the `editing` lock from auto refresh (panel.js:6, 309-310, 326-328, 405): refresh whenever the stamp changes; only skip while
  a field has focus and keep what the user is typing. Reset `editing` on any inspect. (panel.js)
- A2. Make `inspect` independent of the tab: bridge `call("inspect")` reads every Shiftloom effect present on the selected layer
  (MA2, FR, Retimer) in one reply and the panel switches to the first tab that has an effect. (bridge.jsx, panel.js)
- A3. Show and write the Retimer Interpolator in the panel (tab 2 control reads r(8), writes it with the other tab-2 actions); show MA2
  engine and Retimer Interpolator on the same row when both exist. (bridge.jsx `readTiming`, `index.html`, `panel.js`)
- A4. Render timing: drop the "analysed layer / points" gate on the panel side, or give it a plain message that names the missing step; after
  success restore the pair (Retimer enabled with updated keys and Interpolator, MA2 disabled) instead of leaving MA2 enabled
  (bridge:`finish` success path, `restoreExport`). (bridge.jsx, panel.js)
- A5. Retimer render: request the rectangle from `output_request.rect` (clamped to the layer) instead of `{0,0,in->width,in->height}`
  and log the error text for dialogs (`setMessage` paths). (RT)
- A6. Engine change on MA2 in Effect Controls: handle `kParamSampling` in `userChangedParam` (MA:3824) by writing the paired Retimer
  Interpolator via the same `AEGP_ExecuteScript` route as `exportRetime` (ER:62-100). Needs a defined map from the 7 MA2 engines to the 3
  Retimer interpolators (the current map: GIMM to 2, BiM to 3, else 1, ER:10-15). (MA, ER)

B. Needs a plan (user decides UX, then a reviewed plan, per project rules):
- B1. The pairing model: how a hand-added Retimer is adopted as the pair (stack order enforcement or a stored link, creation without
  an analysis, "Add / Connect" adding both effects), and which of MA2/Retimer is enabled in each state. A4, A6 and the panel depend
  on this.
- B2. A real change notification from the effects to the panel (instead of the 1.5 s stamp), if `app.project.revision` does not change on
  parameter edits. Needs a verified AE mechanism (idle task or `app.onProjectChanged` equivalent); first verify whether `revision`
  changes on a param edit (one bounded check on Kamino-3 after the plan is approved; this note does not run it).
- B3. The engine semantic for the Retimer: it renders RIFE only on CUDA (Rife.cpp:1098). MA2 engines (RIFE CPU, FFmpeg, Whole frames,
  Automatic) have no Retimer equivalent. The plan must say what the panel shows for them (map, disable, or only GIMM/BiM/RIFE offered).
- B4. Whether the panel stays as a controller or becomes read-only. The user asked for a controller; the above is the controller design.

No fix is verified; all statements marked "derived" or "unverified" are from code reading only.
