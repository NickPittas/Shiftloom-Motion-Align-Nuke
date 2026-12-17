# AE Panel Controller — Independent Final Diff Review (Round 2 of 3)

- **Role:** Independent Reviewer (T17, round 2 of at most 3)
- **Repo:** `/home/npittas/.t3/projects/shiftloom-motion-align` (`main`)
- **Commits reviewed:** `569062d` (fixes for r1 F1–F3 and stale comments) and `de1c3ea` (rename "RIFE Retimer" to "Shiftloom Retimer" / "Retimer")
- **Spec & prior review:** `docs/notes/ae-panel-controller-plan-r3.md` (USER APPROVED r3), `docs/notes/ae-panel-controller-final-review-r1.md` (FAIL, F1–F3)
- **Verdict:** **FAIL** (1 finding in `de1c3ea`; all three r1 findings in `569062d` are resolved; native C++ targets and Nuke changes pass source & compile-correctness review)

---

## Findings

### F1 — `after_effects/cep/host/bridge.jsx:71, 83, 363` (`needRetimer`, `pick`, `call`): user-visible panel messages still display `"Shiftloom RIFE Retimer"`
- **What is wrong:** `de1c3ea` kept `var rt = "Shiftloom RIFE Retimer";` at `bridge.jsx:26` as the AE matchName (required), but lines 71, 83, and 363 concatenate `rt` directly into user-visible status and error messages instead of using the renamed display name (`"Shiftloom Retimer"`).
- **Concrete failure:**
  1. Selecting any layer without a Retimer and clicking the **Retimer** tab (including plan check V12) shows `"Click Add / Connect to apply Shiftloom RIFE Retimer."` on the panel status line (`bridge.jsx:363`).
  2. Clicking any Retimer tab action (`Set frame key`, `Use speed`, `Apply fps`, `Set span`, `Set %`, `Auto`, `Remove current frame key`) or changing `Interpolator` without a Retimer applied throws `"Use Add / Connect to apply Shiftloom RIFE Retimer."` (`bridge.jsx:71, 83`).
  This violates the user's 2026-12-17 rename instruction that user-visible `"RIFE Retimer"` text becomes `"Shiftloom Retimer"` / `"Retimer"`.
- **Minimal fix:** Keep `rt = "Shiftloom RIFE Retimer"` for all matchName lookups and `addProperty(rt)`, add `var rtLabel = "Shiftloom Retimer";` next to `bridge.jsx:26`, and use `rtLabel` in the three user-visible messages at `bridge.jsx:71`, `bridge.jsx:83`, and `bridge.jsx:363` (`[ma,fr,rtLabel][tab]`).

---

## Rulings on Commit `569062d` (r1 Fixes)

1. **r1 F1 (`after_effects/cep/host/bridge.jsx:62-68`, `shownRetimer`):** **RESOLVED (no bug introduced).**
   - `shownRetimer(l)` now returns `own` if present, else `all.length===1?all[0]:null`.
   - Verified every caller (`needRetimer`, `pick`, `present`, `syncRetimer`): on a layer with Motion Align 2 + one hand-added Retimer, tab 2 shows and edits the hand-added Retimer, `state.retimer` is `true` (so `pollRetimerStatus()` runs for decision 8), `state.retimerOwn` stays `false` (so `#retimerUses` stays empty), `connect` on tab 2 does not create a duplicate or disable Motion Align 2, and Engine sync / Analyse / Create / Reset continue to target `retimerOf(l, false)` / `kOwnRetimerName` only. When an own Retimer also exists, `retimerOf(l, false)` takes precedence (V13).
2. **r1 F2 (`after_effects/cep/panel.js:327`, `invoke`):** **RESOLVED (no bug introduced).**
   - `invoke()` calls `endInterpolating()` immediately upon setting `locked = true`. This resets `interpolating`, `#monitor`, `#cancel`, `#percent`, and `#status` cleanly before any synchronous `inspect`/`key`/`interp` or long native job runs; once `reply()` unlocks, the next 400 ms `pollRetimerStatus()` tick re-enters `showInterpolating()` with fresh `savedText` and unhides `#monitor` if the Retimer is still computing.
3. **r1 F3 (`after_effects/cep/host/bridge.jsx:77-82, 398-402`, tab-2 `connect` and no-analysis `export`):** **RESOLVED (no bug introduced).**
   - In `pick()` (`bridge.jsx:77-82`), creating the own Retimer on a layer with Motion Align 2 moves it to `m.propertyIndex` (directly above Motion Align 2), re-fetches `r = retimerOf(l, false)` after `moveTo`, enables `r`, and disables `effect(l, ma)`.
   - In `export` without analysis (`bridge.jsx:398-402`), `had = retimerOf(l, false)` and `idx = f.propertyIndex` are captured before `retimerOf(l, true)`; on `tab === 0` a newly created own Retimer is moved to `idx` and re-fetched, then `made.enabled = true; effect(l, ma).enabled = false;` (also re-enabling an existing disabled own Retimer). Neither path touches any hand-added Retimer.
4. **Stale comments (`after_effects/Panel.h:13`, `after_effects_ma2/MotionAlign2AE.cpp:2491,2498`, `after_effects_ma2/PanelAction.inl:152,181,216`):** Comment-only edits; compile-safe.

---

## Rulings on Commit `de1c3ea` (Rename)

1. **`after_effects_fr/RetimePiPL.r` Name vs MatchName:** **PASS.**
   - `Name` is `"Shiftloom Retimer"` (`RetimePiPL.r:13-15`), `Category` is `"Shiftloom"` (`RetimePiPL.r:16-18`), and `AE_Effect_Match_Name` remains `"Shiftloom RIFE Retimer"` (`RetimePiPL.r:44-46`).
2. **`after_effects_fr/RetimeAE.inl` `retimeDisplayName` and `PF_REGISTER_EFFECT_EXT2` argument order:** **PASS.**
   - Per `third_party/ae-sdk/AfterEffectsSDK/Examples/Util/entry.h:45-60` and `AE_PluginData.h:59-74`, `PF_REGISTER_EFFECT_EXT2(INPTR, CBPTR, NAME, MATCHNAME, ...)` passes argument 3 as `inNamePtr` (display name) and argument 4 as `inMatchNamePtr` (match name), matching `Checkout.cpp:205-213`.
   - `RetimeAE.inl:6-7, 310-312` defines `retimeName[] = "Shiftloom RIFE Retimer"` and `retimeDisplayName[] = "Shiftloom Retimer"` in the anonymous namespace and calls `PF_REGISTER_EFFECT_EXT2(inPtr, inPluginDataCallBackPtr, retimeDisplayName, retimeName, ...)`. Compiles cleanly and matches `RetimePiPL.r`.
3. **Effect lookup & internal identifier audit:** **PASS.**
   - No script or C++ code compares `.matchName` or `.name` against `"Shiftloom Retimer"` or `"Shiftloom RIFE Retimer"` by mistake.
   - AE matchName `"Shiftloom RIFE Retimer"` is preserved in: `RetimePiPL.r:45`, `RetimeAE.inl:6,311`, `bridge.jsx:26` (`scan`, `addProperty`, `signature`), `ExportRetime.inl:77` (`matchName`, `canAddProperty`, `addProperty`), `MotionAlign2AE.cpp:1418` (`directMovie` via `AEGP_GetEffectMatchName`), `MotionAlign2AE.cpp:2309,2348` (`setPairedRetimerEnabled`, `setPairedRetimerInterpolator`), and `FrameRepairAE.cpp:2484` (`syncRetimerInterpolator`).
   - Nuke Class `"ShiftloomRetime"` is preserved in: `nuke/Retime.cpp:45,209`, `nuke/menu.py:6,15`, `nuke/Shiftloom/native.py:229,235,550`, `cmake/Nuke.cmake:56`, `packaging/linux/payload.sh:12`.
4. **Own-name constant identical in all three places:** **PASS.**
   - `after_effects/cep/host/bridge.jsx:45`: `var ownName="Retimer (Shiftloom)";`
   - `after_effects_ma2/MotionAlign2AE.cpp:2292`: `constexpr char kOwnRetimerName[] = "Retimer (Shiftloom)";` (also used by `after_effects_ma2/ExportRetime.inl:77`)
   - `after_effects_fr/FrameRepairAE.cpp:2472`: `constexpr char kOwnRetimerName[] = "Retimer (Shiftloom)";`
5. **User-visible strings:** **FAIL (Finding F1 above).** All other user-visible strings touched in `index.html`, `bridge.jsx` (`379, 498, 566`), `RetimeAE.inl`, `ExportRetime.inl`, `MotionAlign2AE.cpp`, `nuke/menu.py`, `nuke/Shiftloom/native.py`, `packaging/`, and `README.md` are consistent with the rename.
6. **Compile & syntax check (by reading + parse):** All modified C++ / PiPL files (`Panel.h`, `MotionAlign2AE.h`, `MotionAlign2AE.cpp`, `PanelAction.inl`, `ExportRetime.inl`, `FrameRepairAE.cpp`, `RetimeAE.inl`, `RetimePiPL.r`, `nuke/Plugin.cpp`), embedded ExtendScript strings, `bridge.jsx`, `panel.js`, `nuke/menu.py`, and `nuke/Shiftloom/native.py` are syntactically valid and compile-ready.
