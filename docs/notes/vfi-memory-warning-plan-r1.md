# Plan r1: engine memory warning (red engines in the AE and Nuke docks)

Planner output, revision r1, 2026-12-17. Repo `/home/npittas/.t3/projects/shiftloom-motion-align` (main). Not pushed. **Status: waiting for USER APPROVED** (recorded only from the user's explicit approval of this revision). User words and answers: `docs/notes/vfi-memory-warning-spec.md` (read first; nothing is added beyond it). This plan has not had its one review yet; the orchestrator assigns it (single review per scope).

## What the user will see (plain words)

- In the After Effects Shiftloom dock (Motion Align tab and Frame Repair tab) and in the Nuke Shiftloom dock (Motion Align and Frame Repair nodes), the Engine list shows an engine in red when the graphics card's free memory is too small for it at the current shot size. Engines that do not use the graphics card (CPU, FFmpeg, Warp / blend, Whole frames, Automatic) are never red.
- The effect menu in After Effects and the node's Engine menu in Nuke keep plain names. Picking a red engine there, or in the dock, shows one short status line: "Not enough graphics memory for <engine>." Picking is still allowed; if it really runs out the existing out-of-memory error appears as now.
- Free memory is read when the dock opens, when the selected layer (After Effects) or node (Nuke) or its frame size changes, and right before Analyse (and Generate / Render timing) starts. No NVIDIA card or no working NVIDIA driver: every engine that needs the card is red. More than one NVIDIA card: nothing is turned red (the app cannot tell which one the engine will use; same rule as the existing reserve check).

## Decisions this plan makes (technical, with the reason)

- **D1 Measuring: `nvidia-smi --query-gpu=memory.free --format=csv,noheader,nounits` (MiB), run by each dock itself.** Reason: it reads the card's free memory without loading a model or the worker, exists on both hosts wherever the NVIDIA driver is installed (Windows `%SystemRoot%\System32\nvidia-smi.exe`, Linux on PATH), and needs no change to the C++ plug-ins, no new panel action id and no packaging change. Rejected: the existing C++ reader `fr::freeVram()` (`framerepair/Memory.cpp:128`, NVML, used by `Rife.cpp:389` `requireReserve`) because the After Effects dock cannot call it without a new native panel action (`PanelAction.inl`, `bridge.jsx` `queue`) and a new job round trip, and the Nuke dock is Python; rejected: starting the worker or torch (loads a model, seconds). The reading keeps `freeVram`'s rule: exactly one GPU line is a reading; two or more lines is "ambiguous" (nothing red); no card, no driver or an unparsable output is "no NVIDIA card" (CUDA engines red).
  - After Effects (Windows only): CEP `window.cep.process.createProcess(<SystemRoot>\System32\nvidia-smi.exe, "--query-gpu=memory.free", "--format=csv,noheader,nounits")`, output collected with `window.cep.process.stdout(pid, cb)` and parsed in the `onquit(pid, cb)` callback. No console window, no Node needed (the manifest has no Node flag). The path comes from the bridge (`$.getenv("SystemRoot")`).
  - Nuke (Windows and Linux): Python `subprocess.run(["nvidia-smi", ...], capture_output=True, timeout=5, creationflags=CREATE_NO_WINDOW on Windows)`.
- **D2 Need per engine and shot size (fitted to the measured points in `docs/notes/vfi-gimm-memory-result.md`; peak reserved is used because it is what the card must hold).** `Mpx` = padded frame pixels in millions. The red test is `free_GiB < need_GiB x 1.05`. Margin 5% only: the fits pass exactly through the measured points and peak reserved already contains the allocator's slack; a larger margin would turn the measured-working BiM 4K frame (20.78 GiB reserved, 22.5 GiB free) red, which contradicts "red when it will not work".

| Engine | Padded size | Need (GiB) | Fit points (measured, GiB reserved) |
|---|---|---|---|
| GIMM-VFI | width and height each rounded up to a multiple of 32 (`vfi_worker.py:46` `GIMM_PAD`); the motion size is fixed by the ds rule `min(0.5, 960/max(w,h))` (`vfi_worker.py:207`), so only the full-size part grows | `5.40 + 0.42 x Mpx` | 1080p (1920x1088, 2.089 Mpx) 6.27; 4K ds 0.25 (3840x2176, 8.356 Mpx) 8.88 |
| BiM-VFI, untiled (n = 1) | width and height each rounded up to a multiple of 128 (`2 ** (BIM_PYR_LEVEL + 1)`, `vfi_worker.py:223`) | `3.92 x Mpx` | 1080p (1920x1152, 2.212 Mpx) 8.68 |
| BiM-VFI, tiled (n >= 2) | same padding; `n = ceil(sqrt(padded_pixels / (1920 x 1152)))` exactly as `vfi_worker.py:225-229` | `0.73 + 2.40 x Mpx` | 1080p 2x2 (2.212 Mpx) 6.04; 4K 2x2 (3840x2176, 8.356 Mpx) 20.78 |
| RIFE CUDA | none (size independent) | `reserve_bytes` from `<runtime>/rife-profiles/cuda.json`, no margin | the same number `requireReserve` (`Rife.cpp:386-394`) compares with free VRAM when the run starts |
| RIFE CPU, FFmpeg, Warp / blend, Whole frames, Automatic | not applicable | never red | they do not use the card (Automatic is decided by the plug-in at run time) |

  Above 4K and in between the same lines are used (extrapolation, no size cap; the plan r2 states above 4K is not measured). GIMM below 1080p uses the same line (a little high, which is the safe side). The figures are the measured ones, not the profile `reserve_bytes` of GIMM/BiM (T5 of the engines plan): the profile holds one number, the dock needs a size-dependent one. RIFE's profile file already exists on each machine; if it cannot be read, RIFE CUDA is not turned red (the run's own check still decides).
- **D3 Where the numbers live.** The three formulas are written once in each dock (`panel.js`, `native.py`) as a small constant table; both copies are checked against D2 by the reviewer. Rejected: a shared JSON file, because it needs a new packaged file (`cmake/Nuke.cmake:92`, `packaging/linux/payload.sh:15`, the Windows packager) for a handful of numbers.
- **D4 Shot size.** After Effects: the selected layer's source size `l.source.width` x `l.source.height` (the footage the engine receives), added to `snapshot(l)` (`bridge.jsx:68`) so every inspect result carries it. Nuke: `node.width()` x `node.height()`. If a size is not known the engine is not turned red.
- **D5 Warm worker.** The reading is "free now". If a warm worker of the same engine already holds memory, free now is lower than a fresh start would see; this is accepted (warn only, no special case).
- **D6 Out of scope on purpose.** The AE Retimer Interpolator popup and Nuke Retime Interpolator knob (not in the docks); Nuke's own Render menu (not a dock action); the retired OpenFX dock `nuke/Shiftloom/panel.py`; any change to the C++ plug-ins, profiles, worker or setup; blocking a run.

## Code map (verified at `2ee53e6`)

| Area | Place |
|---|---|
| AE dock engine lists | `after_effects/cep/panel.js:34-35` (`selectTab`): tab 0 `Automatic, RIFE CPU, RIFE CUDA, Whole frames, FFmpeg` (+ GIMM-VFI, BiM-VFI from engines T6); tabs 1/2 `FFmpeg, RIFE CPU, RIFE CUDA` (+ two from engines T11); `options()` `:11-16`; `#engine` select `index.html:15`; value `engine` written from data `:122`, sent in `invoke` `:165` |
| AE dock open / change | first `invoke("inspect")` `panel.js:287`; refresh by stamp `:290-299` (stamp includes `app.project.revision`, so an effect-menu change re-inspects); result handler `render()` `:108-139` ends with `message(...)` `:139`; dock-side engine change `$("controls").onchange` `:220` |
| AE size and runtime path | `bridge.jsx:68-74` `snapshot(l)` (state is JSON-encoded to the panel); effect engine value `settings()` `:83-85` (`state.engine`) |
| AE Analyse / Render timing / Generate start | `panel.js:162-212` `invoke(action)`; actions `analyse`, `retime`, `generate` (`index.html:21`); host side `bridge.jsx` `call()` `:271-353` |
| Nuke dock engine combo | `nuke/Shiftloom/native.py:197-206` (`control`, Enumeration knob becomes `QComboBox`), `:242-251` Motion Align row, `:302` Frame Repair row, value refresh `sync()` `:537-566`; node change `refresh()` `:144-168` (`build(node)` when the node changes `:155-156`); status label `:308`, `:540` |
| Nuke Analyse / Generate start | `native.py:187-190` `command()` and `:169-182` `invoke()`; buttons `:300`, `:303` |
| Nuke node menus | `nuke/Plugin.cpp:389-393` Motion Align Engine knob (list from engines T9b), `nuke/FrameRepairNuke.cpp:412-415` (T12); status String_knob `Plugin.cpp:359`, `FrameRepairNuke.cpp:407`; Python hooks `nuke/menu.py:15-33` (`addOnUserCreate`) |
| Existing free-VRAM reader (not reused, see D1) | `framerepair/Memory.cpp:128-170` |
| Profile path | `Rife.cpp:680-712` `defaultDataDir()` (`SHIFTLOOM_PLUGIN_RUNTIME`, else `%LOCALAPPDATA%` / `$XDG_DATA_HOME` / `$HOME/.local/share`, then `ShiftloomPlugins/runtime`), `rife-profiles/cuda.json` |

## Order against the VFI engines plan (`docs/notes/vfi-engines-plan-r2.md`, not edited here)

- After Effects task T2 below needs engines **T6** (Motion Align 2 list in `panel.js`) and **T11** (Frame Repair list, same file, after T6) committed, because it edits the same `panel.js` lines and keys on the engine names those tasks add. Never concurrent with T6/T11.
- Nuke task T1 below needs engines **T9b** and **T12** (they add `GIMM-VFI` and `BiM-VFI` to the node Engine knobs) committed; `native.py` and `menu.py` are not edited by the engines plan.
- Files this plan touches: `nuke/Shiftloom/native.py`, `nuke/menu.py`, `after_effects/cep/panel.js`, `after_effects/cep/host/bridge.jsx`. Not touched: `runtime/vfi_setup.py`, `runtime/vfi-runtime-lock.txt`, `runtime/setup.py` (engines T2), the engines plan files, C++ files, profiles.
- No new packaged file, so no packaging task. `panel.js` and `bridge.jsx` are already installed by `install-ae.ps1` (engines T0); `native.py` and `menu.py` are already staged.

## Rules that go into every brief

The "Rules that go into every brief (verbatim intent)" section of `docs/notes/vfi-engines-plan-r2.md` applies here unchanged (by reference, not copied), including the one-build-at-a-time rule, the 1-minute and 15-second limits, no push, own-path commits, and the "Tester brief blocks" pasted inline into every tester prompt. The orchestrator pastes those blocks into the tester prompts of V1 and V2; a prompt that only links them does not start. No tests, no fixtures, no edge-case handling, no licence work, no size caps.

## Execution steps (in order, each with its gate)

1. [solution review] The one independent review of this plan (orchestrator assigns the Reviewer); the planner applies its findings with dispositions, no second review. Then **USER APPROVED** of the revision.
2. [implementation, after engines T9b and T12] T1 Nuke dock and node status.
3. [implementation, after engines T6 and T11, serial with them] T2 AE dock.
4. [independent final review] T3: a Reviewer who implemented none of T1/T2 reviews the exact combined diff (max 3 rounds; after round 3 fix once, run the checks, report what is open).
5. [verification] V1 (Nuke, Dathomir) then V2 (AE, Kamino-3), one in-app check at a time, never overlapping.
6. [integration] The orchestrator records status only. Feature DONE needs T1, T2, T3, V1, V2 all DONE and no FAIL/BLOCKED/INCOMPLETE item. The no-NVIDIA-card branch cannot be run on these hosts (both have one card); it is verified by the reviewer reading the code and stays marked UNVERIFIED in the report.

## Tasks

- [ ] **T1: Nuke dock and node menu: red engines, status line, measured at the three moments**
  - Purpose/expected behaviour: in the Nuke dock the Engine combo shows `GIMM-VFI`, `BiM-VFI` and `RIFE CUDA` in red when D2 says they do not fit the current free memory; the closed combo's text is red while a red engine is selected; picking a red engine (in the dock or in the node's own Properties menu) sets the node's status text to `Not enough graphics memory for <engine>.`; free memory is re-read when the node (or its width x height) changes and right before the Analyse / Generate buttons run.
  - Gate: implementation. Owner: Implementer (small).
  - Scope: `nuke/Shiftloom/native.py` only for the dock; `nuke/menu.py` only for one `nuke.addKnobChanged` registration for `ShiftloomMotionAlign` and `ShiftloomFrameRepairNDK` on knob `engine` (it imports the helper from `shiftloom_native.native`, lazily). New helpers in `native.py`: `free_mib()` (D1 via subprocess; returns `None` = ambiguous, `-1` = no NVIDIA card, else MiB), `need_gib(engine, w, h)` (D2 table, engine matched by the combo item text: `GIMM-VFI`, `BiM-VFI`, `RIFE CUDA`; any other text returns `None`), `rife_reserve_gib()` (reads `reserve_bytes` from `cuda.json` under the runtime folder of `defaultDataDir()` rules, env `SHIFTLOOM_PLUGIN_RUNTIME`, else `LOCALAPPDATA` or `XDG_DATA_HOME`/`HOME/.local/share`), `is_red(engine, w, h, free)`, `paint()` (per-item `Qt.ForegroundRole` on the combo model with the existing `ROSE`-independent red `#ff6b6b`, plus combo stylesheet colour for the selected text). Hooks: `Dock.build()` after the controls exist (dock open and node change), `Dock.sync()` when `(node.width(), node.height())` differs from the last painted size, `Dock.invoke()` before `action()` when the action is Analyse or Generate (`command()` buttons `analyze`, `analyse`, `generate`). The combo `textActivated` path already writes the knob; the knobChanged callback in `menu.py` sets `status` for node-menu and dock picks alike.
  - Inputs: engines T9b and T12 committed (the list entries exist); `docs/notes/vfi-gimm-memory-result.md`; D1-D5 above. Order: after both.
  - Actions: [ ] write the helpers and hooks; [ ] `python -m py_compile` is not a verification; no build exists for these files; [ ] confirm by reading that no other file is changed; [ ] commit with `GIT_EDITOR=true git commit -m "nuke dock: red engines when graphics memory is too small" -- nuke/Shiftloom/native.py nuke/menu.py`. DO NOT git push.
  - Verification + owner: Reviewer (T3) reads the diff against D1-D5; V1 observes it live.
  - Deliverable: the commit.
  - DONE: no engine other than GIMM-VFI, BiM-VFI, RIFE CUDA can ever be red; `nvidia-smi` is called with a 5 s timeout and never while a dock refresh is already running; entries and picking are never blocked (no `setEnabled(False)` on items); colours reset to normal when the free memory or size changes; the status text is set only for a red pick and never overwrites an error the node set.
  - FAIL/stop: the node's `status` knob cannot be written from Python (stop and report, no C++ edit); `nvidia-smi` cannot be started from the Nuke process without a window (report).
  - Next gate: T3.

- [ ] **T2: After Effects dock: red engines, status line, measured at the three moments**
  - Purpose/expected behaviour: in the AE dock (Motion Align and Frame Repair tabs) the Engine `<select>` shows `GIMM-VFI`, `BiM-VFI` and `RIFE CUDA` options in red when D2 says they do not fit; the closed select's text is red while a red engine is selected; the status line shows `Not enough graphics memory for <engine>.` after picking a red engine in the dock's list or in the effect's own Engine menu (the effect-menu change reaches the dock through the existing stamp refresh); free memory is read on dock open, after every inspect result that names a different layer or size, and right before Analyse, Render timing and Generate send their command.
  - Gate: implementation. Owner: Implementer (small).
  - Scope: `after_effects/cep/host/bridge.jsx`: `snapshot(l)` adds `state.width = l.source.width`, `state.height = l.source.height`; one `state.systemRoot = $.getenv("SystemRoot")` and `state.runtime = $.getenv("SHIFTLOOM_PLUGIN_RUNTIME") || $.getenv("LOCALAPPDATA") + "\\ShiftloomPlugins\\runtime"` set where the state is built (no other bridge change). `after_effects/cep/panel.js`: `freeMib(cb)` (D1, `cep.process.createProcess`, `stdout`, `onquit`; cb gets `null` for ambiguous, `-1` for no NVIDIA card, else MiB), `needGib(engineName, w, h)` (D2 table, matched on the option text), `rifeReserve()` (reads `<runtime>\rife-profiles\cuda.json` with `window.cep.fs.readFile`, already used at `:146`, parses `reserve_bytes`), `paint()` (per-`option` `style.color` and the select's own `style.color` from the selected option), the status-line call inside `render()` and the dock `onchange`, and in `invoke()` a measure-then-continue step for `analyse`, `retime`, `generate` (the tail from `locked=true` becomes a function called from the `freeMib` callback; the existing `locked` check stays first so a second click cannot start a second measurement). The engine names are read from the option texts, so the lists from engines T6/T11 are not edited here.
  - Inputs: engines T6 and T11 committed; D1-D5. Order: after T6 and T11, never concurrent with them (same file).
  - Actions: [ ] write; [ ] re-read `panel.js:34-35` first (the lists changed with T6/T11); [ ] commit with `GIT_EDITOR=true git commit -m "ae dock: red engines when graphics memory is too small" -- after_effects/cep/panel.js after_effects/cep/host/bridge.jsx`; [ ] the orchestrator installs with `install-ae.ps1` when AE is closed (T0's script, no build needed for JS). DO NOT git push.
  - Verification + owner: Reviewer (T3); V2 observes it live.
  - Deliverable: the commit.
  - DONE: same conditions as T1 for the AE lists; `invoke()` still starts Analyse / Render timing / Generate when the measurement fails or times out (a 5 s guard inside `freeMib`); no console window appears; `bridge.jsx` changes are the three state fields only.
  - FAIL/stop: `window.cep.process.createProcess` is missing or returns an error for an existing `nvidia-smi.exe` (stop and report the exact return value; no Node flag, no other route chosen by the worker); the engine option texts differ from the names in D2.
  - Next gate: T3.

- [ ] **T3: Independent final review of the exact T1 + T2 diff (new glue only)**
  - Purpose/expected behaviour: findings against the DONE/FAIL lines of T1 and T2 and against D1-D5; the two constant tables match the D2 table digit for digit; the Nuke and AE rules for "ambiguous" and "no NVIDIA card" are the same.
  - Gate: independent final review. Owner: Reviewer (implemented neither task); at most 3 rounds, then the implementer fixes once and the result is reported.
  - Scope: the two commits; read-only.
  - Inputs: T1, T2 DONE. Order: after both.
  - Actions: [ ] review; [ ] write findings to `docs/reviews/<date>-engine-memory-warning-final-review.md`, committed alone.
  - Verification + owner: the Reviewer.
  - Deliverable: the review note.
  - DONE: no open acceptance-blocking finding (or the user accepted it).
  - FAIL/stop: a finding that needs a C++ or packaging change: stop and report to the user as a scope question.
  - Next gate: V1, V2.

- [ ] **V1: Nuke check on Dathomir** (one in-app check, about 15 minutes, existing shot 28 script copy)
  - Purpose/expected behaviour: observed on screen, no code reading.
  - Gate: verification. Owner: Tester (low-cost model), brief with the Block B-L procedures pasted inline.
  - Scope: observe only. Steps: (1) open the Shiftloom dock on a Motion Align node on the 1080p shot: no engine red, free memory about 22 GB; (2) set a Constant node with format 5120x2880 as the node's input (a node setting, not a fixture) and select the Motion Align node again: `BiM-VFI` red in the list and in the closed combo when selected; `GIMM-VFI` and `RIFE CUDA` not red; (3) pick `BiM-VFI` in the dock: status line "Not enough graphics memory for BiM-VFI."; pick it again from the node's own Properties Engine menu after choosing another engine: same line; (4) click Analyze with BiM-VFI selected: the run is not blocked (it starts and ends with the existing result or out-of-memory error); (5) repeat steps 1-3 on a Frame Repair node; (6) switch back to the 1080p input: nothing red.
  - Inputs: T3 DONE. Evidence: screenshots of the dock in steps 1, 2, 3.
  - DONE: every step observed as written. FAIL: a CPU/FFmpeg/Warp engine red, a red engine blocked, status line missing, red not cleared in step 6.
  - Next gate: V2.

- [ ] **V2: After Effects check on Kamino-3** (one in-app check, about 15 minutes, existing shot 28 test comp copy)
  - Purpose/expected behaviour: as V1.
  - Gate: verification. Owner: Tester (low-cost model), brief with Block A inline.
  - Scope: observe only. Steps: (1) open the dock on the 1080p layer, Motion Align tab: nothing red; (2) select a 5120x2880 solid layer in the same comp and press Read settings: `BiM-VFI` red, others not; (3) pick `BiM-VFI` in the dock list, then pick `GIMM-VFI`, then pick `BiM-VFI` in the effect's own Engine menu: the status line shows "Not enough graphics memory for BiM-VFI." for the BiM picks and not for GIMM-VFI; (4) press Analyse with BiM-VFI: it is not blocked by the dock; (5) Frame Repair tab: same red entries; (6) select the 1080p layer again: nothing red; no console window flashes at any step.
  - Inputs: V1 passed (or reported). Evidence: screenshots of steps 1, 2, 3.
  - DONE / FAIL: as V1; plus FAIL if a console window appears or the dock freezes more than 5 s.
  - Next gate: integration.

## Open unknowns (each stays open until the named task answers it)

1. Whether `cep.process.createProcess` runs `nvidia-smi.exe` silently inside AE 2026's CEP 12 panel: answered by T2's FAIL line and V2.
2. The no-NVIDIA-card branch and the two-card branch cannot be run on the two hosts: verified by T3 reading only; reported as UNVERIFIED.

## Questions for the user

None. UX is decided in the spec; the technical choices above are made with reasons.
