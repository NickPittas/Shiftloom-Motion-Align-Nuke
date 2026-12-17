# AE Panel Controller — Independent Final Diff Review (Round 1 of 3)

- **Role:** Independent Reviewer (T17, round 1)
- **Repo:** `/home/npittas/.t3/projects/shiftloom-motion-align` (`main`)
- **Commit range reviewed:** `3172293..4795eec` (12 commits: `f67f591`, `38f8f48`, `e174f1c`, `2b1a66a`, `07817ae`, `b6aae80`, `67bdd67`, `2523579`, `48782a7`, `b274c24`, `0802b12`, `4795eec`)
- **Spec & facts:** `docs/notes/ae-panel-controller-plan-r3.md` (USER APPROVED r3), `docs/notes/ae-panel-controller-facts.md` (T1), `docs/notes/ae-panel-controller-progress-facts.md` (T2)
- **Verdict:** **FAIL** (3 findings in `after_effects/cep/host/bridge.jsx` and `after_effects/cep/panel.js`; native C++ targets and `scripts/windows/install-ae.ps1` pass source & compile-correctness review)

---

## Findings

### F1 — `after_effects/cep/host/bridge.jsx:63-68` (`shownRetimer`): hand-added Retimer hidden when Motion Align 2 is on the layer
- **What is wrong:** `shownRetimer(l)` returns `all.length===1&&!scan(l,ma).length?all[0]:null`. Although this matches a contradictory sentence in plan r3 D1 (`ae-panel-controller-plan-r3.md:59`), it directly violates plan r3 V11 (`ae-panel-controller-plan-r3.md:411`) and the binding user decisions (decisions 1 and 8, and the Interpolator picker rule: edit the plug-in-made Retimer when it exists, else the single Retimer).
- **Concrete failure:** On a layer with Motion Align 2 and a single hand-added Retimer (no plug-in-made Retimer yet):
  1. Opening the RIFE Retimer tab shows `"Click Add / Connect to apply Shiftloom RIFE Retimer."` instead of showing the hand-added Retimer and its Interpolator / Source frame controls (fails V11 and decision 1).
  2. `syncRetimer(l)` (`bridge.jsx:98-105`) leaves `state.retimer = false`, which gates off `pollRetimerStatus()` (`panel.js:279`), so no `"Interpolating frame N · <engine>"` progress bar appears while that hand-added Retimer computes a frame (fails decision 8).
- **Minimal fix:** Change `bridge.jsx:67` to `return all.length===1?all[0]:null;` (and update the comment at line 62). Every automatic/plug-in write (`engine` sync at `bridge.jsx:367`, the `retimerUses` caption via `state.retimerOwn` at `panel.js:214`, Analyse/Create/Reset, and Frame Repair Create) already uses `retimerOf(l, ...)` (own Retimer only), so the hand-added Retimer stays untouched by Engine sync / Analyse / Create / Reset, Motion Align 2 stays enabled, and once an own Retimer exists `retimerOf(l, false)` still takes precedence (V13).

### F2 — `after_effects/cep/panel.js:327, 351` (`invoke` / `reply`): Retimer progress bar disappears mid-render when a fast action (`inspect`) completes
- **What is wrong:** `invoke()` sets `locked = true` without calling `endInterpolating()`, and `reply()` unconditionally sets `$("monitor").hidden = true` without clearing `interpolating`. Because `showInterpolating()` (`panel.js:266-274`) unhides `#monitor` only inside `if (!interpolating)`, any synchronous action that completes faster than the 400 ms retimer timer leaves `interpolating` stuck `true` while `#monitor` is hidden (and leaves `#cancel`/`#percent` hidden and `savedText` stale).
- **Concrete failure:** During V10/V7, editing Retimer Source frame in Effect Controls on an uncached GIMM-VFI or BiM-VFI frame starts SmartRender immediately (`busy` written). Within 400 ms `pollRetimerStatus()` sets `interpolating = true` and shows `#monitor`. At ~1.5 s the stamp poll detects the edit and runs `invoke("inspect")`, which returns synchronously (~20 ms) before the next 400 ms tick; `reply()` runs `render(data, "inspect")` and sets `$("monitor").hidden = true; locked = false;` while `interpolating` remains `true`. On subsequent 400 ms ticks `showInterpolating()` skips the `if (!interpolating)` branch, so the indeterminate progress bar stays hidden for the rest of the render and `endInterpolating()` later restores the stale pre-`inspect` status text. The same happens if the user clicks `Set frame key` or changes `#interp` while a previous frame is computing.
- **Minimal fix:** Call `endInterpolating();` in `invoke()` when setting `locked = true` (`panel.js:327`). That resets `interpolating`, `#monitor`, `#cancel`, `#percent`, and `#status` cleanly before any action runs; once `reply()` unlocks, the next `pollRetimerStatus()` tick re-enters `showInterpolating()` with the fresh `savedText` and unhides `#monitor`.

### F3 — `after_effects/cep/host/bridge.jsx:391-396` and `bridge.jsx:75-80` (`export` without analysis, tab-2 `connect`): panel-created own Retimer leaves Motion Align 2 enabled and sits below it
- **What is wrong:** On a layer that already has Motion Align 2 (no analysis yet), clicking **Create RIFE Retimer** on tab 0 (`action === "export"` with `state.rows.length === 0`, lines 391–396) or **Add / Connect** on tab 2 (`pick(l, 2, true, false)`, lines 75–80) calls `retimerOf(l, true)`, which appends the plug-in-made Retimer (`RIFE Retimer (Shiftloom)`) at the bottom of the Effect Parade (below Motion Align 2) and leaves Motion Align 2 enabled (and does not re-enable an existing disabled own Retimer in `export`).
- **Concrete failure:**
  1. Violates user decision 2 and D1 (`ae-panel-controller-plan-r3.md:9, 35, 61`): when a plug-in-made Retimer is added from the panel on a layer that already has Motion Align 2, the own Retimer must take control and Motion Align 2 must be disabled.
  2. Because the new own Retimer lands below Motion Align 2 instead of directly above it (D1:62), running a Follow Performance (Face/Lips) + RIFE CUDA / GIMM-VFI / BiM-VFI Analyse afterwards fails in `directMovie` (`after_effects_ma2/MotionAlign2AE.cpp:1418`, which checks `n0=="Shiftloom RIFE Retimer" && !a0 && n1==ma2::kMatchName`) with `"Follow RIFE needs one movie on Source with no masks or other effects."`.
- **Minimal fix:** Mirror `exportRepairs` (`bridge.jsx:487-504`):
  - In `bridge.jsx:391-396`: check `var had=retimerOf(l,false),idx=f.propertyIndex,made=retimerOf(l,true); if(!had){made.moveTo(idx);made=retimerOf(l,false);} made.enabled=true;effect(l,ma).enabled=false;`.
  - In `bridge.jsx:75-80` (`pick`, when `tab===2 && !r && create`): after `r=retimerOf(l,true)`, if `var m=effect(l,ma,false,true)` exists, run `r.moveTo(m.propertyIndex);r=retimerOf(l,false);effect(l,ma).enabled=false;` and `r.enabled=true;`. Neither path touches any hand-added Retimer.

---

## Rulings on Specific Review Points

1. **Status-file contract (`RetimeAE.inl` vs `bridge.jsx`/`panel.js`):** Path (`%LOCALAPPDATA%\ShiftloomPlugins\logs\retimer-status.txt`) and line format (`busy <engine> <frame>` with `%.2f` / `idle`) match between `after_effects_fr/RetimeAE.inl:44-80,266-269,327-331` and `after_effects/cep/host/bridge.jsx:119` + `after_effects/cep/panel.js:278-286`. `retimeStatusMutex` is held only inside `RetimeBusy` ctor/dtor and `PF_Cmd_GLOBAL_SETUP` around the counter update and file write, never across host callbacks (`PF_ABORT`, checkouts) or `fr::RifeSession::retimePreview`. `PF_PROGRESS` is correctly omitted per T2 (`unknown`) and T14. However, `panel.js` has Finding **F2**.
2. **`shownRetimer` on Motion Align 2 + hand-added Retimer:** Violates plan V11 and binding user decisions 1, 8, and the Interpolator picker rule; logged as Finding **F1**.
3. **`kOwnRetimerName` visibility across all four targets:** **PASS.**
   - `ShiftloomMotionAlign2AE`: `MotionAlign2AE.cpp:2292` defines `kOwnRetimerName` before `#include "ExportRetime.inl"` (`MotionAlign2AE.cpp:3780`), which is the sole includer of `ExportRetime.inl`; `retimerInterpolatorFor` (`ExportRetime.inl:4`) is visible at `MotionAlign2AE.cpp:3818`.
   - `ShiftloomFrameRepairAE`: `FrameRepairAE.cpp:2472` defines its own identical `kOwnRetimerName` before `syncRetimerInterpolator` (`FrameRepairAE.cpp:2481`).
   - `ShiftloomRetimeAE` (`FrameRepairAE.cpp` with `-DSHIFTLOOM_RETIME_AE` + `RetimeAE.inl`) and `ShiftloomControls` (`Panel.cpp`): do not reference `kOwnRetimerName`.
4. **Leftover Render timing references / dead code:** **PASS (no executable dead code).** Every item in D5's dock and native removal list is gone (`retime`, `exportedRetimer`, `restoreExport`, `useRetimer`, `pair`, `timingOnly`, `allowSame`, action 9 handling). `v2Stale` in `MotionAlign2AE.cpp:2712` is still live (`MotionAlign2AE.cpp:2912`). Non-blocking stale comments only: `after_effects/Panel.h:13` (`actions 2, 9 and 10`), `after_effects_ma2/PanelAction.inl:152,181` (plus redundant `job.action == 2` checks inside `if (job.action == 2)` at lines 213, 215), `after_effects_ma2/MotionAlign2AE.cpp:2491,2498`, and pre-existing `"Read settings"` error text in `after_effects/Panel.cpp:122,156`.
5. **`PF_ParamFlag_SUPERVISE` and `userChangedParam`:** **PASS.** `MotionAlign2AE.cpp:590` passes `supervised = true` to `popup` (`PF_ParamFlag_CANNOT_TIME_VARY | PF_ParamFlag_SUPERVISE`), and `MotionAlign2AE.cpp:3816-3826` handles `ma2::kParamSampling` without early return so the pending-status tail still runs. `FrameRepairAE.cpp:2366` sets `PF_ParamFlag_CANNOT_TIME_VARY | PF_ParamFlag_SUPERVISE` on `ae::kParamEngine`, and `FrameRepairAE.cpp:2476-2487,2497-2498` updates the own Retimer via `dock::buttonOwner` + `storage::script` inside the `Refusal` catch (`setMessage`).

---

## Additional Verification Notes

- **Compile & syntax check (by reading + JS parse):** All C++ changes (`Panel.cpp`, `MotionAlign2AE.cpp`, `ExportRetime.inl`, `PanelAction.inl`, `FrameRepairAE.cpp`, `RetimeAE.inl`), embedded ExtendScript strings (ES3 syntax, balanced braces/quotes/parens), `bridge.jsx` (ES3 syntax), `panel.js`, `index.html`, and `scripts/windows/install-ae.ps1` (copies and hash-verifies `bridge.jsx`, `panel.js`, `index.html`, `panel.css` into both CEP dirs while preserving the `AfterFX` running guard) are syntactically valid and compile-ready.
- **T1 & T2 prerequisites:** `docs/notes/ae-panel-controller-progress-facts.md` (T2) is complete with verbatim quotes for Q1–Q3. `docs/notes/ae-panel-controller-facts.md` (T1) records (b) and (e) with observed values and honestly marks (a) BLOCKED (T7 conservatively took Outcome B), (c) UNVERIFIED (deferred to T19), and (d) Frame Repair NOT READ (`frIdx=[1,7]` matches `FrameRepairAE.h:27,33`).
- **Scope hygiene:** No edits outside the AE dock, AE native adapters, and `install-ae.ps1`; no tests added; no edits to `framerepair/`, `engine/perf/`, or `nuke/`.
