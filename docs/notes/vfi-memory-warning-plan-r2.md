# Plan r2: engine memory warning (red engines in the AE and Nuke docks)

Planner output, revision r2, 2026-12-17: r1 (`b710cc0`) with the single independent review (`b9ff7a4`) applied. No further review round (project rule). Repo `/home/npittas/.t3/projects/shiftloom-motion-align` (main). Not pushed.

**USER APPROVED: 2026-12-17, user: "approved move to implementation and test" (this revision r2, `014d269`).**

User words and answers: `docs/notes/vfi-memory-warning-spec.md` (the only scope; nothing is added beyond it).

## What the user will see (plain words)

- In the After Effects Shiftloom dock (Motion Align tab and Frame Repair tab) and in the Nuke Shiftloom dock (Motion Align and Frame Repair nodes), the Engine list shows an engine in red when the graphics card's free memory is too small for it at the current shot size. Engines that do not use the card (CPU, FFmpeg, Warp / blend, Whole frames, Automatic) are never red.
- The effect menu in After Effects and the node's Engine menu in Nuke keep plain names. Picking a red engine there, or in the dock, shows one short status line: "Not enough graphics memory for <engine>." Picking a non-red engine afterwards removes that line. Picking is never blocked; a real out-of-memory still shows the existing error.
- Free memory is read when the dock opens, when the selected layer (After Effects) or node (Nuke) or its Source size changes, and right before Analyse (and Generate / Render timing) starts. No NVIDIA card or no working driver: every engine that needs the card is red. More than one NVIDIA card, or a reading that fails or times out: nothing is turned red.

## Decisions (technical, with the reason)

- **D1 Measuring: `nvidia-smi --query-gpu=memory.free --format=csv,noheader,nounits` (MiB), run by each dock itself.** Reason: it reads free memory without loading a model or the worker and needs no C++, no new panel action and no packaging change. Rejected: the C++ reader `fr::freeVram()` (`framerepair/Memory.cpp:128-173`, NVML, used by `requireReserve`, `Rife.cpp:387-395`), because the AE dock cannot call it without a new native panel action and a job round trip (C++ is out of scope), and the Nuke dock is Python; rejected: starting the worker or torch (loads a model).
  - Result values (all three docks code paths): exactly one numeric GPU line = MiB; two or more lines = `None` (ambiguous, nothing red); empty output, process start failure, "no devices" or unparsable output = `-1` (no NVIDIA card, CUDA engines red); **a 5 s timeout or a start error that is not a missing file = `None`** (never `-1`, so a busy card never turns everything red). Review finding 8.
  - After Effects (Windows only): CEP `window.cep.process.createProcess(<nvidia-smi path from P1>, "--query-gpu=memory.free", "--format=csv,noheader,nounits")` returns `{err, data}`; `err === 0` gives `pid = data`; output is collected with `window.cep.process.stdout(pid, cb)` and parsed in `window.cep.process.onquit(pid, cb)`; the reading settles exactly once (single-settlement flag); on the 5 s guard `window.cep.process.terminate(pid)` is called and the reading is `None`. The manifest has no Node flag and none is added.
  - Nuke (Windows and Linux): Python `subprocess.run(["nvidia-smi", ...], capture_output=True, timeout=5, creationflags=CREATE_NO_WINDOW on Windows)`; `FileNotFoundError` = `-1`; `TimeoutExpired` = `None`.
  - Why CEP `createProcess` and not another AE route: no route is proven in this repo (grep of `after_effects/`, `nuke/`, `scripts/`, `runtime/` finds no `createProcess`, `callSystem`, `nvidia-smi` or `nvml` use outside the notes). The decision is therefore a bounded prerequisite (P1) plus an on-screen proof at V2, not an assumption (review finding 4).
- **D2 Need per engine and shot size** (fitted to `docs/notes/vfi-gimm-memory-result.md`; peak reserved is what the card must hold). Red test: `free_GiB < need_GiB x 1.05` (RIFE CUDA: `x 1.0`). Margin 5% only: the fits pass through the measured points and peak reserved already contains allocator slack; a larger margin would turn the measured-working BiM 4K frame (20.78 GiB reserved, 22.5 GiB free) red.
  - **Exact units** (finding 8): `free_GiB = free_MiB / 1024`; `rife_GiB = reserve_bytes / 1024**3`; `Mpx = (w_pad x h_pad) / 1e6` with the padded width and height below.

| Engine | Padded size | Need (GiB) | Fit points (measured, GiB reserved) |
|---|---|---|---|
| GIMM-VFI | width and height each rounded up to a multiple of 32 (`vfi_worker.py:46` `GIMM_PAD`; motion size fixed by `vfi_worker.py:207` `ds = min(0.5, 960 / max(w, h))`) | `5.40 + 0.42 x Mpx` | 1080p (1920x1088, 2.089 Mpx) 6.27; 4K (3840x2176, 8.356 Mpx) 8.88 |
| BiM-VFI, untiled (n = 1) | width and height each rounded up to a multiple of 128 (`vfi_worker.py:225` `div = 2 ** (BIM_PYR_LEVEL + 1)`) | `3.92 x Mpx` | 1080p (1920x1152, 2.212 Mpx) 8.68 |
| BiM-VFI, tiled (n >= 2) | same padding; `n = ceil(sqrt(padded_pixels / (1920 x 1152)))` exactly as `vfi_worker.py:226-229` (`BIM_REF_PIXELS` `:44`) | `0.73 + 2.40 x Mpx` | 1080p 2x2 6.04; 4K 2x2 20.78 |
| RIFE CUDA | none (size independent) | `rife_GiB` from `reserve_bytes` in `<runtime>/rife-profiles/cuda.json` | the number `requireReserve` (`Rife.cpp:387-395`) compares with free VRAM at run start |
| RIFE CPU, FFmpeg, Warp / blend, Whole frames, Automatic | n/a | never red | they do not use the card |

  Above 4K and in between the same lines are used (extrapolation, no size cap, not measured). GIMM below 1080p uses the same line (a little high, safe side). If `cuda.json` cannot be read, `need` is `None` and RIFE CUDA is not red by size (the "no NVIDIA card" rule below still applies).
- **D2b Red decision order (`is_red(engine, w, h, free)`, identical in both docks)** (finding 8): (1) engine not one of `GIMM-VFI`, `BiM-VFI`, `RIFE CUDA` -> `False`; (2) `free is None` -> `False`; (3) `free < 0` (no NVIDIA card) -> `True` (even when the size or `cuda.json` is unknown); (4) `need = need_gib(engine, w, h)`; `None` -> `False`; (5) `free_GiB < need x (1.0 if engine == "RIFE CUDA" else 1.05)`.
- **D3 Where the numbers live.** The three formulas are written once in each dock (`panel.js`, `native.py`) as a small constant table; the final reviewer checks both copies against D2 digit for digit. Rejected: a shared JSON file (needs a new packaged file in `cmake/Nuke.cmake`, `packaging/linux/payload.sh` and the Windows packager).
- **D4 Shot size = the Source the engine interpolates** (finding 1, accepted). Nuke: `src = node.input(1 if node.Class() == MOTION else 0)` (Motion Align: input 0 Target, input 1 Source, `Plugin.cpp:5-6`; Frame Repair: input 0 Source, `FrameRepairNuke.cpp`; same pattern as `native.py:374`); `src is None` -> size unknown (nothing red by size); else `(src.width(), src.height())`. After Effects: the layer's source size `l.source.width` x `l.source.height`. Unknown size -> nothing red by size.
- **D5 Warm worker.** The reading is "free now"; a warm worker lowers it; accepted (warn only).
- **D6 Out of scope on purpose.** The AE Retimer Interpolator popup and Nuke Retime Interpolator knob; Nuke's own Render menu; the retired OpenFX dock `nuke/Shiftloom/panel.py`; any C++, profile, worker, setup or packaging change; blocking a run; a second-card choice; editing-flag rework in the AE dock beyond the one line named in MT2.

## Code map (re-read at HEAD `b9ff7a4`)

| Area | Place |
|---|---|
| AE dock engine lists | `after_effects/cep/panel.js:30-37` `selectTab` (list at `:34`: tab 0 `Automatic, RIFE CPU, RIFE CUDA, Whole frames, FFmpeg`; tabs 1/2 `FFmpeg, RIFE CPU, RIFE CUDA`; engines T6/T11 add `GIMM-VFI`, `BiM-VFI`); `options()` `:12-17` destroys and recreates every `<option>`; `#engine` is `index.html:15`, inside `<section data-tabs="01">` (`:11`), so hidden on tab 2; `render()` `:108-139` ends with `message(...)` `:139` |
| AE dock open / change | first `invoke("inspect")` `:287`; stamp refresh `:288-299` (`readyToRefresh` at `:288-289` is false while `editing` or while a `select`/`input` is `document.activeElement`); `$("controls").onchange` `:220` sets `editing=true`; `editing=false` after an action `:205` |
| AE invoke | `panel.js:152-212`: `locked` checked `:153`, `locked=true; controls.disabled=true` at `:183`, host call after it; `window.cep.fs.readFile` already used at `:193` |
| AE bridge | `bridge.jsx:68-74` `snapshot(l)`; `settings()` `:83`; `call()` `:271-355`; `effect()` throws "Use Add / Connect to apply ..." at `:44` when the effect is missing; `analyse` needs a Target (`targetIndex(l)`, `:307-308`) |
| Nuke dock | `native.py:144-168` `refresh()` (`build(node)` `:154-155`, then `sync()`); `:169-182` `invoke(action)` takes a zero-argument callable; `:187-190` `command(title, key)` (Analyze/Generate buttons `:300`, `:303`, keys `analyze`, `analyse`, `generate`); `:197-206` `control()` (enum knob -> `QComboBox`, `textActivated` -> `write`); status label `:308`, `sync()` `:537-540`; imports `:3-6` (no `G`; `widgets.py:4` exports `G`) |
| Nuke node | status String_knob `Plugin.cpp:359`, `FrameRepairNuke.cpp:407`; engine knobs `Plugin.cpp:389-393`, `FrameRepairNuke.cpp:412-415`; `FrameRepairNuke.cpp:396-402` writes the status on an engine change, `Plugin.cpp` does not; `nuke/menu.py` is 27 lines (hooks `:15`, `:27`) |
| Nuke staging | `cmake/Nuke.cmake:55-63,91-98` copy `menu.py` and `shiftloom_native/{native,widgets,results}.py` at POST_BUILD into the build folder; the active `NUKE_PATH` entry is `~/.nuke/init.py:63` `./Shiftloom-17.1` (a copy of that folder, holds its own `menu.py` and `shiftloom_native/`) |
| Profile path | `Rife.cpp:680-699` `defaultDataDir()`, `:701-711` `loadRifeProfile`, file `rife-profiles/cuda.json` |

## Order against the VFI engines plan (`docs/notes/vfi-engines-plan-r2.md`, not edited)

- **Nuke (finding 2, accepted).** Engines **T9a** (edits `native.py`, scope `:583`), **T14** (edits `native.py:76-118`, `:384-417`, after T8/T9b/T12), plus **T9b** and **T12** (they add the engine entries) all edit or feed `nuke/Shiftloom/native.py`. MT1 starts only after **T9a, T9b, T12 and T14 are committed**, serial with them, never concurrent; MT1 re-reads `native.py` first.
- **After Effects.** MT2 starts only after engines **T6 and T11** are committed (same `panel.js`; they add the engine names) and never runs concurrently with them or with T0 (`install-ae.ps1` installs `panel.js`). Engines T13 does not touch `panel.js`/`bridge.jsx`.
- Files this plan touches: `nuke/Shiftloom/native.py`, `nuke/menu.py`, `after_effects/cep/panel.js`, `after_effects/cep/host/bridge.jsx`. Not touched: C++ files, profiles, `runtime/*`, packaging, the engines plan.
- No new packaged file, so no packaging task.

## Rules that go into every brief

The "Rules that go into every brief" section of `docs/notes/vfi-engines-plan-r2.md` (line 96) applies unchanged: one build at a time per machine with the process check first, no build for a single feature (this plan needs no build at all: Python and JavaScript only), 1-minute and 15-second limits, no background watchers, no push, own-path commits (`GIT_EDITOR=true git commit -m "..." -- <paths>`), no tests/fixtures/probes beyond what a task names, no edge-case handling, no licence work, no size caps, no deletions without the user-approved path list, search only inside the repo (and the named Kamino-3 paths). The tester brief blocks below are pasted inline into every tester prompt (MV1, MV2); a prompt that only links them does not start.

## Tester brief blocks (pasted INSIDE every tester prompt, never linked)

Common: low-cost model only; one in-app check at a time (never overlap); about 15 minutes, one round; no special fixtures (existing shot 28 test comp/script copy, never the original); report on-screen behaviour with screenshot paths; testers fix nothing; the orchestrator confirms no build or GPU measurement is running on that machine first.

**Block A: After Effects on Kamino-3 (Windows). Tools: `aftereffectsmcp` (reads only) and `windows-mcp` (screenshots, mouse, keyboard, windows).**
1. How to exit the application: only when no Analyse, render or interpolation job is running and no progress bar is visible, choose File > Exit (Ctrl+Q). If "Save changes?" appears, click "Don't Save". Never use Task Manager or kill the process.
2. How to close dialog boxes: click the window's X button (top-right) or press Esc.
3. How to accept or reject dialog boxes: accept = click "OK" / "Yes" / "Continue" or press Enter; reject = click "Cancel" / "No" or press Esc. Prefer reject for anything about saving, deleting or overwriting.
4. How to use the mouse for anything not reachable otherwise: take a screenshot with windows-mcp (Snapshot/State), find the control's pixel position, click it with the windows-mcp Click tool at that x,y (double-click = two clicks); drag with the Drag/Move tool; scroll with the Scroll tool; type with the Type/Shortcut tools. aftereffectsmcp is read-only here.
5. NEVER close, quit, kill or crash the app while any generation has been sent to ComfyUI or any task is running. All tasks must have either finished or stalled. Even for a stalled task, stop and ask the orchestrator first; the orchestrator asks the user; the app is closed only after the user answers. The app's own job list showing nothing running is not proof.

**Block B-L: Nuke 17.1 on this Linux host (Dathomir, `/opt/Nuke17.1v1`), Agent Desktop (keep `agent-desktop-accessibility.service` active so AT-SPI stays on; re-observe values after writes, an immediate readback can report a false `write_ignored`).**
1. Exit: only when no Analyze, render or interpolation is running, File > Quit (Ctrl+Q) via Agent Desktop's key tool; if "Save changes?" appears click "Discard". Never `kill`, `pkill` or close the terminal that started Nuke.
2. Close dialogs: Agent Desktop click on the dialog's close (X) button by its accessible name, or press Esc.
3. Accept/reject: accept = click the button named "OK"/"Yes"/"Continue" or press Enter; reject = "Cancel"/"No" or Esc; prefer reject for saving, deleting, overwriting.
4. Mouse: use Agent Desktop's screenshot/observe to get the element tree and positions, click by accessible name or at x,y; double-click = two clicks; use its drag and scroll tools; for custom widgets with no accessible name, click the pixel position from the screenshot.
5. NEVER close, quit, kill or crash the app while any generation has been sent to ComfyUI or any task is running. All tasks must have either finished or stalled. Even for a stalled task, stop and ask the orchestrator first; the orchestrator asks the user; the app is closed only after the user answers. The app's own job list showing nothing running is not proof.

## Execution steps (in order, each with its gate)

1. [solution review, done] The one independent review (`b9ff7a4`) is applied in this revision; dispositions below. Next: **USER APPROVED** of this revision (none yet).
2. [debug/prerequisite] MP1: AE CEP measuring facts (read-only research + one fact read on Kamino-3). Can run any time before MT2.
3. [implementation] MT1 Nuke dock and node status, after engines T9a, T9b, T12, T14.
4. [implementation] MT2 AE dock, after MP1 DONE and engines T6, T11 (serial with them).
5. [independent final review] MT3: a Reviewer who implemented none of MT1/MT2 reviews the exact combined diff (max 3 rounds; after round 3 the implementer fixes once, run the checks, report what is open).
6. [verification] MV1 (Nuke, Dathomir), then MV2 (AE, Kamino-3), one in-app check at a time, never overlapping, never while a build or GPU job runs on that machine.
7. [integration] The orchestrator records status only. Feature DONE needs MP1, MT1, MT2, MT3, MV1, MV2 all DONE and no FAIL/BLOCKED/INCOMPLETE item. The no-NVIDIA-card and two-card branches cannot be run on these hosts (one card each); they are verified by the reviewer reading the code and stay **UNVERIFIED** in the report.

## Tasks

- [ ] **MP1: Facts for the AE measuring route (prerequisite, no code)**
  - Purpose/expected behaviour: remove the unknown "does CEP 12 `createProcess` read `nvidia-smi` on Kamino-3" from MT2 so the implementer does no discovery.
  - Gate: debug/prerequisite. Owner: Researcher (low-cost model). Verification owner: orchestrator checks the note against the DONE line.
  - Scope: read-only. Two parts: (a) Adobe CEP 12 documentation (CEP Cookbook, `window.cep.process`) for the exact signatures and return objects of `createProcess`, `stdout`, `onquit`, `terminate`, and whether `createProcess` opens a console window on Windows; (b) on Kamino-3 (`ssh nick@kamino-3`, PowerShell, each command at most 60 s, one `.ps1` file copied with `scp` to `D:/ShiftloomBuild/`, never inline-quoted): `Test-Path $env:SystemRoot\System32\nvidia-smi.exe`, the same for `C:\Program Files\NVIDIA Corporation\NVSMI\nvidia-smi.exe`, and one run `nvidia-smi --query-gpu=memory.free --format=csv,noheader,nounits` copied verbatim. No AE, no CEP panel run, no file other than the note is written in the repo.
  - Inputs: D1. Order: before MT2.
  - Actions: [ ] read the docs; [ ] run the three Kamino-3 reads; [ ] write `docs/notes/vfi-memory-warning-cep-facts.md` and commit it alone (`GIT_EDITOR=true git commit -m "docs: CEP nvidia-smi facts" -- docs/notes/vfi-memory-warning-cep-facts.md`). DO NOT git push.
  - Deliverable: that note: exact `createProcess`/`stdout`/`onquit`/`terminate` signatures and returns quoted from the source with its URL, the existing absolute `nvidia-smi.exe` path on Kamino-3, the one-line output sample, and a statement of what the docs say about a console window (or that they say nothing).
  - DONE: the note names one existing absolute path and a numeric one-line sample, and quotes the four signatures with `err`/`data` semantics.
  - FAIL/stop: no `nvidia-smi.exe` at either path, or the docs do not describe `createProcess` returns: stop and report to the orchestrator (the user decides the AE route; MT2 is not dispatched). The console-window question is not decidable by MP1; the first on-screen proof is MV2 step 6 (stated in MV2 FAIL).
  - Next gate: MT2.

- [ ] **MT1: Nuke dock and node menu: red engines, status line, measured at the three moments**
  - Purpose/expected behaviour: in the Nuke dock the Engine combo shows `GIMM-VFI`, `BiM-VFI`, `RIFE CUDA` in red when D2/D2b say they do not fit; the closed combo's text is red while a red engine is selected; picking a red engine (in the dock or in the node's own Properties menu, dock open or closed) writes `Not enough graphics memory for <engine>.` to the node's `status`; picking a non-red engine clears that text; free memory is re-read when the node or its Source size changes and right before Analyze / Generate run.
  - Gate: implementation. Owner: Implementer (small).
  - Scope (only these two files): `nuke/Shiftloom/native.py` and `nuke/menu.py`.
    - `native.py`: import `G` from `.widgets` (`from .widgets import ... G`; `widgets.py:4`). New helpers: `free_mib()` (D1 values: `None` ambiguous/timeout, `-1` no card, else MiB), `source_size(node)` (D4), `need_gib(engine, w, h)` and `rife_reserve_gib()` (D2; `cuda.json` found by the `defaultDataDir()` rule: env `SHIFTLOOM_PLUGIN_RUNTIME`, else `LOCALAPPDATA` / `XDG_DATA_HOME` or `HOME/.local/share`, then `ShiftloomPlugins/runtime`; absent or unreadable gives `None`), `is_red(engine, w, h, free)` (D2b), `warn_text(engine)`, `paint(combo, free)` and `apply_status(node)` (used by the dock and `menu.py`).
    - `paint`: per-item `Qt.ForegroundRole` with `G.QBrush(G.QColor("#ff6b6b"))` for red items and cleared for the others; the closed-combo colour is set with a selector-scoped stylesheet so it never reaches the popup: `QComboBox { color: #ff6b6b; } QComboBox QAbstractItemView { color: #ebeff3; }` while a red engine is selected, and the plain `#loom QComboBox` colour (`widgets.py:17-19`) restored otherwise.
    - Hooks: `Dock.build()` after the controls exist (dock open and node change) reads memory and paints; `Dock.sync()` re-reads and re-paints when `source_size(node)` differs from the last painted size, and re-applies the colour from the cached reading (no `nvidia-smi`) after `w.setCurrentText(k.value())` so the closed combo follows the selected engine; the Analyze/Generate buttons: `command()` passes a `measure` flag (`key in ("analyze", "analyse", "generate")`) so `free_mib()` is read and painted before `self.node[key].execute()` (the zero-argument callable in `invoke()` stays).
    - `menu.py`: two registrations `nuke.addKnobChanged(_shiftloom_engine_pick, nodeClass="ShiftloomMotionAlign")` and `... nodeClass="ShiftloomFrameRepairNDK"` (one class string each); the callback returns at once unless `nuke.thisKnob().name() == "engine"`, imports `shiftloom_native.native` lazily, reads memory with `free_mib()`, and calls `apply_status(node)`: red -> `node["status"].setValue("Not enough graphics memory for <engine>.")`; not red and the current status text starts with `Not enough graphics memory for ` -> `setValue("")`; otherwise untouched. This works with the dock closed. Finding 5: the dock write path (`control()` -> `write()` -> `setValue`) fires the same callback, so the dock needs no second status writer.
  - Inputs: engines T9a, T9b, T12, T14 committed; D1-D5, D2b. Order: after all four, serial with T14; re-read `native.py` before editing (it changed).
  - Actions: [ ] re-read `native.py`; [ ] write the helpers and hooks; [ ] confirm by `git diff --stat` that only the two files changed; [ ] commit `GIT_EDITOR=true git commit -m "nuke dock: red engines when graphics memory is too small" -- nuke/Shiftloom/native.py nuke/menu.py`. DO NOT git push. No build exists for these files and none is run.
  - Verification + owner: MT3 reads the diff against D1-D5; MV1 observes it live.
  - Deliverable: the commit.
  - DONE: no engine other than `GIMM-VFI`, `BiM-VFI`, `RIFE CUDA` can be red; `nvidia-smi` is called with a 5 s timeout, never from inside a refresh already running (`self.busy`), and a timeout gives `None`; nothing is disabled (`setEnabled(False)` is not used on items); colours reset when memory or size changes and the popup entries of non-red engines keep the normal colour while a red engine is selected; only an `engine` knob change writes or clears the `Not enough graphics memory for ...` text in `status`; `build()`, `sync()`, `paint()` and failed runs never touch `node["status"]`.
  - FAIL/stop: the `status` knob cannot be written from the callback, or `setValue` from `Dock.write` does not trigger `knobChanged`: stop and report (no C++ edit).
  - Next gate: MT3.

- [ ] **MT2: After Effects dock: red engines, status line, measured at the three moments**
  - Purpose/expected behaviour: in the AE dock (Motion Align and Frame Repair tabs) the Engine `<select>` shows `GIMM-VFI`, `BiM-VFI`, `RIFE CUDA` options in red when D2/D2b say they do not fit; the closed select's text is red while a red engine is selected; the status line shows `Not enough graphics memory for <engine>.` after a red pick in the dock or in the effect's own Engine menu; free memory is read on dock open, when an inspect result names a different layer or size, and right before Analyse, Render timing and Generate send their command.
  - Gate: implementation. Owner: Implementer (small).
  - Scope: `after_effects/cep/host/bridge.jsx` and `after_effects/cep/panel.js` only.
    - `bridge.jsx` `snapshot(l)` (`:68-74`) adds four fields: `state.width = l.source.width`, `state.height = l.source.height`, `state.smi` (the absolute `nvidia-smi.exe` path fixed by MP1, built from `$.getenv("SystemRoot")` when MP1 says System32), and `state.runtime = $.getenv("SHIFTLOOM_PLUGIN_RUNTIME") || (local ? local + "\\ShiftloomPlugins\\runtime" : "")` with `var local = $.getenv("LOCALAPPDATA")` (empty string when unset, never the text "null"). No other bridge change.
    - `panel.js`: `freeMib(cb)` (D1; `createProcess` -> `{err, data: pid}`; `err !== 0` -> `cb(null)`; `stdout` + `onquit` parse; a 5 s timer calls `window.cep.process.terminate(pid)` and `cb(null)`; single settlement so `cb` runs exactly once); `needGib(name, w, h)` (D2 table, matched on the option text); `rifeReserveGib()` (`window.cep.fs.readFile(state.runtime + "\\rife-profiles\\cuda.json")`, parse `reserve_bytes`, `/ 1024**3`; unreadable -> `null`); `isRed(name, w, h, free)` (D2b); `paint()` colours each `option` and the select from the cached reading and the selected option.
    - Hooks (finding 3): `paint()` runs at the end of `selectTab()` (`options()` recreates every option) and at the end of every `render()`, using the cached reading; a fresh `freeMib` runs on dock open (the first inspect), in `render()` when `state.layer` or the size differs from the previous inspect, and before the host call of `analyse`, `retime`, `generate`. Status line: in the dock's `$("controls").onchange` when the target is `#engine`: red -> `message("Not enough graphics memory for <name>.")`; not red and the status text starts with `Not enough graphics memory for ` -> `message("Ready")`. In `render()` after the existing `message(...)` `:139`: only when `!data.error && !data.notice && !data.message`, the layer is the same as the previous inspect, the engine value differs from the previous inspect and the new engine is red, set the warning (so an effect-menu pick shows it); a non-red new engine clears a warning left by it. An error, notice or finished-action message is never overwritten, and a `freeMib` callback never writes `#status`.
    - Effect-menu picks reach the dock only if the select does not keep focus: add `window.onblur = () => { const a = document.activeElement; if (a && a.matches("input,select")) a.blur(); };` (one line next to the `$("controls")` handlers). The `editing` flag is not touched (a dock edit that is not applied yet is still never overwritten).
    - `invoke()` (finding 4): the existing `if(locked...)return` stays first and `locked=true; $("controls").disabled=true;` (`:183`) stays where it is, **before** the measurement; for `analyse`, `retime`, `generate` only the host-call tail after it moves into the `freeMib` callback (and `paint()` runs before it); every other action runs the tail directly. A second click or the 1500 ms inspect timer cannot start a second run or measurement because `locked` is already true. `freeMib` always calls back (timeout or error gives `null`), so the run always continues and `locked` is always released by the existing `reply()` path.
  - Inputs: MP1 DONE (its note is quoted in the brief); engines T6 and T11 committed; D1-D5, D2b. Order: after all three, never concurrent with T6/T11/T0; re-read `panel.js:30-37` first (the lists changed).
  - Actions: [ ] re-read `panel.js`; [ ] write; [ ] `git diff --stat` shows only the two files; [ ] commit `GIT_EDITOR=true git commit -m "ae dock: red engines when graphics memory is too small" -- after_effects/cep/panel.js after_effects/cep/host/bridge.jsx`; [ ] the orchestrator installs with `install-ae.ps1` after T0 when AE is closed (no build). DO NOT git push.
  - Verification + owner: MT3 reads; MV2 observes.
  - Deliverable: the commit.
  - DONE: same as MT1 for the AE lists; `invoke()` still starts Analyse / Render timing / Generate when the measurement errors or times out; the second click cannot re-enter `invoke()` while measuring; the status line follows the rules above and keeps errors; `bridge.jsx` gains the four state fields only; the colours survive a tab switch on the same layer.
  - FAIL/stop: `window.cep.process.createProcess` is missing or returns `err !== 0` for the MP1 path (stop and report the exact return, no Node flag, no other route chosen by the worker); the engine option texts differ from the names in D2.
  - Next gate: MT3.

- [ ] **MT3: Independent final review of the exact MT1 + MT2 diff (new glue only)**
  - Purpose/expected behaviour: findings against the DONE/FAIL lines of MT1/MT2 and D1-D5, D2b; the two constant tables match D2 digit for digit; "ambiguous", "no NVIDIA card" and timeout mean the same in both docks.
  - Gate: independent final review. Owner: Reviewer (implemented neither task); at most 3 rounds, then the implementer fixes once and the result is reported with what is open.
  - Scope: the two commits, read-only.
  - Inputs: MT1, MT2 DONE. Order: after both.
  - Actions: [ ] review; [ ] write the findings to `docs/notes/vfi-memory-warning-final-review-r1.md` (next rounds `-r2`, `-r3`), committed alone.
  - Verification + owner: the Reviewer.
  - Deliverable: the review note.
  - DONE: no open acceptance-blocking finding (or the user accepted it).
  - FAIL/stop: a finding that needs a C++ or packaging change: stop and report to the user as a scope question.
  - Next gate: MV1, MV2.

- [ ] **MV1: Nuke check on Dathomir** (one in-app check, about 15 minutes, existing shot 28 script copy, never the original)
  - Purpose/expected behaviour: the dock and node menu behave as in "What the user will see", observed on screen.
  - Gate: verification. Owner: Tester (low-cost model), brief with the Nuke tester block (Block B-L, "Tester brief blocks" above) pasted inline in full. Verification owner: the orchestrator tracks the screenshots; nobody judges by reading code.
  - Inputs / order: after MT3 DONE; engines T8, T9a, T9b, T12, T14 built; no build, GPU job or other in-app check running (process check first: `pgrep -a 'cargo|rustc|zig|cmake|make|ninja|cc1plus|build-appimage|build-motion-align'`). **Staging first (orchestrator, copy only, no build):** copy `nuke/menu.py` to `~/.nuke/Shiftloom-17.1/menu.py` and `nuke/Shiftloom/{native,widgets,results}.py` to `~/.nuke/Shiftloom-17.1/shiftloom_native/`; confirm with `cmp` that each pair is identical, and that no other `menu.py` / `shiftloom_native` copy earlier on `NUKE_PATH` shadows them (`~/.nuke/init.py:63` is the only add); then start Nuke.
  - Actions: [ ] (1) open the dock on a Motion Align node on the 1080p shot: no engine red; [ ] (2) connect a Constant node with format 5120x2880 to the **Source input (input 1 on Motion Align, input 0 on Frame Repair)** as a node setting, select the node again: `BiM-VFI` red in the list and in the closed combo when selected, `GIMM-VFI` and `RIFE CUDA` not red, popup entries of the other engines in normal colour; [ ] (3) pick `BiM-VFI` in the dock: status "Not enough graphics memory for BiM-VFI."; pick `GIMM-VFI`: that line is gone; pick `BiM-VFI` again from the node's own Properties Engine menu (dock closed once, open once): same line; [ ] (4) click Analyze with `BiM-VFI`: not blocked by the dock (starts, ends with its normal result or the existing out-of-memory error; if it starts, do not close Nuke until it has finished or stalled, rule 5); [ ] (5) repeat 1-3 on a Frame Repair node; [ ] (6) reconnect the 1080p Source: nothing red, status line cleared by picking a non-red engine.
  - Verification + owner: orchestrator tracks the screenshots.
  - Deliverable: screenshot paths for steps 1, 2, 3 (and 5).
  - DONE: every step observed as written. FAIL/stop: a CPU/FFmpeg/Warp engine red, a red engine blocked or disabled, status line missing or stuck, red not cleared in step 6, popup entries of non-red engines red, or Block B-L rule 5 triggered (a job running when exit would be needed: stop and ask the orchestrator).
  - Next gate: MV2.

- [ ] **MV2: After Effects check on Kamino-3** (one in-app check, about 15 minutes, existing shot 28 test comp copy, never the original)
  - Purpose/expected behaviour: as MV1, in the AE dock.
  - Gate: verification. Owner: Tester (low-cost model), brief with the AE tester block (Block A, "Tester brief blocks" above) pasted inline in full. Verification owner: the orchestrator tracks the screenshots.
  - Inputs / order: after MV1 (or its report); engines T6, T7, T11, T13 built, T0 and MT2 installed by the orchestrator with `install-ae.ps1` while AE is closed, AE then started; no build or GPU job running (Kamino-3: `Get-Process cmake,msbuild,cl,link,ninja,PiPLtool -ErrorAction SilentlyContinue`).
  - Actions: [ ] (1) open the dock on the 1080p layer, Motion Align tab (the effect is applied; if the dock says to Add / Connect, click `Add / Connect`): nothing red; [ ] (2) make a 5120x2880 solid layer in the same comp, select it, click `Add / Connect` (applies Motion Align 2), then `Read settings`: `BiM-VFI` red in the list and in the closed select, `GIMM-VFI` and `RIFE CUDA` not red; [ ] (3) pick `BiM-VFI` in the dock: status "Not enough graphics memory for BiM-VFI."; pick `GIMM-VFI`: that line is gone; click `Read settings` (clears the dock edit), then pick `BiM-VFI` in the effect's own Engine menu in Effect Controls and click in the comp panel: within about 3 s the dock status shows the same line; [ ] (4) choose a Target layer and press Analyse with `BiM-VFI`: not blocked by the dock (do not exit AE while it runs, rule 5); [ ] (5) Frame Repair tab on a layer with Frame Repair applied (`Add / Connect` there): red entries follow the same rule, colours stay after the tab switch; [ ] (6) select the 1080p layer again: nothing red; no console window appears at any step and the dock never freezes more than 5 s.
  - Verification + owner: orchestrator tracks the screenshots.
  - Deliverable: screenshot paths for steps 1, 2, 3 (and 5).
  - DONE: every step observed as written. FAIL/stop: as MV1, plus a console window flashing at any step, or the dock frozen more than 5 s, or the effect-menu pick not reaching the status line. A console window or a failing `createProcess` is not worked around by the tester: stop, report to the orchestrator; the user decides the AE route (candidates for a separate task: `system.callSystem` from `bridge.jsx`; a native panel action). Block A rule 5.
  - Next gate: integration.

## Open unknowns (each stays open until the named task answers it)

1. Whether `createProcess` runs `nvidia-smi.exe` without a visible console in AE 2026 (CEP 12): the path and API facts come from MP1; silence is first observable at MV2 step 6, which stops and reports on failure.
2. The no-NVIDIA-card and two-card branches cannot run on these hosts: verified by MT3 reading only; reported UNVERIFIED.

## Dispositions of the single review (`b9ff7a4`)

| # | Severity | Disposition | Reason / where applied |
|---|---|---|---|
| 1 | blocking | **Accepted** | Verified `Plugin.cpp:5-6` (input 0 Target, input 1 Source), `FrameRepairNuke.cpp` input 0 Source, pattern `native.py:374`. D4 reads the Source input; unconnected = unknown size; MV1 step 2 connects the Constant to the Source input. |
| 2 | blocking | **Accepted** | Engines plan edits `native.py` in T9a (`:583`) and T14 (`:76-118`, `:384-417`). MT1 now follows T9a, T9b, T12, T14 serially and re-reads `native.py`. The wrong "not edited" sentence is removed. |
| 3 | blocking | **Accepted in part** | Accepted: exact status set/clear rules, no overwrite of error/notice/message, `paint()` from `selectTab()` and every `render()` with the cached reading, `window.onblur` blur so the effect-menu pick reaches the dock (needed by the spec's "effect menu pick shows the line"). Rejected: reworking the `editing` flag or letting `stamp()` poll while a dock edit is pending; reason: it would overwrite an unapplied dock edit, a behaviour change the user did not ask for (spec scope). MV2 step 3 now reads Settings first so the effect-menu pick is tested without a pending dock edit. |
| 4 | blocking | **Accepted, decided** | Lock placement: `locked=true; controls.disabled` stays before the measurement, only the host-call tail moves; single-settlement `freeMib`, `err`/`pid` handling and `terminate` on the 5 s guard (D1, MT2). The unknown becomes bounded task **MP1** (owner Researcher; deliverable the facts note; DONE/FAIL stated). Decision for the route: CEP `createProcess` is kept, because no other AE route is proven in this repo either (grep finds none) and the alternatives need C++ (out of scope) or `system.callSystem`, which is also unproven; silence cannot be proven without running AE, so it is MV2 step 6 with a defined stop. The r1 claim that T2's FAIL line answers it is removed. |
| 5 | blocking | **Accepted** | `G` import; per-item `QBrush`; selector-scoped stylesheet so popup entries keep the normal colour; repaint from the cached reading in `sync()` after `setCurrentText`; `measure` flag from `command()`; two `addKnobChanged` registrations (one class string each, `menu.py` has no other class registrations to conflict); `apply_status` runs on any `engine` change, dock open or closed, and clears the line on a non-red pick; DONE rewritten to "only an engine knob change writes or clears the text". |
| 6 | blocking | **Accepted** | Tasks renamed MV1/MV2 with Actions, Verification + owner, Deliverable, Inputs/order, DONE, FAIL, and the Block A / Block B-L rule 5 stop. Nuke staging action added (copy `menu.py` and `shiftloom_native/*.py` into `~/.nuke/Shiftloom-17.1`, `cmp`; no build, since a build for single features is banned). MV2 gets the `Add / Connect`, Target layer and Frame Repair apply steps. Both tester blocks are pasted in full above. |
| 7 | should-fix | **Accepted** | Four fields (`width`, `height`, `smi`, `runtime`) all in `snapshot(l)`; `LOCALAPPDATA` guarded; DONE says four. |
| 8 | should-fix | **Accepted** | D1 timeout = `None` (never `-1`); exact unit conversions and `is_red` order D2b. |
| 9 | minor | **Accepted** | Re-read at HEAD: `vfi_worker.py:225` (`div`), `:226-229`, `:44`; `Rife.cpp:387-395`; `panel.js` `options()` `:12-17`, `invoke()` `:152-212`, `readFile` `:193`; `index.html:15` inside `data-tabs="01"` (`:11`); `native.py:154-155`; `menu.py` 27 lines; `Memory.cpp:128-173`; `Rife.cpp:680-699`, `:701-711`; `bridge.jsx:271-355`. |
| 10 | minor | **Accepted** | MT3 deliverable is `docs/notes/vfi-memory-warning-final-review-r1.md` (repo has no `docs/reviews/`). |

## Questions for the user

None. The UX is decided in the spec; the technical choices above are made with reasons. If MP1 or MV2 shows that `nvidia-smi` cannot be read silently from the AE dock, that becomes one concrete question then (route for After Effects), not now.
