# MA2 RIFE Keys & UI Final Code Review (Round 1)

- **Role:** Independent final code reviewer (round 1 of 3). Read-only inspection; no code edited, no builds or apps run.
- **Repo:** `/home/npittas/.t3/projects/shiftloom-motion-align` (`main`, HEAD `9de0c09`).
- **Reference:** `docs/notes/ma2-rife-keys-ui-plan-r2.md` (USER APPROVED r2), `docs/notes/ma2-rife-keys-ui-spec.md`, `docs/notes/ma2-ae-group-facts.md`, `docs/notes/ma2-nuke-hook-facts.md`, `docs/notes/ma2-render-timing-edits.md`, `docs/notes/ma2-twirl-cause.md`.
- **Commits reviewed:**
  - AE (9): `1d8c277` (T1), `71eaf68` (T2), `fdca8b6` (T3), `1171af6` (T3b), `752b36e` (T4), `f35c5dd` (T5), `37b6dcf` (T11), `e34c954` (T12), `9de0c09` (T6b).
  - Nuke (5): `2b91b01` (T7), `0bb175a` (T7b), `b5cc2d7` (T8), `b0f546f` (T9), `2c2765f` (T10).

---

## Findings

### 1. `pairProp` uses `||` instead of `&&`, breaking on empty group markers
- **Severity:** `should-fix`
- **Commit + location:** `71eaf68`, `after_effects/cep/host/bridge.jsx:78-82`
- **Evidence:**
  ```js
  function pairProp(fx,n){
      var g=fx.property(20);
      if(g.propertyType!==PropertyType.PROPERTY||g.numProperties>0)return g.property(n+1);
      return fx.property(21+n);
  }
  ```
  `pairProp` is the runtime resolver replacing P2b to handle both flat (`fx.property(21+n)`) and nested (`g.property(n+1)`) ExtendScript exposure of the `PF_Param_GROUP_START` topic at index 20. Because line 80 joins the two checks with `||`:
  - If After Effects exposes `fx.property(20)` as an empty `PropertyGroup` marker (`propertyType !== PropertyType.PROPERTY` with `numProperties === 0`) while keeping the 24 pair parameters as flat siblings at `21..44`, `g.propertyType !== PropertyType.PROPERTY` is `true` and `pairProp` returns `g.property(n+1)` (`null`). Both `settings()` (`bridge.jsx:94`) and `pin()` (`bridge.jsx:412-417`) then throw `null is not an object` on `.value` / `.setValue`, breaking every dock `Read settings` / `Analyse` / `Render timing` / `Set` / `Remove` call.
  - Conversely, when pairs are genuinely nested under `g`, both `g.propertyType !== PropertyType.PROPERTY` and `g.numProperties > 0` hold (a `Property` has no `numProperties`, so `g.numProperties > 0` cannot be true unless `g` is a non-empty group).
- **Exact fix:** Change line 80 in `after_effects/cep/host/bridge.jsx` from `||` to `&&` (with a null guard on `g`):
  ```js
  if(g&&g.propertyType!==PropertyType.PROPERTY&&g.numProperties>0)return g.property(n+1);
  ```

---

## Verified Clean (Checklist Summary)

### After Effects
- **T1 (`1d8c277`) — Index renumber & collapsed group:** `MotionAlign2AE.h:23,27-52` matches the 46-param layout (`0..9` unchanged, `10` Hold enable, `11` Hold frame, `12` State, `13` Export, `14` Reset, `15` Storage, `16` Analysis, `17` Mask layer, `18` Mask channel, `19` Analysis-set, `20` `PF_Param_GROUP_START` with `PF_ParamFlag_START_COLLAPSED`, `21..44` pairs, `45` `PF_Param_GROUP_END`, `46` count). `PF_OutFlag2_PARAM_GROUP_START_COLLAPSED_FLAG` (`1L << 3`, verified in `third_party/ae-sdk/AfterEffectsSDK/Examples/Headers/AE_Effect.h:1018`) is set consistently in `kOutFlags2` (`0x08021408`), `static_assert` (`MotionAlign2AE.cpp:84`), `globalSetup` (`:3794`), and `MotionAlign2PiPL.r:54`. `drawOptions` (`:1086-1145`) checks out both contiguous runs (`5..11` and `21..44`) plus `{16, 18}` with balanced `DrawCheckout` guards and accurate dock union decoding. No stale literal parameter indices remain in `after_effects_ma2/`, `after_effects/Panel.cpp` (`:124` still reads `5 = kParamDetectCuts`), or `after_effects/PanelHost.inl`.
- **T2 (`71eaf68`) — Dock parameter numbers:** All parameter indices in `bridge.jsx` (`settings` `:85-108`, comment `:131`, `apply` `:140-146`, `pin` `:408-418` with `slot = -1`) match T1's table; no stale `34..42` or `i<34` indices remain. Only the `||` guard in `pairProp` (`:80`) needs the fix in Finding 1.
- **T3 (`fdca8b6`) — Shared Retimer writer & update branch:** Single writer `exportRetime(in, ui, text, updateExisting)` in `ExportRetime.inl`. Update branch guards `idx > 1`, checks `fx(idx-1).matchName === name`, clears keys on `r(3)`, sets `r.enabled = true`, writes Mode 2 / rate / keys / linear interpolation, disables `fx(idx)` (not `idx+1`), and runs `app.endUndoGroup()` via `finally`. Undo labels match (`"Update RIFE Retimer from analysis"` / `"Create RIFE Retimer"`). Both existing Create callers (`MotionAlign2AE.cpp:3833`, `PanelAction.inl:130`) pass `false`.
- **T3b (`1171af6`) — Re-Analyse guard & `directMovie`:** `setPairedRetimerEnabled(..., false)` runs before `AEGP_GetCurrentTimestamp(&capturedAt)` (`MotionAlign2AE.cpp:2463-2465`). `RetimerGuard` re-enables on throw/cancel, disarms on non-`timingOnly` success (`:3334`) so `exportRetime` re-enables, and handles `timingOnly` cleanly (already-disabled Retimer from `bridge.jsx` leaves `armed = false`). `directMovie` (`:1398-1421`) accepts `effectCount == 2` only for disabled `"Shiftloom RIFE Retimer"` at index 0 above `"Shiftloom Motion Align 2"` at index 1.
- **T4 (`752b36e`) — Auto-add/update on Analyse completion:** Effect path (`MotionAlign2AE.cpp:3859-3863`) reads new manifest from `params[kParamState]` inside its own nested `try/catch`, preserving Status and saved analysis on Retimer error. Dock path (`PanelAction.inl:217-228`) runs only for `job.action == 2` (not `9`), not gated on `timingKey`, reads `text = stateTextForDraw(in)` once before `exportRetime` (avoiding reading a moved effect handle), catches Retimer errors via `shiftloomDock.notice(...)`, and keeps `mapping()` and `"N Target frames solved (timing key XXXXXXXXXXXX)"` unchanged.
- **T5 (`f35c5dd`) & T11 (`37b6dcf`) — Reset to analysis (effect + dock):** Both paths call `exportRetime(..., true)` directly with no `analyseNow` and no Status/State write. `Panel.cpp:61` permits action `11` without altering Frame Repair actions `5..8`. `index.html:44` marks the button `data-tabs="0"` (absent on Frame Repair); `bridge.jsx:343` guards `tab === 0`; `bridge.jsx:248` reports `"Retimer reset to analysis"` for action `11` and keeps `"Retimer created"` for action `3`.
- **T12 (`e34c954`) — Render timing uses edited Retimer keys:** `bridge.jsx:153-157` removes the keys-differ refusal while keeping the Mode 2 / native fps check; `bridge.jsx:196` exposes `useRetimer`; `PanelAction.inl:213-214` passes `useRetimer` on action `9`. `MotionAlign2AE.cpp:1000-1010,2789` relaxes same-engine refusal only when `timingOnly && useRetimer`. Lines `2924-2995` verify the paired Retimer at `re.index - 1`, evaluate stream `3` (`"Source frame"`, verified in `RetimeAE.inl:34`) at `tg.compTime[i]` via `AEGP_LTimeMode_CompTime` with proper handle/value disposal, snap within `1e-7` to integer, convert to `Direct`/`Between`, normalize `sourceVeto`/`shots`/`refineReports`/`holdAfter`/`decisions` to satisfy `perf::parseAnalysis` (`Analysis.cpp:332-453`), and call `perf::stageSamples` with zero `engine/perf/` changes. Stale-record refusal (`:3029-3031`) is preserved.
- **T6b (`9de0c09`) — Twirl-open fix:** `applyAnalysisVisibility` (`MotionAlign2AE.cpp:961-964`) removes only the three `PF_PUI_INVISIBLE` rows (`kParamFollow`, `kParamPriority`, `kParamAnalysisSet`), leaving Hold (`!faceOrLips`) and Mask (`!customMask`) visibility unchanged.

### Nuke
- **T7 (`2b91b01`) & T7b (`0bb175a`) — Collapsed Manual matches (dock + node):** `native.py:332-354` collapses Manual matches by default for Motion Align only (`if self.motion:`) using existing `W`/`Qt` imports, keeping Frame Repair un-collapsed. `nuke/Plugin.cpp:440-444` wraps `pairs` in `BeginClosedGroup(f, "manualMatches", "Manual matches")` / `EndGroup(f)`, preserving flat knob name `pairs` with a distinct group name.
- **T8 (`b5cc2d7`) — Shared retimer helper:** `motion_mapping`, `retimer_times`, and `place_retimer` (`native.py:41-118`) match the prior `read_rows`/`output_range`/`create_retimer` math and `source_range` handling identically, import without a `Dock`, keep parent-Group `with` and `nuke.Undo` inside `place_retimer`, tag `shiftloomOwner` (invisible `String_Knob`) only when `update=True`, leave `update=False` untagged, and leave the Frame Repair branch unchanged.
- **T9 (`b0f546f`) — Auto-add/update on Analyze completion:** `nuke/Plugin.cpp:739-746` invokes `script_command` (with `script_unlock()`) only in the `endExecuting()` main-thread success branch after `rk->set_text(...)` and `emitSummary("completed")`, escaping `\` and `'` in `node_name()` and lazily importing `shiftloom_native.native.auto_retimer`. `auto_retimer` (`native.py:121-127`) catches exceptions and prints via `nuke.tprint`.
- **T10 (`2c2765f`) — Dock Reset button:** `native.py:306-307,415-420` shows `"Reset to analysis"` only when `self.motion and node.knob("follow_performance")` (absent on Frame Repair), calls `place_retimer(self.node, True, self.view)`, and raises `"Analyze first."` when no mapping exists.
- **Untouched files:** Verified `git diff 997cdbc..HEAD` has zero changes to `nuke/Shiftloom/{delivery,panel,results,widgets}.py`.

---

## Verdict

**CHANGES REQUIRED** (1 `should-fix` finding: `after_effects/cep/host/bridge.jsx:80` `pairProp` `||` -> `&&`).
