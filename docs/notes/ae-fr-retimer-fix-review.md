# Review: Frame Repair Create Retimer fix & Analyse retimer error log (`6b3f081`)

**Verdict: PASS**

Reviewed commit `6b3f08104248c272aabe1e7816ca8ceb7c13fd8c` (`after_effects/cep/host/bridge.jsx` and `after_effects_ma2/PanelAction.inl`) against diagnosis `docs/notes/ae-retimer-missing-debug.md` (`edad1d7`). Source-only review; no builds, app runs, tests, or code edits.

## Checks

1. **`after_effects/cep/host/bridge.jsx` — `exportRepairs(l)` (`:424-452`):**
   - `eng = original(1).value` is now read at `:425` immediately alongside `idx = original.propertyIndex`, before `fx.addProperty(rt)` (`:437`) mutates `ADBE Effect Parade`. `original` is not referenced anywhere after `:425`.
   - Engine-to-Retimer Interpolator mapping at `:440` (`if(r.numProperties>=8)r(8).setValue(eng===4?2:(eng===5?3:1));`) is unchanged: Frame Repair `4` (GIMM-VFI) → `2`, `5` (BiM-VFI) → `3`, else → `1` (RIFE), matching `after_effects/cep/panel.js:121` and `after_effects_ma2/ExportRetime.inl:10`.
   - **Audit of all other references across `fx.addProperty(rt)` (`:437`) and `r.moveTo(idx)` (`:449`):**
     - `original` (`:425`): used only at `:425`, never after `:437`.
     - `markers` (`:425`): used only in the marker scan loop (`:428-429`), never after `:437`.
     - `idx`, `eng`, `fd` (`:425`) and `runs` (`:427-436`): primitive numbers and plain JS arrays.
     - `l` (layer parameter): adding/moving an effect in `ADBE Effect Parade` does not invalidate the owning `Layer` object; `l.startTime` (`:442, :448`) and `readTiming(l, ...)` (`:451`) remain valid.
     - `fx` (`l.property("ADBE Effect Parade")` at `:437`): named layer group (not an indexed child of itself); remains valid across `addProperty` and `moveTo`, matching `ExportRetime.inl:71-97`.
     - `r` (`:437`) and `mix` (`:446`): used only in `:439-449` up to `r.moveTo(idx)` and never dereferenced after `moveTo`.
     - Index math (`:449-451`): `fx.addProperty(rt)` appends Retimer at `j = N + 1 > idx` (with Frame Repair at `idx`); `r.moveTo(idx)` places Retimer at `idx` and shifts Frame Repair to `idx + 1`. Updating `j = idx` immediately after `moveTo` keeps `catch` (`fx(j).remove()`) pointing at the new Retimer, fresh `fx(idx+1).enabled = false` disables Frame Repair, and fresh `fx(idx)` passed to `readTiming(l, fx(idx))` (`:451`) reads the moved Retimer cleanly without modifying the stack.
   - No other pre-add or post-move stale reference exists in `exportRepairs`.

2. **`after_effects_ma2/PanelAction.inl` — Analyse auto-export catch (`:220-228`):**
   - `diag(std::string("analyse: retimer export failed: ") + e.what());` added at `:223`.
   - Compiles in context: `PanelAction.inl` is included solely at `after_effects_ma2/MotionAlign2AE.cpp:3812`, after `void diag(const std::string& msg)` is defined at `MotionAlign2AE.cpp:265` in the same scope; `<string>` is already in scope and `e` is `const std::exception&` (same idiom as `MotionAlign2AE.cpp:3870`).
   - No behaviour change: `diag` catches all internal exceptions (`MotionAlign2AE.cpp:278`), runs only on the Analyse path, and control continues identically to the dock `notice(...)` script call (`:224-227`).
