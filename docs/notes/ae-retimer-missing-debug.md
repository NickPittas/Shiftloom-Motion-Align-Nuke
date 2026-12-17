# AE: Retimer "missing" after Analyse/Create, and Frame Repair Create "Object is invalid" (debug, 2026-12-17)

Diagnosis from code (HEAD 7d96553) and the Kamino-3 log only. Nothing was run, changed or reproduced on Kamino-3 (only the log was read).

## Short answer

1. **The Retimer was most likely created and is on the layer; the aftereffectsmcp read is the odd one out.** The native export has no failure path that leaves the effect stack unchanged without an error line. The dock's own Create result handler needed exactly one Retimer and found it (see Q1). Confidence: medium-high. One read of the Effect Controls (or the MCP read with `enabled` flags) would settle it.
2. **Frame Repair Create fails at `bridge.jsx:440`.** `original(1).value` reads a property of the Frame Repair effect object that was fetched *before* `fx.addProperty(rt)` (`:437`) changed the effect stack. That line was added by T13 (97e7e2b) and is the only new use of the stale object. The `catch` then removes the half-built Retimer (`:450`), so Frame Repair leaves nothing behind. Confidence: high on the line, medium-high on "stale after addProperty" (AE's exact invalidation rule is not documented, but the error and the new line match).

## Q1 Where the Retimer goes, and why nothing looks missing

Path (Analyse, dock action 2): `bridge.jsx:324` `queue(l,f,2,...)` sends `layer=l.id`, `comp=l.containingComp.id` of the selected layer. The native idle hook (`Panel.cpp:149-152`, runs after `bridge.call` returned, outside its undo group) calls `panelAction` (`PanelAction.inl:216-226`), which calls `exportRetime(in, ui, text, true)`.

- Target: `ExportRetime.inl:60` `reacquire(ui)` finds the comp by item id, the layer by layer id, and the Motion Align 2 instance by Detect-cuts stream id (`MotionAlign2AE.cpp:2105-2180`). `re.index` is the AEGP 0-based effect index, the script uses `idx=re.index+1` (ExtendScript 1-based, same stack order). Same layer and comp as the dock's selected layer. No other comp or layer can be hit.
- Script (`ExportRetime.inl:67-100`): checks `fx(idx)` is Motion Align 2. If a Retimer is directly above (`fx(idx-1)`) it reuses it (`upd=true`): clears keys, `enabled=true`, sets keys, then `fx(idx).enabled=false` (Motion Align off). If not, `fx.addProperty(name)` appends the Retimer at the end, sets its values and keys, `r.moveTo(idx)` puts it directly above Motion Align 2 (Motion Align moves to `idx+1`), then `fx(idx+1).enabled=false`.
- The effects the dock created are not removed anywhere except `ExportRetime.inl:98` (`catch`: `fx(added).remove(); throw e`), which also throws, so the native side sees a script error. `retimerGuard` (`MotionAlign2AE.cpp:2462`, `:3336`) only toggles `enabled` on a Retimer that already exists and re-enables it; it never removes or adds one. Undo groups are only wrapped around the script; nothing undoes it afterwards.
- Errors from Analyse's `exportRetime` go only to `notice()` (`PanelAction.inl:219-224`), with **no** `diag` line. So a failed auto-add during Analyse would be silent in the log and only show as a status notice.
- Errors from Create (action 3) are not swallowed: `dispatch` writes `dock action 3: <error>` to the log (`PanelHost.inl:105`). The log (`motion-align-ae.log`, last write 05:23:25 local = 03:23:25Z) ends at `analyseNow: publish done` / `shot 1: kT 50 ...` and has **no** `dock action 3` line after it (the last `dock action 3` is at 02:32:03Z, "Analyze before creating a retimer", an old attempt). So the Create at 05:2x did not fail natively: the script returned OK.
- With the da3d702 guard (`ExportRetime.inl:73`): if Analyse already put a Retimer above Motion Align 2, Create returns OK without touching anything. If no Retimer existed, Create adds one (creates, moves, disables Motion Align). Either way a Retimer exists directly above Motion Align 2 after a successful Create.
- The dock result handler proves the same thing: for Create (id 3) `finish` (`bridge.jsx:251`) runs `readTiming(l, effect(l,rt))`, and `effect()` (`bridge.jsx:34-38`) throws if there are zero (`Use Add / Connect to apply ...`) **or** two Retimers. The dock showed no error, so, if that click ran id 3, there was exactly one Retimer.
- Why "no Retimer" was read: unknown. Nothing in the export leaves a Retimer disabled-and-hidden: after a successful export the Retimer is **enabled** and **Motion Align 2 is disabled** (`ExportRetime.inl:84` and `:97`). If the read tool lists only enabled effects it would show a Retimer and not Motion Align, the opposite of what it showed; if it shows all effects it must list both. So either the read tool cannot see the new effect (stale layer/effect cache, reading a different layer or comp than `activeItem.selectedLayers[0]`) or the layer really has no Retimer, which the log and the dock result contradict.
- The only silent-no-op path is Analyse's own try/catch. If Analyse's export failed (for example `canAddProperty` false because the Retimer effect is not installed), no Retimer would exist after Analyse, but then Create's `canAddProperty` check would fail too (`ExportRetime.inl:75`, error `Missing RIFE Retimer`) and log `dock action 3:`. That line is absent.

### "Retimer reset to analysis"

The string exists only at `bridge.jsx:253` for `job.id===11` (the **Reset to analysis** button, `index.html:44`, `data-tabs="0"`, right under Create). Create is id 3 and its finish message is "Retimer created" (unless the native `summary` sets `job.result`; nothing does). So the click that produced this text ran action 11, not 3. `exportRetime(..., true)` with no Retimer present also **creates** one (reuse is false, so it falls to the add path), so Reset also leaves a Retimer. The tab switch to RIFE Retimer comes only from id 3's `state.tab=2` (`bridge.jsx:251`) or from a click on that tab (which clears the message, `bridge.jsx:292`). The observed pair (tab 2 plus Reset text) is not produced by one action in the code: two clicks, or a mislabelled observation, are the likely explanation. I could not resolve this from code. It does not change the conclusion: every successful id 3 or id 11 path ends with a Retimer above Motion Align 2.

## Q2 What could make a Retimer exist yet look absent

Nothing in code hides it. States after export: Retimer enabled, directly above Motion Align 2, Motion Align 2 disabled. During Analyse the Retimer is briefly disabled (`setPairedRetimerEnabled(false)`, `MotionAlign2AE.cpp:2463`) and re-enabled by `exportRetime` or by the guard on failure. The pre-existing project warning (`effect control conversion required in "Shiftloom Motion Align 2"`) affects Motion Align's saved controls, not the Retimer, and is unrelated to where the Retimer goes.

## Q3 Frame Repair "ReferenceError: Object is invalid"

Path: dock Create on tab 1 -> `bridge.jsx:347` `action==="export"` with `tab!==0` -> `exportRepairs(l)` (`bridge.jsx:424-452`, host script, not native; so there is no native log line, which matches the log).

```
425  var original=effect(l,fr), idx=original.propertyIndex, ...
437  var fx=...("ADBE Effect Parade"), r=fx.addProperty(rt), j=r.propertyIndex;   // stack changes here
439  r(1).setValue(3); r(4).setValue(1/fd);
440  var eng=original(1).value;      // <- uses the object fetched at 425, after addProperty at 437
449  r.moveTo(idx); j=idx; fx(idx+1).enabled=false;
450  catch(e){ if(j) fx(j).remove(); throw e; }
```

`original` is a PropertyGroup held across `addProperty`. `:440` was added by T13 (97e7e2b, `git show 97e7e2b -- after_effects/cep/host/bridge.jsx`); everything else in the function existed before. The error is thrown inside the `try`, so the catch removes the new Retimer and rethrows; Frame Repair's own stack is unchanged and the dock shows the raw message. The same function uses `fx(idx)` (fresh lookup) for the read at `:451`, which is safe. The native Motion Align export script (`ExportRetime.inl`) does not keep any pre-add effect object, so it does not have this problem.

## Q4 Smallest fixes

1. **Frame Repair Create** (`bridge.jsx` `exportRepairs`): read the engine value into a number **before** `fx.addProperty(rt)`, for example `var eng=original(1).value;` right after line 425 (with the other values read from `original`), and use `eng` at `:440`. No other change. Confidence: high that this removes the error (the value is read before the stack changes). Unknown: whether `r(8)` (Retimer interpolator) accepts the mapped value; it is only set when `numProperties>=8`, same as before.
2. **Silent export failures in Analyse** (`PanelAction.inl:219-224`): also write the message with `diag(...)` in that catch (as `dispatch` does), so a failed auto-add is visible in the log. No behaviour change otherwise. This is a diagnosis aid, not a fix for the reported symptom.
3. **No code fix for the "missing Retimer"** is justified until one read confirms it is really missing. A read-only check: on layer 1 list all effects with name, matchName and `enabled` (expected: `Shiftloom RIFE Retimer` enabled, `Shiftloom Motion Align 2` disabled), preferably by looking at the Effect Controls panel, not only the MCP read. If a Retimer is present, the earlier "no Retimer" reads were wrong and the Create flow is working as designed (Analyse adds it, Create keeps it).

## Unknowns

- Why the aftereffectsmcp read showed no Retimer (not reproducible from code).
- Which button produced "Retimer reset to analysis" together with the RIFE Retimer tab.
- Whether Analyse's silent catch fired (no log line exists for it); the next Analyse should show the notice if so.
