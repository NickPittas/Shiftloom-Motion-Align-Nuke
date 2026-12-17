# Plan r1: GIMM-VFI and BiM-VFI as extra retime/interpolation engines next to RIFE (AE + Nuke)

**USER APPROVED: none yet.** Planner output, revision r1, 2026-12-17. Repo `/home/npittas/.t3/projects/shiftloom-motion-align` (main). Not pushed. This revision gets exactly ONE independent review (dispatched by the orchestrator), the planner applies it with a disposition per finding, then it goes to the user. USER APPROVED is recorded only from the user's explicit approval of this revision.

Evidence read for this plan: `docs/notes/rife-ball-research.md`; the RIFE code (`framerepair/rife_worker.py`, `Rife.cpp/.h`, `Retime.h`, `runtime/rife_setup.py`, `runtime/setup.py`, `engine/perf/*`); the bake-off folder on Kamino-3 `D:\ShiftloomBuild\vfi-bakeoff\` (`scripts\run_gimm.py`, `run_bim.py`, `run_rife.py`, `run_full.py`, `report.md`, logs, `git diff` of the cloned repos, checkpoint digests); the HF API for `GSean/GIMM-VFI`; the concurrent plan `docs/notes/ma2-rife-keys-ui-plan-r2.md`. Everything marked **(unverified)** was not proven by something I read.

## What the user will see (plain words)

- **Engine menus get two new choices, "GIMM-VFI" and "BiM-VFI", added at the end of each list.** Existing entries and saved choices keep their meaning. You pick the engine per shot, as you do now.
  - After Effects, Motion Align 2: Effect Controls "Engine" and the dock's Motion Align Engine box: `Automatic | RIFE CPU | RIFE CUDA | Whole Frames | FFmpeg | GIMM-VFI | BiM-VFI`. "Automatic" never picks GIMM or BiM.
  - After Effects, Frame Repair: effect "Engine" and the dock's Frame Repair Engine box: `FFmpeg | RIFE CPU | RIFE CUDA | GIMM-VFI | BiM-VFI`.
  - After Effects, "Shiftloom RIFE Retimer" effect: a new last control "Interpolator: RIFE | GIMM-VFI | BiM-VFI". A Retimer made by Create RIFE Retimer from an analysis starts with the engine you analysed with.
  - Nuke: the Shiftloom Motion Align node Engine `RIFE CUDA | FFmpeg | Warp / blend | GIMM-VFI | BiM-VFI`; the Frame Repair node Engine `FFmpeg | RIFE CPU | RIFE CUDA | GIMM-VFI | BiM-VFI`; the Shiftloom Retime node gets an "Interpolator" menu. The Nuke dock shows the same lists because it reads the node's own menus.
- **Setup:** one more explicit setup step, `python -I runtime/setup.py vfi`, next to `face` and `rife`. It downloads a second private Python environment (PyTorch + the CUDA helper library cupy, several GB, like RIFE's) and about 270 MB of model files, once, and never at load or render time. Both models share it. Until it is done, and until a measured, approved profile exists for the model, choosing GIMM-VFI or BiM-VFI gives a named error ("GIMM-VFI is not set up ...") and nothing else changes. RIFE is untouched.
- **Speed on the RTX 4090 at 1920x1080 (measured in the bake-off, per in-between frame):** RIFE about 0.02 s; BiM-VFI about 0.29 s; GIMM-VFI about 0.75 s in the half-resolution-flow setting (the final figure comes from P2). A 45-frame clip stretched to 89 frames: RIFE about 2 s, BiM about 13 s, GIMM about 32 s of interpolation. In After Effects the Retimer renders each frame this way, so GIMM-VFI is a "pick for the hard shots" choice, not a playback choice.
- **What it fixes:** on the fast ball (8.5, 26.5) RIFE draws no ball; GIMM-VFI shows it fairly sharp, BiM-VFI shows it soft with a ghost. You judge the real results (rule: the user judges generations).

### Why a 6 GB model ran out of GPU memory (the answer to your question)

The model files are small (GIMM-VFI 123 MB plus its flow network 65 MB). The memory is not the weights, it is the work done on each frame. GIMM-VFI-F first estimates motion in both directions with FlowFormer, which compares every position of frame A with every position of frame B (an all-pairs cost volume at 1/8 size, in 32-bit numbers, then a transformer over it). That cost grows with the **square** of the pixel count: doubling width and height makes it about 16 times bigger, not 4. In the bake-off the 6.4 GB figure was with motion estimated at half size (`DS_SCALE 0.5`, the README setting for 2K); the picture is still synthesised and returned at full 1920x1080. At full-size motion estimation it needed far more than the 24 GB card had left (about 6 GB was already used by other apps), Windows spilled into system RAM, and the run never finished (two runs, 5 and 7 minutes, killed). This explanation comes from reading the code and the bake-off numbers; **P2 measures it stage by stage** before anything is built.

## Decisions this plan makes (each is a recommendation; the one marked O needs the user)

- **D1 One worker, model by name.** `framerepair/rife_worker.py` keeps its file name and protocol `shiftloom-rife-1`. The `open` message gets an optional `"model": "rife"|"gimm"|"bim"` (default `rife`, behaviour unchanged). One runtime per family: `python/rife` is untouched; a new `python/vfi` holds one venv plus `source/gimm`, `source/bim` and their weights. A separate venv is chosen so RIFE's runtime lock and manifest digests, which its approved profile pins, do not change. Cost: a second torch venv on disk.
- **D2 Engine = new enum values appended after the old ones.** `Sampling::Gimm = 4`, `Sampling::Bim = 5`, `RifeBackend::Gimm = 4`, `Bim = 5` (type names stay, no rename churn). Popup values are appended, so saved choices keep their meaning. For the Rust engines (`Sampling` u8 at `engine/perf/Follow.cpp:222`; Frame Repair engine u8 at `framerepair/Analysis.cpp:248`) the new values map to the existing "RIFE CUDA" value, exactly as `Ffmpeg` already maps to `RifeCuda` at `Follow.cpp:222`; the Rust comment (`third_party/shiftloom-engines/src/align/timing.rs:49-52`) says the RIFE variants select a backend only. **No Rust change.**
- **D3 Slot cache separates models for free.** `engine/perf/Sampling.cpp:47-66` hashes the worker identity (`sourceTreeSha256`, `flownetSha256`, ...) into every slot key, so a GIMM or BiM result is never served for RIFE. The per-model identity digests therefore must differ (T1).
- **D4 Profiles.** `rife-profiles/cuda.json` and `cpu.json` stay as they are for RIFE; GIMM and BiM use `rife-profiles/gimm-cuda.json` and `bim-cuda.json` with the same 16-field schema (`Rife.cpp:322-366`), CUDA only. **Editing `rife_worker.py` changes its SHA, and the existing RIFE records pin `worker_sha256` (`c696d26c...` on Kamino-3), so the RIFE records must be re-issued with the new SHA and the same measured values (T5).** Records are user-approved values; they are written with `approved: true` only after the user approves the measured numbers.
- **D5 GIMM memory.** P2 finds the highest motion-estimation resolution that fits the budget with exact optimisations (fp16/bf16 autocast in FlowFormer only, the two directions one after the other, freeing the cost volume, row-chunked correlation which gives identical results, then a 3/4-size flow as the last resort). The frame itself is always read, synthesised and returned at its full source size. No cap on frame size is added anywhere.
- **D6 Live Retimers.** `RifeSession::retimeFrame/warmRetime/retimePreview` (`Rife.cpp:1029-1095`) get a model argument; one warm worker session per process stays, and it is restarted when the model changes. Startup warm-up keeps warming RIFE only.
- **O1 (user ruling needed):** `setup.py vfi` downloads several GB and takes more than the one-minute limit for non-build commands (AGENTS.md rule 7). The plan asks the user to treat each one-time `setup.py vfi` run (Kamino-3 and Dathomir) as a build-class run: one at a time, 15-minute ceiling, foreground checks of at most 15 s. Until the user answers, T2's verification is BLOCKED, not waived.

## Where RIFE is selectable or used today (file:line)

| Area | Place |
|---|---|
| Worker, runtime, client | `framerepair/rife_worker.py:219-286` `load_runtime`, `:290` `run_model`, `:439` main; `framerepair/Rife.h:23-100`, `Rife.cpp:35-36` protocol, `:322-366` profile parse, `:701` `loadRifeProfile`, `:713-795` `verifyReady`, `:803-` `interpolate`, `:1029-1095` retime API, `:1100-1155` `openExclusive` (runtime dir `python/rife` at `:1105`, open op at `:1148`); `framerepair/Retime.h:6-30`; `runtime/rife_setup.py`, `runtime/rife-runtime-lock.txt`, `runtime/setup.py:665,685` |
| Host binding | `engine/perf/Timing.h:18` `Sampling`; `Sampling.h:15-19,45,76` `RifeBackend`, `sampleBackend`, `RifeFactory`; `RifeBinding.cpp:20-126` factory + identity (`:59`); `Analysis.cpp:374,379,448`; `Reuse.cpp:103,116`; `Follow.cpp:222`; `Dispatch.cpp:1732,1787`; `Sampling.cpp:47-66` slot key |
| AE Motion Align 2 effect | `after_effects_ma2/MotionAlign2AE.h:63` `SamplingValue`; `MotionAlign2AE.cpp:590` Engine popup, `:1003`, `:2395`, `:2451`, `:2472-2474`, `:2572` (factory), `:2852`, `:2875` |
| AE dock (CEP) | `after_effects/cep/panel.js:34-35` engine lists (both tabs); `host/bridge.jsx:85,143,325` pass `f(9)`/`f(1)` as a number |
| AE Frame Repair effect | `after_effects_fr/FrameRepairAE.h:27,39-41` `kEngine*`; `FrameRepairAE.cpp:1639-1653` worker path, `:1656-1672` `engineFromPopup`, `:2359-2365` popup `"FFmpeg\|RIFE CPU\|RIFE CUDA"`, `:1731-1735` |
| AE "Shiftloom RIFE Retimer" effect | `after_effects_fr/RetimeAE.inl:5-38` params ids 1-7, `num_params = 8`, `:42-60` read, `:118-135` render, `:178-181` warm/stop; `RetimePiPL.r` |
| Frame Repair core | `framerepair/FrameRepair.h:23` `enum class Engine`, `:74`, `:107` `RifeConfig rife`; `Generate.cpp:56-60` labels; `Analysis.cpp:140-147` session open, `:193`, `:248` Rust job engine; `bridge/src/repair.rs:256-262` (0/1/2), `:444` |
| Nuke Motion Align node | `nuke/Plugin.cpp:389-393` Engine enum `{"RIFE CUDA","FFmpeg","Warp / blend"}`, `:367`, `:414`, `:629-664` engine to `Sampling`, `:1505` `siblingRifeFactory`, `:1634`; `nuke/FollowNuke.cpp:441,467,494-497,536,615-618,675` (record headers `evaluated-cuda-v1` etc.); `nuke/MotionAlignNuke.cpp:1428` status text (legacy OFX node, text only) |
| Nuke Frame Repair node | `nuke/FrameRepairNuke.cpp:129-145,412-415,460-461`; `nuke/RepairResults.cpp:89,107-109` |
| Nuke Retime node | `nuke/Retime.cpp:44,131,154-196` (calls `fr::retime(..., mn::retimeWorker(), ...)` at `:~158`) |
| Nuke dock | `nuke/Shiftloom/panel.py:35` (`METHODS`, legacy OFX Motion Align `sampling` knob, **not extended**), `:105` (Frame Repair list), `:257-258`, `:417-420`; `nuke/Shiftloom/native.py:242-251,302` (`control("engine")` reads the node's own menu), `:216` Create RIFE Retimer; `nuke/Shiftloom/results.py:118` label only |
| Packaging | `cmake/AfterEffectsResources.cmake:59,81-82`, `cmake/Nuke.cmake:68`, `packaging/windows/package.py:43,59-62`, `packaging/windows/Installer.cs:148,168-176,302`, `packaging/linux/payload.sh:10,16,21`, `packaging/linux/runtime-files.sh:6`, `packaging/linux/install.sh:19,102-120`, `README.md:25-29` |

Out of scope on purpose: the legacy OFX Motion Align node (`nuke/MotionAlignNuke.cpp`, `panel.py:35` `METHODS`); CPU backends for GIMM/BiM; VFIMamba (blocked in the bake-off); changing RIFE itself.

## File overlap with the approved plan `ma2-rife-keys-ui-plan-r2.md` (being implemented now) and the order that follows

| File | r2 touches | This plan touches | Rule |
|---|---|---|---|
| `after_effects_ma2/MotionAlign2AE.h` | T1 renumbers `ParamIndex` `:28-49` | `:63` `SamplingValue` | T6 after r2's AE chain (T1..T6b, T11, T12) is committed |
| `after_effects_ma2/MotionAlign2AE.cpp` | T1 `paramsSetup :501-671` (includes the Engine popup `:590`), T3b/T4 `analyseNow`/Analyse button, T5 | `:590`, `:1003`, `:2395`, `:2451`, `:2472-2474` | T6 after the same AE chain |
| `after_effects_ma2/ExportRetime.inl` | T3 | copy engine into the new Retimer | T13 after r2 T3/T11 committed |
| `nuke/Plugin.cpp` | T7b `:440-442` | `:389-393`, `:629-664` | T9 after r2 T7b committed |
| `nuke/Shiftloom/native.py` | T7, T8, T10 | `place_retimer` (copy engine) | T14 after r2 T8/T10 committed |
| `after_effects/cep/panel.js` | none (r2 says no edit) | `:34` | disjoint, may go any time after T4 |
| `after_effects/cep/host/bridge.jsx`, `index.html`, `Panel.cpp`, `PanelAction.inl`, `nuke/menu.py` | yes | **not touched** | T7 only checks (read) that `bridge.jsx:141-156` does not compare the Retimer's property count |

Everything else (worker, setup, client, `engine/perf`, `framerepair/`, Frame Repair AE/Nuke, Retimer effects, packaging) is disjoint from r2 and may proceed in parallel with it, serial among themselves. Nuke files `nuke/Shiftloom/{delivery,panel,results,widgets}.py` carried user edits during r2; T12 runs `git status` first and stops and reports if `panel.py` is dirty.

## Rules that go into every brief (verbatim intent)

Shiftloom binding rules (AGENTS.md) apply. In particular: roles (orchestrator never codes or reviews); one build at a time per machine with the process check first (this host `pgrep -a 'cargo|rustc|zig|build-appimage|build-motion-align'`; Kamino-3 PowerShell `Get-Process cmake,msbuild,cl,link,ninja,PiPLtool -ErrorAction SilentlyContinue`) and confirm no agent builds; no release or full build and no installer build for this feature; 15-minute ceiling; never change build flags or scripts to get past a failure (stop and report the exact error); no background watchers; every non-build command at most 1 minute (ruling O1 covers `setup.py vfi`); waits at most 15 s; no tests, fixtures or probes beyond P2; no edge-case handling beyond the task text; no licence work; no size caps; minimal surface (reuse the RIFE worker shape, `RifeSession`, profiles and the slot cache, no second subsystem); search only inside the repo and `D:\ShiftloomBuild` on Kamino-3 (never system-, home- or mount-wide); never touch `D:\ShiftloomBuild\vfi-bakeoff` originals (P2 works in a copy); no deletions without the user-approved path list; **DO NOT `git push`**; commit only own paths with `GIT_EDITOR=true git commit -m "..." -- <paths>`; a conflicting or unclear instruction means stop and report. Writers work in this checkout on disjoint files, no worktrees. Build commands: Nuke (this host, Dathomir): `scripts/build-nuke-linux.sh` (incremental, 18 s baseline in `docs/BUILD.md`); AE (Kamino-3): `scripts\windows\build-ae.ps1` incremental, only the touched targets (`ShiftloomMotionAlign2AE`, `ShiftloomFrameRepairAE`, the Retimer module target read from `cmake/AfterEffectsFrameRepair.cmake:60-80`, `ShiftloomControls` if a dock file changed). Kamino-3 access: `ssh nick@kamino-3` (PowerShell); write `.ps1` files locally, `scp` to `D:/ShiftloomBuild/`, run with `powershell -NoProfile -ExecutionPolicy Bypass -File`; never inline-quote.

## Tester brief blocks (pasted INSIDE every tester prompt, never linked)

Common: low-cost model only; one in-app check at a time (never overlap); about 15 minutes, one round; no special fixtures (use the existing shot 28 test comp/script copy, never the original); report on-screen behaviour with screenshot paths; testers fix nothing; the orchestrator confirms no build or GPU measurement is running on that machine first.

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
5. NEVER close, quit, kill or crash the app while any generation has been sent to ComfyUI or any task is running. All tasks must have either finished or stalled. Even for a stalled task, stop and ask the orchestrator first; the orchestrator asks the user; the app is closed only after the user answers.

## Execution steps (in order, each with its gate)

0. [solution review] The one independent review of this plan; the planner applies it with dispositions; the user approves the revision. Nothing below starts before USER APPROVED.
1. [debug/prerequisite] P1 (read-only research) and P2 (the one bounded measurement on Kamino-3). They may run side by side because P1 reads and P2 uses the GPU.
2. [user gate] The user judges P2's images and approves the GIMM motion-estimation setting; the user rules on O1.
3. [implementation, serial, disjoint from r2] T1 worker, T2 setup, T3 client, T4 `engine/perf` binding, T5 profiles, T7 AE Retimer parameter, T8 Nuke Retime knob, T10 Frame Repair core, T11 Frame Repair AE, T12 Frame Repair Nuke, T15 packaging and docs.
4. [implementation, after r2] T6 AE Motion Align 2 menu, T9 Nuke Motion Align node, T13 AE Retimer starts from the analysed engine, T14 Nuke Retime starts from the analysed engine. Each begins only when the r2 commits it overlaps are in.
5. [independent final review] A Reviewer who implemented or debugged none of these tasks reviews the exact combined diff of all commits against the DONE/FAIL lines, new glue only (the libraries behind the models are proven by the bake-off). At most 3 rounds; after round 3 remaining findings are fixed once, built, and reported as open.
6. [verification] V1-V5 on the post-review builds. If code changes after a verification step, the affected V is re-run.
7. [integration] The orchestrator records status only. Feature DONE needs every task DONE, P1/P2 answered, V1-V5 passed with screenshots, review approved, no FAIL/BLOCKED/INCOMPLETE item. A passing build alone is not DONE. T15 stays **IMPLEMENTED / UNVERIFIED** (named missing gate: installer and AppImage builds) until the next release that bundles finished work; no release build is started for this feature.

## Bounded prerequisite tasks

- [ ] **P1: Pin the sources, weights, patches and package list for GIMM-VFI and BiM-VFI (research)**
  - Purpose/expected behaviour: one document from which T2 can stage both models reproducibly, with no discovery left.
  - Gate: debug/prerequisite. Owner: Researcher (read-only).
  - Scope: repo; `D:\ShiftloomBuild\vfi-bakeoff\{repos,scripts,venv-main,report.md}` (read-only); `https://github.com/GSeanCDAT/GIMM-VFI`, `https://github.com/KAIST-VICLab/BiM-VFI`, `https://huggingface.co/GSean/GIMM-VFI` and the BiM README Google Drive link. No installs, no runs.
  - Inputs: facts already read: GIMM-VFI commit `dbc56449994a3c2e045d46fd46bed570239913f8`, HF `GSean/GIMM-VFI` rev `ab7735cdcfbd2e03c1bf2819380a25e8a4f321d1`, `gimmvfi_f_arb_lpips.pt` 122,823,503 B sha `f2d52a1424d857a921e56fb82d9312ec27d58bbcbd58a7c3534593b9e6157858`, `flowformer_sintel.pth` 65,066,969 B sha `a7ae0cf958312bea17a0b01fe95b34a4fe3ff0c937d0dee3afeec872bd506ac8`, config `configs/gimmvfi/gimmvfi_f_arb.yaml`; BiM-VFI commit `df79cbcad4214d48911040def459174d0a4c9791`, `bim_vfi.pth` 82,749,822 B sha `510cbcb07a7f8fcb17b4da241bbee2a6e20a8eb9bb423cf4df4815b7cd6d1cc0` (Google Drive id `18Wre7XyRtu_wtFRzcsit6oNfHiFRt9vC`), model args `pyr_level=3, feat_channels=32`; bake-off venv: CPython 3.11.9, torch 2.11.0+cu128, torchvision 0.26.0+cu128, numpy 2.4.6, cupy_cuda12x 14.2.0, cuda_toolkit 12.9.2.0, nvidia_cuda_nvrtc_cu12 12.9.86, einops 0.8.2, omegaconf 2.4.0, easydict 1.15, timm 0.4.12, yacs 0.1.6, loguru 0.8.0, scipy 1.17.1. The bake-off's compatibility patches to GIMM are exactly: `configs.py` and `modules/module_config.py` dataclass `field(default_factory=...)` (3 lines + 3 lines) and `modules/softsplat.py` `cuda_launch` using `cupy.RawModule(code=..., options=())` instead of `cupy.cuda.compile_with_cache`. BiM needed none; `costvol.py` already uses `cupy.RawModule` and `run_bim.py` imports `modules.components.bim_vfi.bim_vfi` through stub parent packages and a no-op `register`.
  - Actions: [ ] write the exact old-text/new-text replacement table for the three GIMM files (from the Kamino-3 `git diff`, read-only); [ ] list the minimal set of source files each model needs (GIMM: `src/models/**`, `src/utils/**` incl. `lpips/alex.pth`, `configs/gimmvfi/gimmvfi_f_arb.yaml`; BiM: `modules/components/bim_vfi/*.py`, `utils/padder.py`) and how BiM's `from ..components import register` and `utils.padder` imports resolve without the training stack; [ ] list every import-time or construct-time download (lpips/torchvision `pretrained`, timm, `torch.hub`, HF) and the offline-safe way to avoid each; [ ] list the minimal pip set with versions for the new runtime lock, marking which versions the bake-off proved (Windows, CPython 3.11.9) and that CPython 3.12.9 and Linux are **not** yet proven; [ ] read the source and state how each model takes an arbitrary t in (0,1) and its padding (GIMM `InputPadder(.., 32)` in `run_gimm.py`; BiM pads inside `forward` to a multiple of `2^(pyr_level+1)` and must unpad) and the model's expected input range (GIMM takes [0,1] and multiplies by 255 itself; BiM normalises by mean and std inside `forward`); [ ] find a download recipe for `bim_vfi.pth` that works with `urllib` (Google Drive confirm page) and verifies the sha above; [ ] compute the sha256 of the two GitHub source archives at the pinned commits (small downloads).
  - Verification + owner: orchestrator checks every item is filled with a file:line or URL; no technical judgment.
  - Deliverable: `docs/notes/vfi-engines-pins.md`, committed alone.
  - DONE: all items answered with evidence; BiM download recipe either proven by one verified download of the file (sha match) or stated as BLOCKED.
  - FAIL/stop: BiM weights cannot be fetched and sha-verified by a script: report BLOCKED for BiM only (GIMM continues; the user is told). A source needs `nvcc` or another toolchain that pip cannot provide: report, do not work around.
  - Next gate: T1/T2.

- [ ] **P2: Measure GIMM-VFI memory and speed at full source size, and BiM-VFI at full size, on the user's shot (the one bounded measurement)**
  - Purpose/expected behaviour: find the highest GIMM motion-estimation resolution that fits the 24 GB card with other apps running, using exact optimisations, with output always at full source size; record peak VRAM and speed for the profile values; produce images for the user to judge.
  - Gate: debug/prerequisite (measurement). Owner: Implementer (hard), working only in a new copy.
  - Scope: Kamino-3 (RTX 4090, `nvidia-smi` showed 5,478 MiB used by other apps). Copy `D:\ShiftloomBuild\vfi-bakeoff\repos\GIMM-VFI` and `...\scripts\run_gimm.py` to a new folder `D:\ShiftloomBuild\vfi-bakeoff\opt\` and edit only there; run with `D:\ShiftloomBuild\vfi-bakeoff\venv-main\Scripts\python.exe` (CPython 3.11.9, torch 2.11.0+cu128, same torch as RIFE's lock). Inputs `src_08.png src_09.png src_26.png src_27.png` (1920x1080, in the bake-off folder). The relevant code: `src/models/generalizable_INR/gimmvfi_f.py:304-384` `forward` (`ds_factor` resizes only the images that go to `cal_bidirection_flow`; `frame_synthesize(..., full_img=full_size_img)` synthesises at full size), `flowformer/core/FlowFormer/LatentCostFormer/encoder.py:349` `CostPerceiverEncoder`, `:485-493` `corr` (`einsum("bhid, bhjd -> bhij", ...)`), `attention.py`, `decoder.py`; `softsplat.py` (cupy, fp32 via `custom_fwd(cast_inputs=torch.float32)`).
  - Inputs: P1 not required (same venv as the bake-off). Order: first GPU job on Kamino-3 that day; no build and no tester running on Kamino-3.
  - Actions: [ ] every run is its own process with `torch.cuda.set_per_process_memory_fraction(16/24)` so an over-budget config raises a clean out-of-memory error instead of spilling into system RAM, a watchdog that ends the process after 45 s, and per-stage peaks (flow / INR flow / synthesis) via `torch.cuda.reset_peak_memory_stats` and `max_memory_allocated/reserved` around each stage; [ ] C0: `ds_factor 0.5`, fp32 (reproduces 751 ms and 6.4 GB, proves the harness); [ ] C1: `ds_factor 1.0`, unchanged (expected out-of-memory: record which stage); [ ] C2: C1 with autocast fp16 or bf16 around FlowFormer only; [ ] C3: C2 with the two flow directions run one after the other and the cost volume freed; [ ] C4: C3 with the correlation computed in row chunks and consumed immediately (results identical to unchunked); [ ] C5 only if none of C2-C4 fits: C4 at `ds_factor 0.75`; [ ] for the first config that fits at `ds_factor 1.0` (else C5), write `08.5` and `26.5` images plus an extra pair of frames at t=0.25 and 0.75 on pair 26/27 (proves arbitrary t), then run that config once on the same frames bicubic-scaled to 3840x2160 (memory and speed only); [ ] run BiM-VFI once at 3840x2160 with `run_bim.py`'s call (memory and speed only; its 1080p numbers 290 ms and 8.9 GB reserved are already measured); [ ] crop the ball region (1:1) of C0 vs chosen config vs RIFE vs BiM for 8.5 and 26.5.
  - Budget used to decide: peak reserved at 1920x1088 at most 16 GiB (24 GiB card, 6 GiB held by other apps, 2 GiB margin); lower is preferred. Speed is reported, not gated.
  - Verification + owner: the orchestrator checks the table is complete and the images exist (evidence tracking only); **the user judges the images and approves the setting** ("USER APPROVED: GIMM motion-estimation setting").
  - Deliverable: `docs/notes/vfi-gimm-memory-result.md` (table: config, motion-estimation size, precision, peak allocated, peak reserved, ms per frame, peaking stage, finished y/n, image paths), the code change of the chosen config as `runtime/vfi-gimm-memory.patch` (diff against the P1 patched source), image paths on Kamino-3. Committed alone.
  - DONE: table complete for C0-C4 (C5 if needed), chosen config named with its numbers at 1080p and 4K for GIMM and BiM, ball crops produced.
  - FAIL/stop: a run exceeds 60 s without its own watchdog; another GPU job is running; a config silently spills (reserved above the cap). If no `ds_factor 1.0` config fits, that is not a plan failure: the finding (highest size that fits, and the stage that blocks the rest) is the result and C0 or C5 is the setting the user is asked about.
  - Next gate: user approval of the setting, then T1.

## Implementation tasks

- [ ] **T1: Worker serves GIMM-VFI and BiM-VFI by name**
  - Purpose/expected behaviour: `open` with `"model": "gimm"|"bim"` loads that model from `python/vfi` and answers the same `F` float requests with a full-size frame; `"rife"` or no model behaves exactly as today.
  - Gate: implementation. Owner: Implementer (hard).
  - Scope: `framerepair/rife_worker.py` only: `load_runtime` (`:219-286`, branch on `msg.get("model","rife")`; the RIFE branch untouched), new `load_gimm`/`load_bim` that stage `sys.path`, build the model (GIMM: `create_model`, `load_state_dict(strict=True)`, the P2 config; BiM: `BiMVFI(pyr_level=3, feat_channels=32)` loading `bim_vfi.pth` with `weights_only=False`, as the repo's own pickle) and return a small adapter object with the same `.inference(img0, img1, timestep, scale)` call that `run_model` (`:290-311`) already uses, so `run_model`'s 64-multiple replicate pad and crop stay and `api['load_runtime']` / `api['run_model']` keep the signatures that `packaging/linux/install.sh:106-113` and `Installer.cs:172-173` call; the ready event gains `"model"`; identity per model: `source_tree_sha256` = digest of `source/<model>`, `flownet_sha256` = sha256 of the main checkpoint (GIMM: `gimmvfi_f_arb_lpips.pt`; the second checkpoint and every other digest sit in the model's manifest, covered by `manifest_sha256`), manifest schema `shiftloom-vfi-runtime-1`; out-of-memory path (exit 3) and the "no silent fallback" rule unchanged. The offline guards at the top stay; anything P1 lists as a download-at-import is disabled.
  - Inputs: P1, P2 (patch and setting). Order: before T2.
  - Actions: [ ] edit; [ ] `python -I -m py_compile` with the RIFE runtime's venv python on Kamino-3 and here; [ ] run the existing RIFE open (`load_runtime` for rife) and one 64x64 `run_model` against the installed Kamino-3 RIFE runtime to prove RIFE is unchanged.
  - Verification + owner: worker (compile + RIFE open), independent final review (the RIFE branch is byte-identical in behaviour).
  - Deliverable: commit `framerepair/rife_worker.py`.
  - DONE: compiles; RIFE open and 64x64 inference pass; no change to protocol constants or the RIFE branch; gimm/bim identity digests are distinct from RIFE's and from each other.
  - FAIL/stop: the RIFE branch needs any edit beyond adding the branch point; the worker cannot construct a model without network access (report which call).
  - Next gate: T2 (the worker's model branches are exercised on a staged runtime there).

- [ ] **T2: `setup.py vfi` stages the shared GIMM/BiM runtime (Windows and Linux)**
  - Purpose/expected behaviour: `python -I runtime/setup.py vfi` creates `<runtime>/python/vfi` (`venv`, `source/gimm`, `source/bim`, weights, `runtime-lock.txt`, `manifest.json`) atomically from pinned downloads, refuses to overwrite an existing runtime, shows progress lines like `rife_setup.py`, and downloads nothing at load or render time.
  - Gate: implementation. Owner: Implementer (hard).
  - Scope: new `runtime/vfi_setup.py` (modelled on `runtime/rife_setup.py`: staging dir, SHA-256 pins for both source archives and all three checkpoints from P1, exact-text replacement table from P1 with a hard stop if an old text is not found, venv, `pip install --no-deps -r`, import check, `pip freeze` lock, manifest with all digests and `source_tree_sha256` per model), new `runtime/vfi-runtime-lock.txt` (P1's pip set; CUDA 12.8 torch index as in `rife_setup.py:INDEX`), `runtime/setup.py:665` (add component `vfi`) and `:685` (branch calling `vfi_setup.py` with `root / "python/vfi"`). The `python_version() != "3.12.9"` guard at `setup.py:670-672` is kept.
  - Inputs: P1, P2, T1. Order: after T1; needs the O1 ruling to run.
  - Actions: [ ] write; [ ] run `setup.py vfi` once into a new scratch directory set by `SHIFTLOOM_PLUGIN_RUNTIME` on Kamino-3 (Windows, CPython 3.12.9) and once on Dathomir (Linux) under the O1 time box; [ ] with the staged runtime, run the worker open for gimm and bim and one 64x64 request each, then one 1920x1080 request each at t=0.5.
  - Verification + owner: worker records the commands and results; independent final review reads the setup for exact-pin and refusal behaviour.
  - Deliverable: commit the three files; log paths of both runs.
  - DONE: both machines complete setup, both models answer a 1920x1080 request in the P2 budget, a second `setup.py vfi` onto the same path refuses, no network access during the model calls (worker run with the network not needed).
  - FAIL/stop: cupy cannot compile its kernels under CPython 3.12.9 or on Linux with pip-only CUDA pieces; a pinned digest differs; the run exceeds the O1 ceiling. Stop, report the exact error, no flag or script changes on the spot; a separate task decides (e.g. a pure-PyTorch replacement of the cupy kernels, which would need its own plan).
  - Next gate: T3.

- [ ] **T3: Client opens a worker by model and exposes the model to the retime API**
  - Purpose/expected behaviour: `RifeSession::open` and the retime calls take a model; GIMM and BiM use the `python/vfi` runtime and their own profile; a warm retimer session restarts when the model changes.
  - Gate: implementation. Owner: Implementer (hard).
  - Scope: `framerepair/Rife.h` (add `enum class Model : uint8_t { Rife, Gimm, Bim }`, `RifeConfig::model`, `loadRifeProfile(dataDir, backend, model)`), `framerepair/Rife.cpp` (`loadRifeProfile :701` path `rife-profiles/gimm-cuda.json` / `bim-cuda.json` for the new models and `cuda.json`/`cpu.json` for RIFE; `openExclusive :1100-1155`: runtime dir `python/vfi`, check `manifest.json` and `source/<model>`, send `"model"` in the open op at `:1148`; `verifyReady :713-795` also checks the ready event's `model`; GIMM and BiM with `Backend::Cpu` throw a named error; `retimeFrame`, `warmRetime`, `retimePreview`, `stopRetime` `:1029-1095` take a `Model` and reset the owned session when it differs; the RIFE calls keep working through a default of `Model::Rife`), `framerepair/Retime.h:27-30` (`retime(..., model, ...)`). The profile parser's 16-field schema is unchanged. The padded-grid check `:827` uses the profile's `max_padded_grid`; values come from T5 (P2: the final policy for frame sizes is recorded there, no frame size is rejected by this task).
  - Inputs: T1, T2. Order: after T2.
  - Actions: [ ] edit; [ ] build the Nuke module on Dathomir with the incremental script (no other build running).
  - Verification + owner: worker (build passes, log path), reviewer.
  - Deliverable: commit those three files.
  - DONE: build passes; RIFE call sites compile unchanged through defaults; the retimer test in V1/V2 later shows the model switch.
  - FAIL/stop: build fails (stop, report the exact error); a second process-wide permit scheme is needed (the existing single permit `permitTaken` is kept).
  - Next gate: T4.

- [ ] **T4: Engine/perf binds the new engines**
  - Purpose/expected behaviour: `Sampling::Gimm/Bim` and `RifeBackend::Gimm/Bim` run through the same analysis, restage, slot and record code as the other engines.
  - Gate: implementation. Owner: Implementer (hard).
  - Scope: `engine/perf/Timing.h:18` (append `Gimm = 4, Bim = 5`), `Sampling.h:15-19` (`RifeBackend` and `sampleBackend`), `Analysis.cpp:374` (limit now `Sampling::Bim`), `:379`, `:448` (backend text `"cuda"` for all three CUDA engines), `Reuse.cpp:103` (`rustGroup` stays `cuda` for the new ones), `:116` (the `cuda()` lambda includes them), `Follow.cpp:222` (map `Gimm/Bim` to `RifeCuda` for the Rust call, like `Ffmpeg`), `Dispatch.cpp:1732,1787` (read only: pass-through), `RifeBinding.cpp` (`makeRifeFactory`: choose `fr::Model` from the backend; `SharedSampler::identity()` reports `backend/device` `cuda`, plus the digests the session reports; `:59`), plus every other reader or writer of these numeric values that a grep for `Sampling::` and `RifeBackend` finds (the implementer lists them in the report).
  - Inputs: T3. Order: after T3.
  - Actions: [ ] edit; [ ] Nuke build on Dathomir (it links `engine/perf` with `SHIFTLOOM_BUILD_FR_CORE`).
  - Verification + owner: worker (build), reviewer (list of touched value sites is complete).
  - Deliverable: commit.
  - DONE: build passes; an analysis record written with `Sampling::Gimm` re-reads; a RIFE CUDA record from before still re-reads and `Sampling` values 0-3 are unchanged.
  - FAIL/stop: any change to an existing numeric value or record layout would be needed; stop and report.
  - Next gate: T5.

- [ ] **T5: Profiles for GIMM-VFI and BiM-VFI, and RIFE profiles re-issued for the new worker**
  - Purpose/expected behaviour: the measured, approved records exist on each machine, so the engines become available.
  - Gate: implementation (data, no code). Owner: Implementer (small).
  - Scope: `<runtime>/rife-profiles/` on Kamino-3 (`C:\Users\Nick\AppData\Local\ShiftloomPlugins\runtime\`) and Dathomir (`~/.local/share/ShiftloomPlugins/runtime/`): new `gimm-cuda.json` and `bim-cuda.json` with the 16 fields (`Rife.cpp:322-366`): digests from the ready event of T2's run, `reserve_bytes` from P2's peak reserved for that model plus margin, `max_padded_grid` and `request_deadline_secs` from P2 (1080p and 4K figures), `approved` false until the user approves the numbers; `cuda.json` and `cpu.json` keep every value and get the new `worker_sha256` (sha256 of the T1 worker). Keep an unmodified copy of the previous RIFE records next to them in a new dated folder (no deletion).
  - Inputs: P2, T1, T2. Order: after T2; the user approves the numbers before `approved: true`.
  - Actions: [ ] write records; [ ] present the numbers to the orchestrator for the user's approval; [ ] set `approved: true` only after "USER APPROVED: profile values".
  - Verification + owner: worker runs the host's own parser through the Nuke build (a RIFE retime on the re-issued record opens), reviewer.
  - Deliverable: the record files (listed by path and sha in the report; records live outside the repo).
  - DONE: RIFE opens with the re-issued records on both machines; gimm and bim records parse; approved flags match the user's answer.
  - FAIL/stop: a record would need a field outside the 16; the user has not approved (stays BLOCKED).
  - Next gate: V1/V2 and T6-T14.

- [ ] **T6: AE Motion Align 2 menus (effect and dock) offer GIMM-VFI and BiM-VFI** *(after the r2 AE chain)*
  - Purpose/expected behaviour: the Engine popup ends with `GIMM-VFI|BiM-VFI` (values 6 and 7); both run the fractional-sampling path exactly like RIFE CUDA.
  - Gate: implementation. Owner: Implementer (hard).
  - Scope: `after_effects_ma2/MotionAlign2AE.h:63` (append `kSamplingGimm`, `kSamplingBim`), `MotionAlign2AE.cpp` the popup string (was `:590`, now inside r2's rewritten `paramsSetup`), the three "is a sampling engine" tests (`:1003`, `:2395`, `:2451`), the mapping to `perf::Sampling` (`:2472-2474`), the Status or message texts that name the engine (grep `RIFE`), `after_effects/cep/panel.js:34` (both tab lists; Motion Align `[...,"FFmpeg","GIMM-VFI","BiM-VFI"]`, Frame Repair list is T11).
  - Inputs: T4, T5, r2 AE chain committed. Order: after r2.
  - Actions: [ ] edit; [ ] incremental Kamino-3 build of `ShiftloomMotionAlign2AE` and `ShiftloomControls` (panel.js is staged with the dock), log path in the report.
  - Verification + owner: worker (build), V2.
  - Deliverable: commit.
  - DONE: build passes; V2 rows 1-3.
  - FAIL/stop: r2's renumbering is not committed; the new value would collide with an existing id.
  - Next gate: independent final review.

- [ ] **T7: AE "Shiftloom RIFE Retimer" gets an Interpolator popup**
  - Purpose/expected behaviour: a last control "Interpolator: RIFE|GIMM-VFI|BiM-VFI" (id 8, default RIFE); the live render uses the chosen model; changing it restarts the warm worker.
  - Gate: implementation. Owner: Implementer (small).
  - Scope: `after_effects_fr/RetimeAE.inl`: params (`:5-38`, add popup id 8, `out->num_params = 9`), `retimePre :42-60` (the `get` lambda treats ids 1 and 8 as popups) and the data passed to render, the call at `:127-129` (`retimePreview(..., model, ...)`), `RetimePiPL.r` only if it holds the parameter count (read it). Read-only check: `after_effects/cep/host/bridge.jsx:141-156` and `mixProperty` (`:~486`) must not require an exact property count (r(1)...r(7) addressing is unchanged because the new parameter is last).
  - Inputs: T3. Order: after T3; independent of r2.
  - Actions: [ ] edit; [ ] incremental Kamino-3 build of the Retimer module target.
  - Verification + owner: worker (build), V2.
  - Deliverable: commit.
  - DONE: build passes; r(1)..r(7) indices unchanged; saved projects with the old 8-parameter Retimer need the effect re-applied (accepted cost, same as r2, no migration).
  - FAIL/stop: `bridge.jsx` compares the Retimer property count exactly: stop and report the conflict with r2.
  - Next gate: independent final review.

- [ ] **T8: Nuke Retime node gets an Interpolator knob**
  - Purpose/expected behaviour: `ShiftloomRetime` has a last enum knob "Interpolator" (RIFE, GIMM-VFI, BiM-VFI; default RIFE); the render uses it.
  - Gate: implementation. Owner: Implementer (small).
  - Scope: `nuke/Retime.cpp` (`knobs`, `:~62-95`, add the knob last; the `fr::retime(...)` call at `:~158` passes the model; `node_help :44` text).
  - Inputs: T3. Order: after T3; independent of r2.
  - Actions: [ ] edit; [ ] Nuke build on Dathomir.
  - Verification + owner: worker (build), V1.
  - Deliverable: commit.
  - DONE: build passes; old scripts load with RIFE.
  - FAIL/stop: build fails.
  - Next gate: independent final review.

- [ ] **T9: Nuke Motion Align node Engine list** *(after r2 T7b)*
  - Purpose/expected behaviour: Engine = `RIFE CUDA | FFmpeg | Warp / blend | GIMM-VFI | BiM-VFI`; values 3 and 4 run the Follow sampling path; the saved records and status text name the engine.
  - Gate: implementation. Owner: Implementer (hard).
  - Scope: `nuke/Plugin.cpp:389-393` (list and tooltip), `:414` and `:650` (messages), `:629-664` (the `engine > 2` check and the `engine == 0 ? RifeCuda : Ffmpeg` mappings now cover 3 and 4), `nuke/FollowNuke.cpp:467,536,615-618,675` (record headers and the `backend ==` checks accept the new backends; new headers for the new backends, old ones unchanged).
  - Inputs: T4, T5, r2 T7b committed. Order: after r2.
  - Actions: [ ] edit; [ ] Nuke build on Dathomir.
  - Verification + owner: worker (build), V1.
  - Deliverable: commit.
  - DONE: build passes; a saved script from before opens with its old engine.
  - FAIL/stop: the enum index of an existing entry would change.
  - Next gate: independent final review.

- [ ] **T10: Frame Repair core offers GIMM-VFI and BiM-VFI**
  - Purpose/expected behaviour: `fr::Engine` has `GimmCuda`, `BimCuda`; Analyse admits the same runs as RIFE CUDA, Generate interpolates with the chosen model, labels name it.
  - Gate: implementation. Owner: Implementer (hard).
  - Scope: `framerepair/FrameRepair.h:23,74,107` (append), `Generate.cpp:56-60` (labels), `Analysis.cpp:140-147` (open with the model; `RifeConfig::model`), `:193` and `:248` (the u8 sent to Rust maps `GimmCuda/BimCuda` to the RIFE CUDA value 2; verified against `bridge/src/repair.rs:256-262` which accepts 0, 1, 2 only). No Rust edit.
  - Inputs: T3. Order: after T3; independent of r2.
  - Actions: [ ] edit; [ ] Nuke build on Dathomir.
  - Verification + owner: worker (build), reviewer.
  - Deliverable: commit.
  - DONE: build passes; engine values 0-2 unchanged.
  - FAIL/stop: Rust needs a new value (it must not; stop and report).
  - Next gate: T11, T12.

- [ ] **T11: AE Frame Repair effect and dock list**
  - Purpose/expected behaviour: Engine popup `FFmpeg|RIFE CPU|RIFE CUDA|GIMM-VFI|BiM-VFI` (values 4 and 5).
  - Gate: implementation. Owner: Implementer (small).
  - Scope: `after_effects_fr/FrameRepairAE.h:39-41`, `FrameRepairAE.cpp:2363` (popup string and `num_choices` if set), `:1656-1661` `engineFromPopup`, `:1731-1735`; `after_effects/cep/panel.js:34` Frame Repair list (panel.js is also T6's file: T11 goes after T6 or the two are one commit pair; never concurrent).
  - Inputs: T10. Order: after T10 and after T6.
  - Actions: [ ] edit; [ ] incremental Kamino-3 build of `ShiftloomFrameRepairAE` and `ShiftloomControls`.
  - Verification + owner: worker (build), V2.
  - Deliverable: commit.
  - DONE: build passes.
  - FAIL/stop: build fails.
  - Next gate: independent final review.

- [ ] **T12: Nuke Frame Repair node and dock list**
  - Purpose/expected behaviour: `engine` knob `FFmpeg|RIFE CPU|RIFE CUDA|GIMM-VFI|BiM-VFI`; the dock shows it.
  - Gate: implementation. Owner: Implementer (small).
  - Scope: `nuke/FrameRepairNuke.cpp:129-145` (accept 3 and 4 in the selection check), `:412-415`, `:460-461` (tooltips), `nuke/Shiftloom/panel.py:105` (the Frame Repair list; `git status` on the file first, stop if it has uncommitted user edits). `panel.py:35` stays.
  - Inputs: T10. Order: after T10.
  - Actions: [ ] edit; [ ] Nuke build on Dathomir.
  - Verification + owner: worker (build), V1.
  - Deliverable: commit.
  - DONE: build passes.
  - FAIL/stop: `panel.py` is dirty.
  - Next gate: independent final review.

- [ ] **T13: AE Retimer created from an analysis starts with the analysed engine** *(after r2 T3 and T11)*
  - Purpose/expected behaviour: Create RIFE Retimer (and r2's auto-add and Reset) sets the Retimer's Interpolator to RIFE, GIMM-VFI or BiM-VFI to match the Engine used.
  - Gate: implementation. Owner: Implementer (small).
  - Scope: `after_effects_ma2/ExportRetime.inl` (the ExtendScript at `:53-86`: `r(8).setValue(model)` after the effect is added or updated; the model is read from the engine popup the way the caller already reads parameters; both callers pass it through r2's new `exportRetime` signature).
  - Inputs: T6, T7, r2 T3/T11. Order: after both.
  - Actions: [ ] edit; [ ] Kamino-3 build of `ShiftloomMotionAlign2AE`.
  - Verification + owner: worker (build), V2.
  - Deliverable: commit.
  - DONE: build passes; RIFE CPU/CUDA, FFmpeg and Whole Frames give model RIFE.
  - FAIL/stop: r2's signature does not carry the engine and an extra parameter is needed (report; one more parameter is within scope, a new subsystem is not).
  - Next gate: independent final review.

- [ ] **T14: Nuke Retimer created from an analysis starts with the analysed engine** *(after r2 T8 and T10)*
  - Purpose/expected behaviour: the ShiftloomRetime node created by Create RIFE Retimer (and r2's auto-add/Reset) sets its Interpolator from the Motion Align node's Engine.
  - Gate: implementation. Owner: Implementer (small).
  - Scope: `nuke/Shiftloom/native.py` `place_retimer` (r2 T8's helper): set `interpolator` on create and update.
  - Inputs: T8, T9, r2 T8/T10. Order: after all.
  - Actions: [ ] edit; [ ] Nuke build on Dathomir is not needed (Python only); the check is that Nuke loads the module (V1).
  - Verification + owner: V1.
  - Deliverable: commit.
  - DONE: V1 row 4.
  - FAIL/stop: `place_retimer` is not committed by r2.
  - Next gate: independent final review.

- [ ] **T15: Packaging lists and setup text (no installer build)**
  - Purpose/expected behaviour: the next release carries `runtime/vfi_setup.py`, `vfi-runtime-lock.txt`, `python/vfi` and the two new profiles; the text says how to set it up.
  - Gate: implementation. Owner: Implementer (small).
  - Scope: `cmake/AfterEffectsResources.cmake:59` (add the two setup files), `packaging/windows/package.py:59-62` (`python/vfi`, the two profiles), `packaging/windows/Installer.cs:168-176,302` (runtime check for the new models, profile keys), `packaging/linux/runtime-files.sh:6`, `payload.sh:21` (copy the two profiles), `install.sh:102-120` (check gimm and bim like rife), `README.md:25-29`, `docs/INSTALL.md`.
  - Inputs: T2, T5. Order: after T5; independent of r2.
  - Actions: [ ] edit; [ ] read-only consistency check against the file lists; no installer, AppImage or release build.
  - Verification + owner: reviewer (read); build gate named missing.
  - Deliverable: commit.
  - DONE (limited): **IMPLEMENTED / UNVERIFIED**, named missing gate: Windows installer and Linux package builds, which belong to a release that bundles finished work.
  - FAIL/stop: a list entry cannot be derived from T2's actual layout.
  - Next gate: independent final review.

## Verification tasks

- [ ] **V1: Nuke on Dathomir (after T8, T9, T12, T14 built)**
  - Gate: verification. Owner: Tester, low-cost model, Block B-L inline.
  - Actions: [ ] Motion Align node Engine menu ends with GIMM-VFI, BiM-VFI; [ ] on shot 28 set Engine GIMM-VFI, Analyze, render frames 8-9 and 26-27 region at the in-between positions; screenshot the ball region for RIFE, GIMM-VFI and BiM-VFI; [ ] the Retime node Interpolator menu exists and Create RIFE Retimer from the GIMM analysis shows GIMM-VFI; [ ] Frame Repair node Engine menu lists the new entries; [ ] note the time per frame shown by the progress panel.
  - DONE: rows seen with screenshots; the user judges the ball images. FAIL/stop: a job is running when exit is needed (Block rule 5); Nuke unresponsive after 2 tries.

- [ ] **V2: After Effects on Kamino-3 (after T6, T7, T11, T13 built and installed by the orchestrator)**
  - Gate: verification. Owner: Tester, low-cost model, Block A inline.
  - Actions: [ ] Motion Align 2 Engine popup and the dock Engine box end with GIMM-VFI, BiM-VFI; [ ] Analyse on the shot 28 copy with GIMM-VFI, then BiM-VFI, then RIFE CUDA; screenshot Status; [ ] Create RIFE Retimer: Interpolator shows the analysed engine; switch it by hand and scrub two frames; [ ] Frame Repair Engine popup lists the new entries.
  - DONE: rows seen with screenshots. FAIL/stop: Block A rule 5.

- [ ] **V3: Memory and speed through the real path (after T5)**
  - Gate: verification. Owner: Reviewer-role observer reading logs (no UI).
  - Actions: [ ] during V1 and V2 runs, record `nvidia-smi` peak memory and the worker log time per frame for GIMM and BiM at 1920x1080; [ ] compare against the P2 table.
  - DONE: figures within the P2 budget (GIMM at most 16 GiB reserved at 1920x1088, BiM about 9 GiB) and the table is attached. FAIL/stop: a run spills or exceeds the card.

- [ ] **V4: Arbitrary phases (after T4, folded into V1)**
  - Gate: verification. Owner: Tester (V1's run). Actions: [ ] the Motion Align result for an in-between phase that is not 0.5 (e.g. a 2.5x slow-down) renders with GIMM-VFI and BiM-VFI. DONE: frames at phases other than 0.5 are produced. FAIL/stop: the worker rejects the timestep.

- [ ] **V5: RIFE regression (after T1/T3/T5)**
  - Gate: verification. Owner: Tester (V1/V2 runs). Actions: [ ] RIFE CUDA gives the same result as before on one frame pair (the pre-change output from the bake-off, `rife426_08.5.png`, is the reference for a visual match). DONE: matches by eye and `Whole`, FFmpeg unaffected. FAIL/stop: any change in RIFE output.

## Review gate (step 5)

Independent Reviewer, never an implementer or debugger of T1-T15. Reads the exact combined diff against the DONE/FAIL lines above. Focus on new glue only: the worker model branch and digests (T1), the client model plumbing and the retimer restart (T3), every numeric-value site of `Sampling`/`RifeBackend` (T4), the r2-overlap edits (T6, T9, T13, T14), the Retimer parameter order (T7). Up to 3 rounds; findings fixed in scope without asking (user directive), out-of-scope findings dropped.

## Open unknowns (stay open until the named task answers them)

1. **O1** user ruling on the time box for `setup.py vfi` (see Decisions).
2. **BiM weights download** (P1): the only source named by the authors is a Google Drive file; whether `urllib` can fetch it with a sha check is unproven. A HF mirror `SKitsu/bim_vfi` exists with a 27.5 MB `bim_vfi.safetensors` (sha `9860d59e...`) but its relation to the 82.7 MB checkpoint is unproven and it is not used.
3. **cupy under CPython 3.12.9 and on Linux** with pip-only CUDA pieces (both models need it; the bake-off proved only Windows and 3.11.9). T2 answers it.
4. **Highest GIMM motion-estimation size that fits** and whether exact optimisations get it to 1.0 (P2). Output is full size either way.
5. **4K behaviour**: P2 records GIMM and BiM at 3840x2160; if BiM exceeds the card there, the profile's `max_padded_grid` and a named out-of-memory error apply (no silent fallback, no cap on the frame in the code). Whether the user wants more than that is the user's call after seeing the numbers.
6. **BiM at t other than 0.5** is expected to work (`time_step` goes into the level function) but is proven only by P2's t=0.25/0.75 frames.
7. **Second venv on disk** (a few GB more than RIFE alone): accepted by the recommendation in D1.
8. **Profile approval** (T5): the user approves the measured numbers before `approved: true`.
9. **Frame Repair scope** (T10-T12) is included because the engine choice is exposed there; it can be dropped as one unit without affecting the rest.
10. **Old saved AE projects** with the 8-parameter Retimer need the effect re-applied after T7 (same accepted cost as r2; no migration, per the user's rule).
