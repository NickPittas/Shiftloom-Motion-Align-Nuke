# MA2: why the effect twirls open after Analyse (T6a, code trace only)

Read-only trace of committed HEAD (997cdbc). No P1 observation exists (the user forbade more in-app checks), so nothing below is tied to a twirling / non-twirling row. Items marked READ were read in the code; items marked INFERRED are about After Effects behaviour and were not verified.

Files: `A` = after_effects_ma2/MotionAlign2AE.cpp, `P` = after_effects_ma2/PanelAction.inl, `H` = after_effects/PanelHost.inl, `B` = after_effects/cep/host/bridge.jsx.

## 1. Calls that write stream values/flags or select, per Analyse path (READ)

No `selected=true`, `setSelected`, keyframe or expression write runs in any Analyse path. `B:63` (`candidate.selected = true`) is a layer selection in `recoverSelection` (read action only). Nothing in C++ selects properties. Remaining writers:

### Path 1: effect button Analyse (`userChangedParam`, A:3660 `kParamAnalyze` -> `analyseNow(in, params, ui)`)
- A:3667-3691 `setStatus` -> `params[Status].change_flags |= CHANGED_VALUE` (A:799-801). Status write on every outcome.
- A:3132-3134 (`callbacks.switchManifest`) `params[State].u.arb_d.value = replacement` + `CHANGED_VALUE`. State write.
- No `AEGP_SetStreamValue`, no script, no Target write (Target is only read, A:2285-2299).
- After the command AE sends UPDATE_PARAMS_UI -> `updateParamsUi` A:3722-3738 -> `refreshAnalysisVisibility` (A:3732); Status changed -> custom-UI DRAW of rows Status/Results -> `handleEvent` A:1238 -> `refreshAnalysisVisibility`. Each ends in `applyAnalysisVisibility` (A:933-962) = `AEGP_SetDynamicStreamFlag(HIDDEN)` only where the flag read back differs (A:956-958).

### Path 2: dock Analyse (action 2) and Path 3: dock Render timing (action 9) (`panelAction`, P:147-228; identical code, `timingOnly = action==9`)
- B:132-138 `apply()` (called for `action==="analyse"` at B:~310-330): ExtendScript `f(1).setValue` only if the index differs; **`f(9).setValue(engine)`, `f(5).setValue(cuts)`, `f(6).setValue(whole)` unconditionally** (B:135-136). Action 9 (`retime`) skips `apply()` and writes only `f(9)` when it differs (B:317).
- P:164-171 Target: **`AEGP_SetStreamLayerParamAndStageValue(Target, ALL_EFFECTS)` unconditionally on every Analyse / Render timing** (fallback `AEGP_SetStreamValue` P:171).
- P:61-115 `applyDockAnalysis`: `dockSet` (P:50-59) writes Analysis/AnalysisSet/Follow/Priority only when Analysis changed, mask layer P:99, mask channel P:101, Hold P:109-112; each only when the value differs (`dock::number(...) == value` early return). Ends with `applyAnalysisVisibility(...)` at P:115 (flags written only where they differ).
- P:196 mask layer `SetStreamLayerParamAndStageValue` unconditional, Custom Mask only.
- Publish: A:3129 `dock::publish(State, replacement, Status, ...)` -> H:184 `AEGP_SetStreamValue(State)` and H:193 `AEGP_SetStreamValue(Status)`, always (inside `AEGP_StartUndoGroup("Shiftloom result")`, H:182). Cancel: `dockSet(Status, kStCancelled)` P:217/222.
- Dock finish (B:243-245) only reads (`settings`).

### Common to all three paths
State + Status value changes, and the `refreshAnalysisVisibility` triggers (updateParamsUi, handleEvent draw). Dock-only extras: Target stage write, `f(9)/f(5)/f(6)` setValue, publish via `AEGP_SetStreamValue`.

## 2. Most likely cause(s)

**Cause 1 (most likely, INFERRED): the hidden-flag rewrite in `applyAnalysisVisibility` (A:938-962), which fires on every Status/Results draw and every UPDATE_PARAMS_UI, i.e. repeatedly during and right after Analyse on every path.**
Why: this is the only code that runs on all three paths and re-touches the timeline's property tree itself (a hidden-flag change makes AE rebuild that effect's stream tree in the Timeline, and a rebuilt effect group comes up expanded). The writer is guarded by `GetDynamicStreamFlags` (A:956-957), but three of its seven rows (`kParamFollow`, `kParamPriority`, `kParamAnalysisSet`, A:944-946) are declared hidden via `PF_PUI_INVISIBLE` (A:588-589, 661), not via the AEGP flag. If AE does not report `AEGP_DynStreamFlag_HIDDEN` for a `PF_PUI_INVISIBLE` row, the guard compares "not hidden" against `hidden=true` on every call and writes the flag on **every** refresh (3 always-hidden rows x every draw/update). Not verified: whether `AEGP_GetDynamicStreamFlags` returns HIDDEN for `PF_PUI_INVISIBLE` params. The Hold/Mask rows are guarded correctly and only write when the mode changes.

**Cause 2 (INFERRED, dock paths only): unconditional value writes the dock makes even when nothing changed**: Target stage write P:164-171, `f(9)/f(5)/f(6)` setValue B:135-136, State/Status `SetStreamValue` H:184/193. AE reveals/twirls a property it modifies from script/AEGP in some builds; this would explain the dock Analyse, not the effect button (button path has none of them).

Because the user reports it "when analysis starts" and the effect-button path has only Status/State change flags plus the visibility refreshes in common with the dock, Cause 1 is the only candidate covering both paths; Cause 2 may additionally contribute in the dock.

## 3. Smallest change (T6b; does not change Analysis-mode visibility)

1. `A:933-962` `applyAnalysisVisibility`: remove the three always-hidden rows (`kParamFollow`, `kParamPriority`, `kParamAnalysisSet`, A:944 and A:946), keep Hold enable/frame and Mask layer/channel (mode dependent). They are already invisible through `PF_PUI_INVISIBLE`; behaviour for Hold/Mask rows is unchanged. If after T1 the group/param indices change, the same three rows go.
2. If a twirl remains (dock only): make the dock writes conditional, same pattern as `dockSet`: P:164-171 write Target only when the live Target id/stage differs (read via `AEGP_GetStreamLayerParamAndStageValue`, as P:187-190 already does for the mask); B:135-136 add `if(f(9).value!==input.engine)` / `if(f(5).value!==+input.cuts)` / `if(f(6).value!==+input.whole)` like B:134 and B:317. The dock publish (H:184/193) must still write the result; leave it.
3. If Cause 1 is wrong the change in 1 is harmless; a cheap diagnostic before touching more: the existing `diag()` at A:959 only logs failures, so add nothing; simply see whether the twirl persists after step 1 (user-run check).

## 4. Confidence

- Call inventory per path: high (READ).
- That no code selects properties or touches keyframes/expressions during Analyse: high (READ, whole of A/P/H/B grepped).
- Cause 1 is the twirl source: low-to-moderate (~40%). It depends on the unread AE behaviour that `PF_PUI_INVISIBLE` rows report no HIDDEN dynamic flag, and on a hidden-flag write expanding the effect group.
- Cause 2 (dock unconditional writes): low (~20%) as the twirl source; it cannot explain the effect-button path.
- Remaining ~40%: AE twirling after the effect's State/Status values or custom-UI redraw change, which this repo cannot avoid short of not writing them. If steps 1-2 do not fix it, the next step is an AE observation (P1 rows), not more reading; that is the stop condition for T6a.
