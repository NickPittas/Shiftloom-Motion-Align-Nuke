# Review: Create RIFE Retimer fix (`da3d702`)

**Verdict: PASS**

Reviewed commit `da3d7023436f4060117af39be6f7e5c793df4d54` (`after_effects_ma2/ExportRetime.inl`, 1 line added at `:73`) against diagnosis `docs/notes/ae-create-retimer-debug.md` (`f660ac3`). Source-only review; no builds, runs, tests, or code edits.

## Checks

1. **Guard position (`after_effects_ma2/ExportRetime.inl:70-76`):**
   - Placed at `:73` (`if(!upd&&idx>1&&fx(idx-1).matchName===name)return "OK";`), after validating the layer/comp/lock (`:70`) and confirming `fx(idx).matchName==="Shiftloom Motion Align 2"` (`:72`).
   - Placed before `fx.canAddProperty(name)` (`:75`), before `app.beginUndoGroup(...)` (`:76`), and before any property additions, key removals/writes, or enable/disable toggles (`:79-97`).
   - `idx > 1` guarantees `fx(idx-1)` is in-bounds (1-based ExtendScript `ADBE Effect Parade`, with `fx(idx)` already verified at `:72`).
   - Leaves the existing Retimer (including user-edited keys) and Motion Align 2 untouched, with no unbalanced or empty undo group.

2. **Return value and native caller handling (`after_effects_ma2/ExportRetime.inl:100-114`, `PanelAction.inl:129-132`, `MotionAlign2AE.cpp:3831-3838`):**
   - `AEGP_ExecuteScript` passes `nullptr` for `outResultPH0` and checks only `code == A_Err_NONE` and an empty `err` handle (`size <= 1`). Returning `"OK"` exits the IIFE cleanly with no thrown error, matching the existing reuse (`:88`) and create (`:98`) returns.
   - `exportRetime` returns normally without throwing. Dock action 3 (`PanelAction.inl:130`) completes cleanly through `dock::dispatch` (`after_effects/PanelHost.inl:101-102`), and Effect Controls `kParamExport` (`MotionAlign2AE.cpp:3835`) returns `PF_Err_NONE` without an error message.

3. **Effect `matchName` comparison:**
   - `ExportRetime.inl:71,73` compares `fx(idx-1).matchName === "Shiftloom RIFE Retimer"`, matching `after_effects_fr/RetimeAE.inl:5` (`retimeName[] = "Shiftloom RIFE Retimer"`), `after_effects_fr/RetimePiPL.r:45` (`AE_Effect_Match_Name { "Shiftloom RIFE Retimer" }`), `after_effects/cep/host/bridge.jsx:26` (`rt = "Shiftloom RIFE Retimer"`), and the existing `reuse` check at `ExportRetime.inl:74`.

4. **Caller behavior (`updateExisting` true vs false):**
   - `updateExisting = false` (dock action 3 at `PanelAction.inl:130`, Effect Controls `kParamExport` at `MotionAlign2AE.cpp:3835`): returns `"OK"` without modifying the layer when a Retimer is already directly above Motion Align 2; falls through to the unchanged create path when none is directly above it.
   - `updateExisting = true` (Analyse at `PanelAction.inl:221`, `MotionAlign2AE.cpp:3862`; Reset at `PanelAction.inl:135`, `MotionAlign2AE.cpp:3843`): `!upd` is `false`, so `:73` is skipped and behavior is unchanged.

5. **Dock post-action path (`after_effects/cep/host/bridge.jsx:34-38,244-264`):**
   - After dock action 3 (`bridge.jsx:347`) succeeds without adding a second Retimer, `finish()` (`:251`) sets `state.tab = 2` and runs `readTiming(l, effect(l, rt))`.
   - `effect(l, rt)` (`:34-38`) finds the single existing `"Shiftloom RIFE Retimer"` without hitting the duplicate throw at `:37`, reads its timing curve (preserving user-edited keys), and completes with no error.
