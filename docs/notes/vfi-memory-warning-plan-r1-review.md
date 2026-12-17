# Independent Review: Engine Memory Warning Plan r1

- **Reviewed document:** `docs/notes/vfi-memory-warning-plan-r1.md` (commit `b710cc0`)
- **Review scope:** Single consolidated independent plan review (project rule: one review per plan).
- **Checked against:** `docs/notes/vfi-memory-warning-spec.md`, `docs/notes/vfi-gimm-memory-result.md`, `framerepair/vfi_worker.py`, `framerepair/Memory.cpp`, `framerepair/Rife.cpp`, `after_effects/cep/{panel.js,panel.css,index.html,host/bridge.jsx,CSXS/manifest.xml}`, `nuke/{Plugin.cpp,FrameRepairNuke.cpp,FollowNuke.cpp,menu.py,Shiftloom/native.py,Shiftloom/widgets.py}`, `cmake/Nuke.cmake`, `scripts/windows/install-ae.ps1`, `scripts/build-nuke-linux.sh`, `docs/notes/vfi-engines-plan-r2.md`, and the PLAN APPROVAL GATE in `/home/npittas/.t3/projects/shiftloom/AGENTS.md`.

## Verified accurate (no change needed)

- **Spec scope and non-bloat:** Matches `docs/notes/vfi-memory-warning-spec.md` (docks red, plain effect/node menus + status line on red pick, warn-only, three trigger moments). No tests, fixtures, extra features, licence work, or size caps were introduced.
- **D2 memory formulas:** Verified against `docs/notes/vfi-gimm-memory-result.md` and `framerepair/vfi_worker.py`:
  - GIMM-VFI (`GIMM_PAD = 32`, `ds = min(0.5, 960/max(w,h))`): `5.40 + 0.42 * Mpx` fits 1080p (`2.089 Mpx`, 6.277 vs 6.271 GiB) and 4K (`8.356 Mpx`, 8.909 vs 8.877 GiB).
  - BiM-VFI (`div = 128`, `BIM_REF_PIXELS = 1920 * 1152`): untiled `n = 1` `3.92 * Mpx` fits 1080p (`2.212 Mpx`, 8.670 vs 8.680 GiB); tiled `n >= 2` `0.73 + 2.40 * Mpx` fits 1080p 2x2 (6.038 vs 6.041 GiB) and 4K 2x2 (20.784 vs 20.781 GiB, `x 1.05 = 21.82 GiB < 22.50 GiB` free on 4090).
  - At V1/V2's 5120x2880 check: GIMM needs `11.59 x 1.05 = 12.17 GiB` (not red on ~22 GiB free); BiM (`n = 3`, padded 5120x2944 = `15.073 Mpx`) needs `36.91 x 1.05 = 38.75 GiB` (red on ~22 GiB free).
  - RIFE CUDA `reserve_bytes` with no margin matches `framerepair/Rife.cpp:387-394` (`requireReserve`).
- **Tester inline rule:** Line 55 correctly requires the orchestrator to paste Block A / Block B-L verbatim inside the V1/V2 tester prompts.

---

## Findings

### 1. [blocking] Nuke shot size reads `node.width()` / `node.height()` instead of the Source input (wrong format on Motion Align, breaks V1 step 2)
- **Evidence:**
  - `docs/notes/vfi-memory-warning-plan-r1.md:28` (D4: `Nuke: node.width() x node.height(). If a size is not known the engine is not turned red.`), `:71` (T1: `when (node.width(), node.height()) differs`), `:107` (V1 step 2: `set a Constant node with format 5120x2880 as the node's input`).
  - `nuke/Plugin.cpp:5-6` defines `input(0) = Target`, `input(1) = Source`. In `nuke/Plugin.cpp:224-243`, `_validate` calls `copy_info()` (input 0, Target) and returns early when `_recipe.empty()` (`:230-235`); it only copies `input(1)` (Source) after Analyze produces a `sourceFraming` record (`:240-241`). Yet the VFI engine interpolates **Source** (`nuke/FollowNuke.cpp:543,682`, `nuke/Shiftloom/native.py:374`).
  - On `ShiftloomFrameRepairNDK`, `input(0)` is Source (`nuke/FrameRepairNuke.cpp:310,421`).
  - On an unconnected Nuke node, `node.width()` / `node.height()` returns the script root format, never unknown/0.
  - Consequence in V1 step (2): connecting a 5120x2880 Constant to Target on an analysed Motion Align node keeps `node.width()` at 1920x1080 (Source); connecting it to Source on an unanalysed Motion Align node keeps `node.width()` at 1920x1080 (Target).
- **Exact correction:**
  - In D4 and T1, read the Source input directly using the existing pattern from `nuke/Shiftloom/native.py:374`: `source = node.input(1 if node.Class() == MOTION else 0)`. If `source is None`, treat the size as unknown (`None`, no engine red); otherwise use `(source.width(), source.height())`.
  - In V1 step (2), specify connecting the 5120x2880 Constant to the **Source** input (`input 1` on Motion Align, `input 0` on Frame Repair).

### 2. [blocking] File conflict and missing dependency with `docs/notes/vfi-engines-plan-r2.md` on `nuke/Shiftloom/native.py`
- **Evidence:**
  - `docs/notes/vfi-memory-warning-plan-r1.md:49` states: `native.py and menu.py are not edited by the engines plan`, and `:60,72` order T1 only after engines T9b and T12.
  - `docs/notes/vfi-engines-plan-r2.md:278` (T9a edits `nuke/Shiftloom/native.py:583`) and `:347-357` (T14 edits `nuke/Shiftloom/native.py:76-118` and `:384-417`, running after T8, T9b, T12). Under the single-checkout disjoint-files rule (`vfi-engines-plan-r2.md:96`), memory-warning T1 and engines T14 cannot run concurrently.
- **Exact correction:**
  - Correct line 49 to state that engines T9a and T14 edit `nuke/Shiftloom/native.py`.
  - Order memory-warning T1 (Execution step 2, `:60`, and T1 Inputs, `:72`) **after engines T9a, T9b, T12, and T14** (serial with T14, never concurrent), and add a re-read of `nuke/Shiftloom/native.py` to T1 Actions before editing.

### 3. [blocking] AE `editing` flag and `activeElement` guard prevent Effect Controls picks from reaching the dock (breaks spec and V2 step 3); status-line update/clear and tab-switch repaint rules are missing
- **Evidence:**
  - `after_effects/cep/panel.js:220` sets `editing = true` on every `$("controls").onchange` (including picking in `#engine`), and `panel.js:288-296` skips `stamp()` polling whenever `editing` is `true` or `document.activeElement.matches("input,select")`.
  - `docs/notes/vfi-memory-warning-plan-r1.md:81,83` relies on the existing stamp poll to report Effect Controls Engine picks to the dock, and `:115` (V2 step 3) picks `BiM-VFI` in the dock, then `GIMM-VFI` in the dock (leaving `editing = true` and `#engine` focused), then picks `BiM-VFI` in the effect's own Engine menu. Because `editing === true` (and `#engine` may remain `document.activeElement` in CEP), `readyToRefresh()` stays `false`, `inspect` never fires, and the Effect Controls pick never shows the status line.
  - `after_effects/cep/panel.js:220` never updates `#status`, and `panel.js:139` sets `#status` on every `render()`. T2 (`:83,88`) does not specify: (a) clearing a prior `"Not enough graphics memory for ..."` message when switching to a non-red engine (required by V2 step 3: `and not for GIMM-VFI`), (b) preventing `render()` (or an async `freeMib` callback completing after `render()`) from overwriting `data.error` or a completed Analyse/Generate/Render timing `data.message`, or (c) re-painting `#engine` after `selectTab()` (`panel.js:34-35,217`) destroys and recreates all `<option>` elements when switching to the Frame Repair tab on the same layer (required by V2 step 5).
- **Exact correction:**
  - In T2 Scope (`after_effects/cep/panel.js`):
    1. On `window.onblur`, blur `document.activeElement` if it matches `"input,select"`. Do not let a dock `#engine`-only change suppress `stamp()` polling when the host `stamp` changes (e.g., track `engine` separately from `editing`, or allow `stamp()` inspection when `stamp !== state.stamp` and only `#engine` was changed in the dock — `stamp()` only changes when the user actively edits AE or selects another layer).
    2. Define exact status-line behavior: on dock `#engine` `onchange`, if the chosen engine is red call `message("Not enough graphics memory for " + name + ".")`; if not red and `$("status").textContent` starts with `"Not enough graphics memory for "`, call `message("Ready")`. On `inspect` `render()`, if `!data.error` and `data.engine !== prevEngine` on the same `(comp, layer)` and the new engine is red, show `"Not enough graphics memory for " + name + "."`; never overwrite `data.error` or a completed Analyse/Generate/Render timing `data.message`.
    3. Call `paint()` from `selectTab()` and every `render()` using the cached free-memory reading (in addition to triggering a fresh `freeMib()` on dock open, layer/size change, and before `analyse`/`retime`/`generate`).

### 4. [blocking] AE `invoke()` lock placement creates a concurrency race, and CEP `createProcess` is an unverified unknown lacking a bounded prerequisite task
- **Evidence:**
  - `docs/notes/vfi-memory-warning-plan-r1.md:83` says: `the tail from locked=true becomes a function called from the freeMib callback; the existing locked check stays first so a second click cannot start a second measurement`. In `after_effects/cep/panel.js:153,183`, `locked` is checked at `:153` and set at `:183`. Moving `locked=true` into the `freeMib` callback leaves `locked === false` while `freeMib` runs (up to 5 s), allowing a second click or the 1500 ms `inspect` timer to re-enter `invoke()`.
  - `docs/notes/vfi-memory-warning-plan-r1.md:14,83,85,89,122`: Open Unknown #1 (`Whether cep.process.createProcess runs nvidia-smi.exe silently inside AE 2026's CEP 12 panel`) has no bounded prerequisite task, violating the `AGENTS.md` PLAN APPROVAL GATE (*"Unknowns become bounded prerequisite tasks... an implementation agent may not perform discovery to fill a gap in the plan"*). Line 122 claims it is answered by *"T2's FAIL line and V2"*, but T2 (`:85`) never launches AE and only commits JS, so T2's FAIL condition (`:89`) cannot be evaluated until V2 (after T3 final review). Additionally, D1/T2 omit the CEP return object `{ err, data: pid }`, `window.cep.process.terminate(pid)` for the 5 s timeout guard, and confirmation that `%SystemRoot%\System32\nvidia-smi.exe` exists on Kamino-3 (vs `Program Files\NVIDIA Corporation\NVSMI\`).
- **Exact correction:**
  - In T2 Scope (`panel.js`), set `locked = true; $("controls").disabled = true;` **before** calling `freeMib(...)` for `analyse`/`retime`/`generate`; only the `host.evalScript(...)` tail moves into the callback. Explicitly handle `const proc = window.cep.process.createProcess(...)` (`proc.err === 0`, `pid = proc.data`), single-settlement guarding, and `window.cep.process.terminate(pid)` on the 5 s timeout.
  - Add a bounded prerequisite task **P1** (gate: debug/prerequisite, before T2; owner: Tester/Implementer on Kamino-3, ≤60 s check) verifying `%SystemRoot%\System32\nvidia-smi.exe` exists on Kamino-3 and that CEP 12 `window.cep.process.createProcess` + `stdout` + `onquit` reads MiB without flashing a console window (DONE: MiB read silently; FAIL: missing path, error return, dropped stdout, or visible console window -> stop and report before T2 is dispatched). Remove the claim on line 122 that T2's FAIL line answers it.

### 5. [blocking] Nuke T1 hooks miss closed-combo repaint on engine pick, `command()` action detection, QSS popup-colour leak, `menu.py` callback registration/status clearing, and closed-dock reads
- **Evidence:**
  - `docs/notes/vfi-memory-warning-plan-r1.md:71` only calls `paint()` in `Dock.build()`, `Dock.sync()` when size changes, and `Dock.invoke()` before Analyse/Generate. Picking a different engine on the same node and frame size (in the dock or in node Properties) triggers none of those, so the closed `QComboBox` text colour never turns red on a red pick or resets on a non-red pick (violating T1 Purpose `:69` and V1 step 2 `:107`).
  - `nuke/Shiftloom/native.py:169-190`: `Dock.invoke(self, action)` takes only a zero-argument callable (`lambda: self.node[key].execute()` from `command()`), so `invoke()` cannot identify `analyze`, `analyse`, or `generate`.
  - `nuke/Shiftloom/widgets.py:17-19` sets `#loom QComboBox { ... color:#ebeff3; ... }` and `native.py:5` does not import `G` (`QtGui`, required for `QBrush`/`QColor`). Setting an unqualified stylesheet (`"color: #ff6b6b"`) on the `QComboBox` cascades into its child popup `QAbstractItemView` and turns all dropdown entries (including CPU/FFmpeg/Warp) red, triggering V1 FAIL (`:109`).
  - `nuke/menu.py` registration (`:71`): `nuke.addKnobChanged(call, nodeClass=...)` takes a single class string, not two classes in one registration. Also, `nuke/Plugin.cpp:453-493` does not update `status` on `engine` change (unlike `nuke/FrameRepairNuke.cpp:396-402`), so picking a red engine then a non-red engine on Motion Align leaves `"Not enough graphics memory for <engine>."` stuck in `node["status"]`. Further, Nuke nodes have no separate error flag on `status`, making T1 DONE's `"never overwrites an error the node set"` (`:76`) unimplementable as written, and T1 does not state that `menu.py`'s callback calls `free_mib()` directly so Properties-menu picks work even when the dock is closed.
- **Exact correction:**
  - In T1 Scope (`nuke/Shiftloom/native.py` and `nuke/menu.py`):
    1. Import `G` from `.widgets`.
    2. In `paint()`, set per-item `Qt.ForegroundRole` via `G.QBrush(G.QColor("#ff6b6b"))` for red items and `None` for non-red items; scope the closed-combo stylesheet so it does not cascade to non-red popup items (e.g., `QComboBox { color: #ff6b6b; } QComboBox QAbstractItemView { color: #ebeff3; }`, or reset `""` when not red), and verify non-red popup items stay normal when a red engine is selected.
    3. Re-apply the closed-combo colour whenever the selected engine changes (on `sync()` after `w.setCurrentText(k.value())` and/or `textActivated`) using the cached free-memory reading, without re-running `nvidia-smi`.
    4. Pass a `measure` flag from `Dock.command()` (`key in ("analyze", "analyse", "generate")`) into `invoke()` (or invoke the memory refresh directly inside those three command lambdas before `self.node[key].execute()`).
    5. In `nuke/menu.py`, register **two** `nuke.addKnobChanged` callbacks (`nodeClass="ShiftloomMotionAlign"` and `nodeClass="ShiftloomFrameRepairNDK"`), returning immediately unless `nuke.thisKnob().name() == "engine"`, lazily importing `shiftloom_native.native`, and calling a helper that runs `free_mib()` + `source_size(node)` + `is_red(...)`: set `node["status"].setValue(f"Not enough graphics memory for {engine}.")` when red; if not red and `node["status"].getText().startswith("Not enough graphics memory for ")`, clear `status` to `""`.
    6. Replace T1 DONE's ambiguous status clause (`:76`) with: only an `engine` knob change writes or clears the `"Not enough graphics memory for ..."` text in `status`; `build()`, `sync()`, `paint()`, and failed runs never touch `node["status"]`.

### 6. [blocking] Missing PLAN APPROVAL GATE fields in V1 and V2, missing Nuke staging step before V1, and incomplete V2 setup steps
- **Evidence:**
  - `AGENTS.md` PLAN APPROVAL GATE requires every task to state: concrete actions as a checklist (`[ ]`), observable pass/fail verification **and its owner**, deliverable, inputs/order, DONE, and FAIL/stop/escalation.
  - `docs/notes/vfi-memory-warning-plan-r1.md:104-118` (V1 and V2) omit: (a) checklist `Actions:` (`[ ] ...`), (b) `Verification + owner:`, (c) a separate `Deliverable:` field, and (d) the binding tester FAIL/stop rule (Block B-L / Block A rule 5: never close the app while a job is running or stalled; stop and ask orchestrator/user first).
  - `docs/notes/vfi-memory-warning-plan-r1.md:51,73` claims `native.py` and `menu.py` are `"already staged"` and `"no build exists for these files"`. In fact, `cmake/Nuke.cmake:55,61-63,91-98` and `docs/BUILD.md:20` copy `menu.py` and `shiftloom_native/native.py` into `~/.cache/shiftloom-ma-build/nuke` on `POST_BUILD` (and `~/.nuke/Shiftloom-17.1` can shadow `NUKE_PATH`, per `docs/notes/shot28-analysis-modes-r4-impl-status.md:160`). Without deploying the updated Python files to the active `NUKE_PATH` directory before V1, Nuke loads stale copies.
  - `docs/notes/vfi-memory-warning-plan-r1.md:115` (V2 steps 2-5): pressing `Read settings` on a plain 5120x2880 solid layer throws `"Use Add / Connect to apply Shiftloom Motion Align 2."` (`after_effects/cep/host/bridge.jsx:44,300`); step 3 requires the effect to be applied so the effect's own Engine menu exists; step 4 (`Analyse`) requires a Target layer selected (`bridge.jsx:307`); step 5 requires `Shiftloom Frame Repair` applied/connected on the Frame Repair tab.
- **Exact correction:**
  - Add `Actions:` checklists, `Verification + owner:` (orchestrator tracks the screenshots), `Deliverable:` (screenshot paths), full `Inputs:`/order (including Nuke Python staging and engines T9b/T12 builds for V1; engines T6/T11 builds and `install-ae.ps1` for V2; no build/GPU job running), and the Block B-L / Block A rule 5 stop condition to both V1 and V2.
  - Add an explicit Nuke staging action in T1/V1 (copy updated `nuke/menu.py` and `nuke/Shiftloom/native.py` into the staged `NUKE_PATH` folder or run incremental `scripts/build-nuke-linux.sh`, and confirm no stale copy in `~/.nuke/Shiftloom-17.1` shadows it).
  - In V2 step (2), instruct the tester to click `Add / Connect` on the 5120x2880 solid layer (and pick a Target layer for step 4), and `Add / Connect` on the Frame Repair tab for step 5.

### 7. [should-fix] T2 `bridge.jsx` Scope lists four state fields while T2 DONE says three; state-placement and null `LOCALAPPDATA` guard are unspecified
- **Evidence:**
  - `docs/notes/vfi-memory-warning-plan-r1.md:83` adds four fields (`state.width`, `state.height`, `state.systemRoot`, `state.runtime`), while `:88` (T2 DONE) states `bridge.jsx changes are the three state fields only`.
  - `after_effects/cep/host/bridge.jsx:280,295` resets `state = {...}` in two places, and `:281-286` returns early before `snapshot(l)` (`:298`). Concatenating `$.getenv("LOCALAPPDATA") + "\\ShiftloomPlugins\\runtime"` when `LOCALAPPDATA` is `null` yields `"null\\ShiftloomPlugins\\runtime"`.
- **Exact correction:**
  - Place all four fields in `snapshot(l)` (`bridge.jsx:68-74`), guarding `LOCALAPPDATA` (`var local = $.getenv("LOCALAPPDATA"); state.runtime = $.getenv("SHIFTLOOM_PLUGIN_RUNTIME") || (local ? local + "\\ShiftloomPlugins\\runtime" : "");`), and change T2 DONE (`:88`) from `three state fields` to `four state fields`.

### 8. [should-fix] Timeout return value, `is_red` evaluation order, and binary/decimal unit conversions are unspecified
- **Evidence:**
  - `docs/notes/vfi-memory-warning-plan-r1.md:13,76,88`: D1 maps unparsable output to `-1` ("no NVIDIA card", CUDA engines red), while T1/T2 specify a 5 s timeout without stating its return value. Returning `-1` on a timeout when the GPU is busy would falsely turn all CUDA engines red.
  - `docs/notes/vfi-memory-warning-plan-r1.md:9,26,28`: line 9 says no NVIDIA card turns every CUDA engine red, while `:26` says unreadable `cuda.json` makes RIFE CUDA not red and `:28` says unknown size makes engines not red. Checking `need_gib` before `free < 0` would violate line 9 on a non-NVIDIA machine without `cuda.json` or before a shot size is loaded.
  - `docs/notes/vfi-memory-warning-plan-r1.md:13-24` mixes MiB (`nvidia-smi`), bytes (`reserve_bytes`), GiB (`need_GiB`), and `Mpx` without stating the conversion constants explicitly.
- **Exact correction:**
  - State in D1/T1/T2 that a 5 s timeout returns `None`/`null` (ambiguous -> nothing red), never `-1`.
  - State the exact conversions (`free_GiB = free_MiB / 1024`, `rife_GiB = reserve_bytes / 1024**3`, `Mpx = (w_pad * h_pad) / 1e6`) and `is_red(engine, w, h, free)` order: non-CUDA engine -> `False`; `free is None` -> `False`; `free < 0` -> `True`; `need = need_gib(engine, w, h)` -> `False` if `None`; else `free_GiB < need * (1.0 if engine == "RIFE CUDA" else 1.05)`.

### 9. [minor] Incorrect or drifted file:line citations
- **Evidence:**
  - `docs/notes/vfi-memory-warning-plan-r1.md:21`: `vfi_worker.py:223` is blank; `2 ** (BIM_PYR_LEVEL + 1)` is `framerepair/vfi_worker.py:225`.
  - `docs/notes/vfi-memory-warning-plan-r1.md:23`: `requireReserve` is `framerepair/Rife.cpp:387-394`, not `:386-394`.
  - `docs/notes/vfi-memory-warning-plan-r1.md:36`: `options()` is `after_effects/cep/panel.js:12-17`, not `:11-16`; also `#engine` is hidden on tab 2 (`after_effects/cep/index.html:11` `data-tabs="01"`).
  - `docs/notes/vfi-memory-warning-plan-r1.md:39`: `invoke()` is `after_effects/cep/panel.js:152-213`, not `:162-212`; `bridge.jsx` `call()` is `:271-355`, not `:271-353`.
  - `docs/notes/vfi-memory-warning-plan-r1.md:40,42,43,44`: `build(node)` call is `native.py:154-155` (not `:155-156`); `nuke/menu.py` has only 27 lines (hooks at `:15,27`, not `:15-33`); `freeVram()` is `Memory.cpp:128-173` (not `:128-170`); `defaultDataDir()` is `Rife.cpp:680-699` and `loadRifeProfile` is `:701-711`.
  - `docs/notes/vfi-memory-warning-plan-r1.md:83`: `window.cep.fs.readFile` is at `after_effects/cep/panel.js:193`, not `:146` (`:146` is the end of `number()`).
- **Exact correction:**
  - Update the cited line numbers in D2, the Code map, and T2 Scope to match HEAD.

### 10. [minor] T3 review path uses a non-existent `docs/reviews/` directory
- **Evidence:**
  - `docs/notes/vfi-memory-warning-plan-r1.md:97` puts T3's deliverable at `docs/reviews/<date>-engine-memory-warning-final-review.md`. No `docs/reviews/` directory exists in the repo; all prior plan and final reviews live in `docs/notes/` (e.g., `docs/notes/ma2-rife-keys-final-review-r1.md`, `docs/notes/vfi-engines-plan-r1-review.md`).
- **Exact correction:**
  - Change T3's deliverable path to `docs/notes/vfi-memory-warning-final-review-r1.md` (consistent with existing repo layout).

---

## Verdict

**Approval-ready after corrections.** The core design (D1–D3, formulas, warn-only UX, no C++/packaging edits) matches `docs/notes/vfi-memory-warning-spec.md` and `docs/notes/vfi-gimm-memory-result.md`, but findings 1–6 are blocking and must be applied by the planner with recorded dispositions (no second review round) before the revised plan goes to the user for **USER APPROVED**.
