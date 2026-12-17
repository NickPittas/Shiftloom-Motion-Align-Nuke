# AE dock "Create RIFE Retimer" ends in "Select a layer with one Shiftloom RIFE Retimer effect." (debug, 2026-12-17)

Diagnosis from code and the Kamino-3 log only. Nothing was run, changed or reproduced.

## Cause (confidence: high on mechanism, medium on the exact layer state; see Unknown)

Create always adds a **new** Retimer, but Analyse already added one. The Create result handler then looks for exactly one Retimer and finds two.

1. Analyse (dock action 2) now adds or updates the paired Retimer itself, commit 752b36e (`after_effects_ma2/PanelAction.inl:216-226`: `exportRetime(in, ui, text, true)`, "Like adding RIFE"). After the three successful Analyse runs the layer already has one "Shiftloom RIFE Retimer" directly above Motion Align 2. The Analyse failure path swallows errors into `notice()`, so a failed auto-create there would stay silent.
2. The dock button `Create RIFE Retimer` (`index.html:43`, `data-action="export"`, `data-tabs="01"`) runs `bridge.jsx:347` `action==="export"` with tab 0, which calls `queue(l,f,3)`. Native action 3 is `PanelAction.inl:129-131`: `exportRetime(in, ui, stateTextForDraw(in), false)`. `updateExisting=false` selects the **create** branch of `ExportRetime.inl`: `reuse=upd&&...` is false, so it runs `fx.addProperty("Shiftloom RIFE Retimer")`, sets the keys, `moveTo(idx)` and disables Motion Align. A second Retimer is added. The native script returns OK, so there is no native error.
3. The native action completes and `bridge.jsx` `finish()` runs (`bridge.jsx:251`): `if(!job.cancelled && job.id===3){state.tab=2;readTiming(l,effect(l,rt));}`. `effect(l,name)` (`bridge.jsx:34-38`) counts every effect with that matchName and throws `Select a layer with one <name> effect.` on the second one. The line is `bridge.jsx:37`.
4. The catch in `finish` stores `state.error`. `state.tab=2` was already set, so the panel (`panel.js:198`) switches to the RIFE Retimer tab and shows the error. That matches what was seen.

So the refusal is not a lookup before creation, not a wrong layer, and not a regression in the dock. It is a result handler running after a second Retimer was created. The dock works only when no Retimer exists yet, which was the old behaviour before 752b36e.

The Effect Controls "Create RIFE Retimer" button has the same duplicate behaviour: `MotionAlign2AE.cpp:3835` `exportRetime(..., false)`. It shows no dock error but leaves two Retimers.

Not a regression from MT2 (68bd4dd, 3e4e0ea), T13 (cc9d18c, 97e7e2b), T9a/T9b or T7. Those do not touch the create/finish path above. The cause is the combination of 752b36e (Analyse auto-creates) with the unchanged create-always callers (action 3 from `8fa1faf`).

## Log (question 2)

`motion-align-ae.log` ends at 03:10:23Z with `analyseNow: publish done` and `shot 1: kT 50 ...`. There are no later lines. No "dock action", "retime" or "export" lines exist for the create. `exportRetime` and `panelAction` log nothing, so the log cannot show the create click. The log is neither evidence for nor against the diagnosis.

## Smallest fix

- `after_effects_ma2/PanelAction.inl:130` (`panelAction`, `job.action == 3`): pass `true` instead of `false` to `exportRetime`. The existing reuse branch then updates the Retimer above Motion Align 2 (keys, rate, model, enabled, Motion Align disabled) and creates one only when none is directly above it. `finish` then finds exactly one Retimer.
- Same one-word change at `after_effects_ma2/MotionAlign2AE.cpp:3835` (effect-button `kParamExport` branch) so both buttons behave the same and never duplicate.
- No change to `bridge.jsx`, `panel.js` or `index.html`.

Side effect to accept or decide: with `true`, pressing Create after the user edited the Retimer keys resets them to the analysis (same as the Reset button, action 11). If Create should leave an existing Retimer alone, instead add `|| state-of-layer` handling in the host. That is a design choice, not part of the smallest fix.

An AE build of `ShiftloomMotionAlign2AE` is needed for the first two lines (native); no dock files change.

## Unknown

- The evidence says "no Retimer effect on any layer per an AE read", which conflicts with Analyse having added one. If that read happened **before** the Create click, or before the Analyse auto-create, the diagnosis holds and the layer should now show two Retimers, with the second above Motion Align and Motion Align disabled (undo group "Create RIFE Retimer"). If the read happened **after** the click and showed zero, the second add did not persist, which this code cannot explain. Then the Analyse auto-create would have failed silently into `notice()` and `bridge.jsx:37` would need another duplicate source. A read-only count of "Shiftloom RIFE Retimer" effects on layer 1 settles it (2 = this diagnosis).
- I did not check what AE does with undo grouping for the two nested `beginUndoGroup` calls; not needed for the cause.
