# Plan r2: GIMM-VFI and BiM-VFI as extra retime/interpolation engines next to RIFE (AE + Nuke)

**USER APPROVED: 2026-12-17, user: "approved" — plan r2 as of this commit's parent 647eb2d plus the two answers below (question 1: yes; question 2: Frame Repair Retimer starts on the selected Frame Repair engine).** Planner output, revision r2, 2026-12-17. Repo `/home/npittas/.t3/projects/shiftloom-motion-align` (main). Not pushed. r2 applies the ONE allowed independent review (`docs/notes/vfi-engines-plan-r1-review.md`, commit `4f377f2`) with a disposition per finding (table below). No further review round exists; r2 goes to the user. USER APPROVED is recorded only from the user's explicit approval of this revision. **4K handling added 2026-12-17 on user approval ("yes, run the 4K measurement and add it to the plan").**

## User decisions applied

- **2026-12-17, no user gate for profile values (user's words: "measuring speeds are not required for the build. i need them for reference").** The user approval gate G2 ("USER APPROVED: profile values") is removed. T5 writes the measured profile values and sets `approved: true` itself, without waiting for a user approval. The measured speed and memory figures go into the report for the user's reference only. Engines stay "not set up" only until T5's records exist, not until a user approves them.
- **2026-12-17, GIMM-VFI motion size (user's words: "use half-size motion for gimm").** GIMM-VFI always estimates motion at half size (`ds_factor`/downscale 0.5, fp32, the bake-off setting) and outputs frames at the full source size. Measured on the RTX 4090 at 1080p: 5.1 GiB peak, 0.75 s per frame, ball kept at 8.5 and 26.5; full-size fp16 with slicing lost the ball and needed 17.3 GiB at 4.8 s per frame, and those frames are rejected. Applied: slicing edits and fp16 removed from scope; old questions 2 (reduced-size ladder) and 3 and gate G1 removed; P2b trimmed; speed/memory numbers and the 45-to-89 frame estimate (0.75 s per frame, about 33 s) updated; R2-DONE marked met (RIFE-keys review fixes committed, `5949688`, pushed). Open questions are now 1 and 2 (old 1 and 4). Dispositions table unchanged (it records r1 review findings as written then).
- **2026-12-17, 4K handling (user's words: "yes, run the 4K measurement and add it to the plan"; rule: no size limits).** Measured (P2c, P2c-2, commit `49941ed`): GIMM-VFI keeps its motion step at the 1080p-half picture size (about 960x540) at any shot size, so 4K runs at `ds_factor` 0.25 (5.52 GiB allocated, 8.88 reserved, about 0.8 s per frame; ds 0.5 at 4K runs out of memory in FlowFormer). BiM-VFI at 4K does not fit untiled (out of memory under the 0.896 cap; uncapped it spills to system memory at 22 s per frame), so it builds the final frame in overlapping pieces: 18.07 GiB allocated, 20.78 reserved, 1.16 s per frame, picture within 1 of 255 of untiled. Applied: D5 extended, new D5b, user-facing bullets, P1, P2b, T1, T2, T5, V3, open unknowns 4 and 6. Above 4K: no cap and no new design; not measured.

Evidence read for r1 and r2: `docs/notes/rife-ball-research.md`; `framerepair/rife_worker.py`, `Rife.cpp/.h`, `Retime.h`, `runtime/rife_setup.py`, `runtime/setup.py`, `engine/perf/*`; the bake-off folder on Kamino-3 `D:\ShiftloomBuild\vfi-bakeoff\`; the HF API for `GSean/GIMM-VFI`; the review above; and the **full-resolution GIMM measurement already run on Kamino-3** (`/tmp/claude-1000/-home-npittas--t3-projects-shiftloom/812625b7-55d2-4223-8b7e-83e266f9eb3b/scratchpad/gimm/report.md`, result JSONs, `changes-C.diff`, frames in `.../gimm/frames/`; remote copies in `D:\ShiftloomBuild\vfi-bakeoff\fullres\`). Every line number below was re-read at repo HEAD `4f377f2` (code is identical to `9de0c09`; r1's r2-RIFE-keys plan is fully committed). Everything marked **(unverified)** was not proven by something I read.

## What the user will see (plain words)

- **Engine menus get two new choices, "GIMM-VFI" and "BiM-VFI", added at the end of each list.** Existing entries and saved choices keep their meaning. You pick the engine per shot, as now.
  - After Effects, Motion Align 2: Effect Controls "Engine" and the dock's Motion Align Engine box: `Automatic | RIFE CPU | RIFE CUDA | Whole Frames | FFmpeg | GIMM-VFI | BiM-VFI`. "Automatic" never picks GIMM or BiM.
  - After Effects, Frame Repair: effect "Engine" and the dock's Frame Repair Engine box: `FFmpeg | RIFE CPU | RIFE CUDA | GIMM-VFI | BiM-VFI`.
  - After Effects, "Shiftloom RIFE Retimer" effect: a new last control "Interpolator: RIFE | GIMM-VFI | BiM-VFI". A Retimer made from a Motion Align analysis starts on the engine that analysis used (read from the saved analysis, so changing the Engine menu afterwards without re-analysing does not change it). A Retimer made from Frame Repair markers starts on the Frame Repair engine the user selected (question 2, answered): GIMM-VFI gives GIMM-VFI, BiM-VFI gives BiM-VFI, RIFE CPU and RIFE CUDA give RIFE, FFmpeg gives RIFE (the Retimer has no FFmpeg interpolator).
  - Nuke: Motion Align node Engine `RIFE CUDA | FFmpeg | Warp / blend | GIMM-VFI | BiM-VFI`; Frame Repair node Engine `FFmpeg | RIFE CPU | RIFE CUDA | GIMM-VFI | BiM-VFI`; the Shiftloom Retime node gets an "Interpolator" menu. The Nuke dock shows the same lists because it reads the node's own menus. The dock's strip colours and the status text show "GIMM-VFI" / "BiM-VFI" instead of calling every sampled frame "RIFE".
- **Setup:** one more explicit step, `python -I runtime/setup.py vfi`, next to `face` and `rife`. It downloads a second private Python environment (PyTorch + the CUDA helper library cupy, several GB, like RIFE's) and about 270 MB of model files, once, never at load or render time. Both models share it. Until it is done and a measured profile exists for the model (T5 sets `approved: true` from the measured values; no user gate), choosing GIMM-VFI or BiM-VFI gives a named error ("GIMM-VFI is not set up ...") and nothing else changes. RIFE is untouched: its worker file and its approved profiles stay byte-for-byte as they are.
- **Frame size: no cap.** GIMM-VFI estimates motion at the 1080p-half picture size whatever the shot size (half size at 1080p, a quarter at 4K; your decisions, 2026-12-17) and returns frames at the full source size. BiM-VFI builds the final 4K frame in four overlapping pieces because it does not fit in one; the picture is the same within 1 of 255 and no seam shows. Above 4K nothing is capped and nothing new is built; it is not measured. No frame is rejected by size. The 128 MiB message limit that today stops float frames above about 2.5K does not apply to the new engines (it is raised for them, task T3b).
- **Speed on the RTX 4090 at 1920x1080 (measured, per in-between frame):** RIFE about 0.02 s; BiM-VFI about 0.29 s; **GIMM-VFI (half-size motion) about 0.75 s**. A 45-frame clip stretched to 89 frames (44 new frames): RIFE about 2 s, BiM about 13 s, **GIMM about 33 s** (44 x 0.75 s). In After Effects the Retimer renders each frame this way, so GIMM-VFI is a "pick for the hard shots" engine, not a playback engine.
- **Speed at 3840x2160 (measured, per in-between frame, 4K scaled from the shot 28 frames):** GIMM-VFI about 0.8 s; BiM-VFI about 1.16 s (four pieces). Without the pieces BiM at 4K does not fit (22 s per frame by spilling into system memory, which is rejected).
- **Graphics memory GIMM-VFI needs at 1920x1080:** about 5.1 GiB in use at its peak (measured, fp32); the card has 24 GB. **At 3840x2160:** GIMM-VFI about 5.5 GiB in use (8.9 GiB reserved); BiM-VFI about 18.1 GiB in use (20.8 GiB reserved), which leaves a thin margin on the 24 GB card. If a frame still runs out of graphics memory the engine gives the named out-of-memory error (exit code 3), as everywhere in this plan; there is no retry ladder.
- **What it fixes:** on the fast ball (8.5, 26.5) RIFE draws no ball; GIMM-VFI with half-size motion kept the ball at both frames (judged by you), BiM-VFI shows it soft with a ghost. Full-size-motion GIMM (fp16 with slicing) lost the ball and is rejected.

### Why GIMM-VFI estimates motion at half size (measured, decided)

GIMM-VFI-F first estimates motion in both directions with FlowFormer, which compares every position of frame A with every position of frame B; that cost grows with the square of the pixel count. At full size the first convolution of FlowFormer's cost-volume encoder asks for 15.88 GiB at once and runs out in fp32 and in plain fp16; only fp16 plus slicing fit (17.3 GiB, 4.8 s per frame) and its frames lost the fast ball. Motion at half size (ds_factor 0.5, fp32) needs 5.1 GiB, takes 0.75 s per frame, writes the output at full size and kept the ball at 8.5 and 26.5. You chose it; the full-size frames are rejected and the slicing edits are not part of this plan.

## Decisions this plan makes

- **D1 (finding 10 adopted) A thin sibling worker, `rife_worker.py` stays byte-identical.** New `framerepair/vfi_worker.py` (about 60 lines): under `python -I` the script's own folder is **not** on `sys.path`, so it first adds its own directory, imports the unmodified `rife_worker`, checks that file's sha256 against a constant embedded in `vfi_worker.py` (refuses with a named error on mismatch, so the qualified-profile guarantee still covers the code that runs), then replaces three module globals of `rife_worker` and runs its `main()`: `load_runtime` (loads GIMM or BiM from `python/vfi`), `run_model` (own padding: GIMM pads to 32 via the repo's `InputPadder`, BiM pads internally; no 64 replicate pad) and `MAX_PAYLOAD` (raised, T3b). `rife_worker.py` reads those names as module globals (`:176`, `:383`, `:397`, and `interpolate`/`interpolate_f` call `run_model` at `:330`, `:356`), so no byte of `rife_worker.py` changes, **RIFE's `cuda.json`/`cpu.json` pin `worker_sha256` of that file and stay valid: no RIFE profile re-issue and no user gate for it.** GIMM/BiM profiles pin `vfi_worker.py`'s sha. The ready event keeps protocol `shiftloom-rife-1` and gains `"model"`. The host picks the script as `config.workerScript.parent_path() / "vfi_worker.py"` for the new models. One runtime per family: `python/rife` untouched; new `python/vfi` (one venv, `source/gimm`, `source/bim`, weights).
- **D2 Engine = new enum values appended after the old ones.** `Sampling::Gimm = 4`, `Sampling::Bim = 5` (`engine/perf/Timing.h:18`), `RifeBackend::Gimm`, `Bim` (`Sampling.h:15-19`). Popup values are appended so saved choices keep their meaning. For the Rust engines the new values map to the existing "RIFE CUDA" value exactly as `Ffmpeg` already maps to `RifeCuda` at `Follow.cpp:222`; Frame Repair maps to 2 at `Analysis.cpp:248` (`bridge/src/repair.rs:256-262` accepts 0/1/2 only). **No Rust change.**
- **D3 Slot cache separates models for free.** `Sampling.cpp:47-66` hashes worker identity (`sourceTreeSha256`, `flownetSha256`, ...) into every slot key; the per-model digests must differ (T1).
- **D4 Profiles.** New `rife-profiles/gimm-cuda.json`, `bim-cuda.json`, same 16-field schema (`Rife.cpp:322-366`), CUDA only. RIFE records are not touched.
- **D5 GIMM motion size (user decision, measured).** Fixed half-size motion: `ds_factor` (downscale) 0.5, fp32, no autocast; the frame is read, synthesised and returned at full source size. Measured at 1920x1080 on the RTX 4090: 5.1 GiB peak, 0.75 s per frame. No FlowFormer slicing, no fp16, no `BidirCorrBlock` slicing, no memory patch (the scratch copy `D:\ShiftloomBuild\vfi-bakeoff\fullres` is not used). The GIMM source patches are the three compatibility edits plus the one-line `pretrained=False` edit of D9. No cap on frame size anywhere.
  - **4K extension (user decision 2026-12-17, measured P2c).** The motion step stays at the 1080p-half size at every shot size. Exact rule, computed per request by the worker from the frame it receives: `ds_factor = min(0.5, 960 / max(width, height))`, using the longer side so portrait frames behave the same. Results: 0.5 at 1920 and below (including every size up to 1920 on the long side, so 1080p is unchanged), 0.25 at 3840, 0.375 at 2560. Only 0.5 (1080p) and 0.25 (4K) are measured; values between and above them follow the same rule (the motion step stays about 960 px on its long side) and are not measured. Rounding and padding: the worker passes the float `ds_factor` to GIMM's own downscale path and pads the full-size frame the way GIMM does (to a multiple of 32, as measured: 3840x2160 became 3840x2176); P1's padding item must state the exact padded size of the downsampled flow input for a non-0.5 `ds_factor` and any rounding the repo does, and T1 uses exactly that, with no invented rounding. Peak at 4K: 5.52 GiB allocated, 8.88 reserved, about 0.8 s per frame, full 4K output. Frames above 4K: no new cap and no new design; if a frame still runs out of graphics memory the named out-of-memory error applies.
- **D5b BiM final-level synthesis runs tiled (user decision 2026-12-17, measured P2c-2).** Measured reference implementation: `docs/notes/vfi-bim-tiled-synthesis.diff` (edits `modules/components/bim_vfi/sn.py` and `bim_vfi.py` only; the originals are untouched elsewhere). Scheme as measured: only the convolution stack of the synthesis network at the final (full-size) pyramid level runs per tile; the three `grid_sample` warps stay full frame; each tile is fed the matching crops of the already-warped inputs; tile cuts at multiples of 8 on BiM's padded frame; 128 px overlap, 36 px guard, linear blend ramp centred on each cut. Flow estimation, features and the two coarser levels are not changed. **When tiling is used (simplest rule consistent with the evidence):** tiles per side `n = ceil(sqrt(padded_pixels / (1920 x 1152)))`, where 1920 x 1152 is the padded 1080p frame; `n = 1` means the original untiled path (`tile_cfg` None). So 1080p and smaller run untiled exactly as measured (0.29 s per frame, 8.9 GiB reserved), 4K (padded 3840x2176) runs 2x2. Why not always tiled: the 1080p untiled numbers are the measured, user-judged profile and a tiled warm 1080p frame was not timed. Result at 4K: 18.07 GiB allocated, 20.78 reserved under the 0.896 cap, 1.16 s per frame, max difference to untiled 1 of 255 at 1080p and at 4K, no visible seam. The margin is thin: the 18.07 GiB peak is now in an earlier, untouched stage (flow estimation), so BiM at 4K sits close to the card's limit. Above 4K (n of 3 or more): the rule is the same, it is not measured, no cap and no new design; the earlier stage will probably run out of graphics memory first, which gives the named out-of-memory error.
- **D9 P1 findings folded in (2026-12-17, pins `1a5a2e3`).** (1) **Twins ImageNet weights: option B, one-line source patch.** GIMM's construction makes timm download `twins_svt_large` ImageNet weights (397,143,855 B) which `flowformer_sintel.pth` then overwrites completely (strict load of all 74 `context_encoder.svt` tensors), so the download is pure waste. Patch `flowformer/core/FlowFormer/encoders.py:10`: old text `timm.create_model("twins_svt_large", pretrained=pretrained)`, new text `timm.create_model("twins_svt_large", pretrained=False)` (pins section 5.1). Reason: simplest (no 397 MB file, no extra sha pin, no `TORCH_HOME` handling, nothing written outside the runtime), identical loaded weights, rendering stays offline. Option A (staging the file) is rejected. GIMM therefore carries four exact-text patches (three compatibility edits plus this one); BiM carries the tiled-synthesis patch (D5b); the old "only three patches" wording no longer applies. (2) **FlowFormer checkpoint path is relative to the working directory** (`pretrained_ckpt/flowformer_sintel.pth`, pins 5.2; no parameter to pass an absolute path): the worker changes its working directory to the staged GIMM root `<runtime>/source/gimm` (where `pretrained_ckpt/flowformer_sintel.pth` is staged) before `create_model`. (3) **VFI lock** is pins section 6.2 text verbatim: numpy 2.4.6 (CuPy 14.2.0 needs numpy>=2; RIFE's 1.26.4 stays in the RIFE venv), yacs 0.1.8, `antlr4-python3-runtime` and `fastrlock` are not in the closure. (4) Wheels not yet executed on CPython 3.12.9 (all Windows bake-off lines ran on 3.11.9; all Linux CuPy lines) are proven by T2's runs (pins 6.4), unchanged FAIL/stop.
- **D6 Live Retimers.** `RifeSession::retimeFrame/warmRetime/retimePreview/stopRetime` (`Rife.cpp:1029-1095`) get a model argument; the single warm session is shut down (`shutdownChecked`, errors caught as at `:992-994`) and reopened when the model changes; startup warm-up keeps warming RIFE only.
- **D7 No background watchers (finding 8).** VRAM and time are logged by the worker itself to stderr (`torch.cuda.max_memory_reserved`, `torch.cuda.mem_get_info`, ms per request); the host already drains worker stderr into a 40-line log (`Rife.cpp:638-652`); verification reads the logs afterwards.
- **D8 Build/install scripts get the Retimer (finding 7).** `scripts/windows/build-ae.ps1:19` lacks `ShiftloomRetimeAE`; `install-ae.ps1:18` installs only three `.aex` and `bridge.jsx` and never `ShiftloomRetimeAE.aex`, `panel.js`, `rife_worker.py` or the new `vfi_worker.py`. Task T0 adds these as a planned, reviewed change (it is not a workaround for a failed build, so build rule 4 is respected).
- **D9 Frame-size policy (user rule: no size limits).** No code path rejects a frame by size. Message bounds are raised for the new engines (T3b). GIMM's and BiM's profile `max_padded_grid` is set from P2b and P2c so it does not act as a cap (it must admit 3840x2176 for both); if a frame runs out of graphics memory the worker raises the named out-of-memory error (exit code 3, no silent CPU fallback), with no reduced-size retry.

## Questions for the user

1. **ANSWERED YES (user, 2026-12-17: "yes to setup download").** `python -I runtime/setup.py vfi` downloads several GB. Each run (Kamino-3 and Dathomir, directly into the real runtime, once) is a build-class run: one at a time per machine, process check first, 15-minute ceiling, foreground checks of at most 15 s. T2 is unblocked.
2. **ANSWERED (user, 2026-12-17: "start on any repair engine i pick").** A Retimer made from Frame Repair markers (AE and Nuke) starts on the Frame Repair engine the user selected. Mapping to the Retimer Interpolator (RIFE | GIMM-VFI | BiM-VFI): GIMM-VFI to GIMM-VFI, BiM-VFI to BiM-VFI, RIFE CPU and RIFE CUDA to RIFE, FFmpeg to RIFE (the Retimer has no FFmpeg interpolator).

(Frame Repair scope T10-T12 stays in because the engine choice exists there; it can be dropped as one unit. Say so if you want it out.)

## Review dispositions (single review `vfi-engines-plan-r1-review.md`)

| # | Disposition | Reason | Applied in |
|---|---|---|---|
| 1 | **Accepted** | Verified at HEAD: `MotionAlign2AE.cpp:2523` refuses `sampling > kSamplingFfmpeg`; also `:1003`, `:2469`, `:2525`, `:2546`, factory `:2646`, stage/restage `:2991-3020`. (Line numbers re-read at `4f377f2`; they differ by one from the review's.) | Scope table, T6 |
| 2 | **Accepted** | Verified: `FollowNuke.cpp:507-508,650-652,734` parse the tags; `MotionAlignNuke.cpp` is compiled into the native plugin (`:1428` text), `MotionAlignNuke.h:282` `ViewRecord{sampled, ffmpeg}`, `Plugin.cpp:475` rows label, `native.py:583` colour tuple. The "legacy OFX" note was wrong for this file. | Scope table, T9 (split into T9a/T9b), out-of-scope note |
| 3 | **Accepted** | `native.py` fills the engine combo from `node["engine"].values()` (`:204,242,302`), so the native dock needs no edit; `panel.py:105` is the retired OFX dock. | T12 (panel.py dropped), overlap table |
| 4 | **Accepted** | `ExportRetime.inl:9` already holds the parsed manifest; the engine is read from `manifest.snapshot.settings["sampling"]` (written at `MotionAlign2AE.cpp:933`), set in the reuse branch (`:72-82`) and the create branch (`:83-89`); no signature change, no caller edits. Nuke equivalent reads the analysed engine from the node's saved record. | T13, T14 |
| 5 | **Accepted, with the opposite scope choice to option (a)** | The review offered "stay at 2K". The user's rule is no size limits, so option (b): raise the bound for GIMM/BiM in `vfi_worker.py` (module global), `Rife.cpp` (`kMaxPayload` `:41,594,820-825`, per model) and `Sampling.cpp` (`kMaxMessage` `:13,159-160,224-225`, per backend). The header is a u32, so 4K (199 MB) and 8K float32 (796 MB) fit; RIFE's own 128 MiB bound is not touched (RIFE worker must stay byte-identical). Noted as an existing RIFE limitation outside this plan. | D9, T3b, T4, open unknown 5 |
| 6 | **Accepted** | Verified: `Installer.cs:295`, `payload.sh:18,24`, `install.sh:92` list only `rife` and `motion-align-face`. Plus the new `vfi_worker.py` staging sites (finding 10). | T15 |
| 7 | **Accepted** | Verified: `build-ae.ps1:19` and `install-ae.ps1:18` miss `ShiftloomRetimeAE` (defined `AfterEffectsFrameRepair.cmake:77,88`), `panel.js`, worker scripts. New bounded task T0 rather than an implementer editing scripts on the fly. | D8, T0, T7, V2 |
| 8 | **Accepted** | V1-V5 rewritten with all gate fields; V3 reads worker-written logs (no watcher); order fixed (T6 before T11); user gates G1 (GIMM setting) and G2 (profile values) added to the execution steps. | Execution steps, V tasks |
| 9 | **Accepted** | BiM at t=0.25 and 0.75 (1080p) added to P2b. | P2b |
| 10 | **Accepted** | Checked: `rife_worker.py` reads `load_runtime`, `run_model`, `MAX_PAYLOAD` as module globals, has no import-time side effects beyond env and stdout redirection, and runs `main()` only under `__main__`. Two additions the review missed: under `-I` the script folder is not on `sys.path` (explicit insert), and the wrapper embeds the sha of `rife_worker.py` so the qualified-profile check still covers the code that runs. RIFE re-issue (r1 T5) and its user gate are dropped. | D1, T1, T5 |
| 11 | **Accepted in part** | (a) Chunking both PatchEmbed and attention: done and measured (config C). (b) Memory-fraction caveat: accepted, P2b/T1 log `mem_get_info` and reserved/allocated in the process; cap used was 21.5 GiB, not 16. (c) CuPy warm compile: accepted, T1 warms one small frame inside `load_runtime`'s open deadline (first-run warm-up measured 5.58 s vs 4.77 s). (d) `ds 0.75` padding: accepted as a P1 item, needed only for question 2 option A. **Rejected:** r1's 16 GiB budget; it was below what is physically needed (17.3 GiB), the measured value replaces it. | P1, P2b, T1 |
| 12 | **Accepted** | T2 stages directly into the real runtime path (`python/vfi` does not exist yet; `python/rife` untouched); the "second run refuses" check runs against the same path. P1 verifies wheels for CPython 3.12.9 (win_amd64, manylinux x86_64) and lists the complete `--no-deps` closure. | P1, T2 |
| 13 | **Accepted** | `RifeBinding.cpp:116` backend arg, `Retime.cpp` knob id `"interpolator"` + flags (`EARLY_STORE`, not `NO_RERENDER`), user-facing "RIFE" strings, `Analysis.cpp:145` copy of the const options before setting the model, `FrameRepairAE.cpp:2360` `num_choices = 3` -> 5. | T3, T4, T8, T10, T11 |
| 14 | **Accepted** | Frame Repair Retimer scope decided (question 4, default RIFE); line numbers refreshed; Block B-L rule 5 completed; Dathomir process check widened to the names `scripts/build-nuke-linux.sh:22` checks; `docs/INSTALL-AE-2026.md` added to T15. | Rules, tester blocks, T15 |
| r1 O1 | Kept, now question 1 | The one-time setup download is build-class (15-minute ceiling). | Questions |

## Where RIFE is selectable or used today (file:line, re-read at `4f377f2`)

| Area | Place |
|---|---|
| Worker, runtime, client | `framerepair/rife_worker.py:218-290` `load_runtime`, `:293-309` `run_model`, `:312,334` `interpolate/interpolate_f`, `:362-428` `main`, `:67,176,383` `MAX_PAYLOAD`; `framerepair/Rife.h`, `Rife.cpp:41` `kMaxPayload`, `:322-366` profile parse, `:701` `loadRifeProfile`, `:713-795` `verifyReady` (script sha `:780-791`), `:812-830` request/reply/grid checks, `:1029-1095` retime API, `:1100-1156` `openExclusive` (runtime `python/rife` `:1105`, spawn `:1139-1140`); `framerepair/Retime.h`; `runtime/rife_setup.py`, `runtime/setup.py:665,685` |
| Host binding | `engine/perf/Timing.h:18`; `Sampling.h:15-19,45,76`; `RifeBinding.cpp:59,116`; `Analysis.cpp:374,379,448`; `Reuse.cpp:103,116`; `Follow.cpp:222`; `Dispatch.cpp:1732,1787`; `Sampling.cpp:13,47-66,159,224` |
| AE Motion Align 2 | `after_effects_ma2/MotionAlign2AE.h:63` `SamplingValue`; `MotionAlign2AE.cpp:590` popup (inside `paramsSetup`), `:1003` `engineOnly`, `:2469` `direct`, `:2523` refusal, `:2525` `sampleFast`, `:2546-2550` perf mapping, `:2646` factory (`tools + "\\rife_worker.py"`), `:2991-3021` stage/restage, `:933` manifest `sampling` |
| AE dock (CEP) | `after_effects/cep/panel.js:34-35` engine lists; `host/bridge.jsx` (not edited) |
| AE Frame Repair | `after_effects_fr/FrameRepairAE.h:27,39-41`; `FrameRepairAE.cpp:1639-1672`, `:1731-1735`, `:2360` `num_choices = 3`, `:2363` names |
| AE Retimer | `after_effects_fr/RetimeAE.inl:5-39` params (ids 1-7, `num_params = 8` at `:39`), `:42-60`, `:118-135`, `:178-181`; module target `ShiftloomRetimeAE` (`AfterEffectsFrameRepair.cmake:77,88`); `ExportRetime.inl:58-92` |
| Frame Repair core | `framerepair/FrameRepair.h:23,74,107`; `Generate.cpp:56-60`; `Analysis.cpp:140-147,193,248`; `bridge/src/repair.rs:256-262` |
| Nuke Motion Align | `nuke/Plugin.cpp:389-393` Engine enum, `:632,656,664` mapping, `:475` rows label, `:1505,1634`; `nuke/FollowNuke.cpp:467,507-508,536,618,650-652,734`; `nuke/MotionAlignNuke.h:282` `ViewRecord`; `nuke/MotionAlignNuke.cpp:1428` |
| Nuke Frame Repair / Retime | `nuke/FrameRepairNuke.cpp:129-145,412-415,460-461`; `nuke/RepairResults.cpp:89,107-109`; `nuke/Retime.cpp:44,50-76,173` |
| Nuke dock | `nuke/Shiftloom/native.py:204,242,302` (engine combo from the node's own menu), `:76-118` `place_retimer`, `:305` Create button, `:384-413` Frame Repair retimer, `:583` strip colours |
| Packaging | `cmake/AfterEffectsResources.cmake:59,81-82`, `AfterEffectsFrameRepair.cmake:105`, `AfterEffectsMotionAlign2.cmake:94`, `Nuke.cmake:68`, `packaging/windows/package.py:43,59-62`, `Installer.cs:148,168-176,295,302`, `packaging/linux/payload.sh:10,16,18,21,24`, `runtime-files.sh:6`, `install.sh:19,92,102-120`, `README.md:25-29`, `docs/INSTALL.md`, `docs/INSTALL-AE-2026.md:30-36` |

Out of scope on purpose: the retired OpenFX dock `nuke/Shiftloom/panel.py` (and its `METHODS`/Frame Repair lists); CPU backends for GIMM/BiM; VFIMamba; changing RIFE itself (including RIFE's own 128 MiB float-frame bound).

## File overlap with the committed r2 RIFE-keys plan and ordering

The r2 RIFE-keys plan is committed on main (`1d8c277..9de0c09`); its final-review fixes are committed (`5949688`, pushed), so gate **R2-DONE is met** (user-reported, 2026-12-17). Tasks marked "after R2-DONE" (T6, T9a, T9b, T13, T14) are no longer held by it; they stay in the order given in their own Inputs lines, serial among themselves and with the rest. Their overlap files, which the r2 fixes may have changed, are re-read at start of each task. Overlap files: `after_effects_ma2/MotionAlign2AE.h/.cpp`, `ExportRetime.inl`, `PanelAction.inl` (read only), `nuke/Plugin.cpp`, `nuke/Shiftloom/native.py`. `after_effects/cep/panel.js` is edited by T6 and T11: T11 after T6, never concurrent.

## Rules that go into every brief (verbatim intent)

Shiftloom binding rules (AGENTS.md) apply. Roles (orchestrator never codes or reviews). **One build at a time per machine** with the process check first: this host `pgrep -a 'cargo|rustc|zig|cmake|make|ninja|cc1plus|build-appimage|build-motion-align'`; Kamino-3 PowerShell `Get-Process cmake,msbuild,cl,link,ninja,PiPLtool -ErrorAction SilentlyContinue`; and confirm no agent builds or measures. No release or full build, no installer or AppImage build for this feature. 15-minute ceiling for builds and the one-time `setup.py vfi` (question 1 answered yes, 2026-12-17). Never change build flags or scripts to get past a failure (T0 is the planned, reviewed exception that adds a missing target); stop and report the exact error. No background watchers or monitors; every non-build command at most 1 minute; waits at most 15 s. No tests, fixtures or probes beyond P2b. No edge-case handling beyond the task text. No licence work. No size caps. Minimal surface (reuse the RIFE worker shape through the wrapper, `RifeSession`, profiles, the slot cache). Search only inside the repo and `D:\ShiftloomBuild` on Kamino-3. Never touch `D:\ShiftloomBuild\vfi-bakeoff` originals (`fullres\` is the working copy). No deletions without the user-approved path list. **DO NOT `git push`**; commit only own paths with `GIT_EDITOR=true git commit -m "..." -- <paths>`; a conflicting or unclear instruction means stop and report. Writers work in this checkout on disjoint files, no worktrees. Build commands: Nuke (Dathomir): `scripts/build-nuke-linux.sh` (incremental). AE (Kamino-3): `scripts\windows\build-ae.ps1` incremental (after T0 it also builds `ShiftloomRetimeAE`). Kamino-3: `ssh nick@kamino-3` (PowerShell); write `.ps1` files locally, `scp` to `D:/ShiftloomBuild/`, run with `powershell -NoProfile -ExecutionPolicy Bypass -File`; never inline-quote.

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

0. [solution review, done] The one independent review is applied in this revision. USER APPROVED recorded 2026-12-17 ("approved"; question 1 yes, question 2 answered, see Questions). Steps below may start.
1. [debug/prerequisite] P1 (read-only research) and P2b (the remaining bounded GPU measurement on Kamino-3). May run side by side (P1 reads, P2b uses the GPU).
2. [implementation, serial, disjoint from r2] T0 build/install scripts, T1 worker wrapper, T2 setup, T3a client model plumbing, T3b message bounds, T4 `engine/perf` binding, T5 profiles (data), T7 AE Retimer parameter, T8 Nuke Retime knob, T10 Frame Repair core, T12 Nuke Frame Repair, T15 packaging.
3. [user gate G2, removed by user decision 2026-12-17: "measuring speeds are not required for the build. i need them for reference"] No user approval. T5 writes the measured profile values and sets `approved: true` from them.
4. [implementation, R2-DONE met] T6 AE Motion Align 2 menus, then T11 AE Frame Repair (after T6, shares `panel.js`), T9a Nuke Motion Align record/status plumbing, T9b Nuke Motion Align Engine list, T13 AE Retimer starts from the analysed engine, T14 Nuke Retimer starts from the analysed engine.
5. [independent final review] A Reviewer who implemented or debugged none of these tasks reviews the exact combined diff against the DONE/FAIL lines, new glue only (the model libraries are proven by the bake-off). At most 3 rounds; after round 3 remaining findings are fixed once, built, and reported as open.
6. [verification] V1-V5 on the post-review builds. If code changes after a verification step, the affected V is re-run.
7. [integration] The orchestrator records status only. Feature DONE needs every task DONE, P1/P2b answered, V1-V5 passed with screenshots, review approved, no FAIL/BLOCKED/INCOMPLETE item. A passing build alone is not DONE. T15 stays **IMPLEMENTED / UNVERIFIED** (missing gate: installer and AppImage builds) until the next release that bundles finished work; no release build is started for this feature.

## Bounded prerequisite tasks

- [x] **P1: Pin the sources, weights, patches, wheel closure and padding rules for GIMM-VFI and BiM-VFI (research)** *(DONE, committed `1a5a2e3`, `docs/notes/vfi-engines-pins.md`. BiM weights download proven with a sha match, so BiM is not blocked. Open points folded in by D9: twins weights, FlowFormer relative path, VFI lock text, unproven wheels.)*
  - Purpose/expected behaviour: one document from which T2 stages both models reproducibly with no discovery left.
  - Gate: debug/prerequisite. Owner: Researcher (read-only).
  - Scope: repo; `D:\ShiftloomBuild\vfi-bakeoff\{repos,scripts,venv-main,report.md,fullres}` (read-only); `https://github.com/GSeanCDAT/GIMM-VFI`, `https://github.com/KAIST-VICLab/BiM-VFI`, `https://huggingface.co/GSean/GIMM-VFI`, the BiM README Google Drive link, PyPI JSON metadata. No installs, no runs.
  - Inputs: facts already read: GIMM-VFI commit `dbc56449994a3c2e045d46fd46bed570239913f8`, HF `GSean/GIMM-VFI` rev `ab7735cdcfbd2e03c1bf2819380a25e8a4f321d1`, `gimmvfi_f_arb_lpips.pt` 122,823,503 B sha `f2d52a1424d857a921e56fb82d9312ec27d58bbcbd58a7c3534593b9e6157858`, `flowformer_sintel.pth` 65,066,969 B sha `a7ae0cf958312bea17a0b01fe95b34a4fe3ff0c937d0dee3afeec872bd506ac8`, config `configs/gimmvfi/gimmvfi_f_arb.yaml`; BiM-VFI commit `df79cbcad4214d48911040def459174d0a4c9791`, `bim_vfi.pth` 82,749,822 B sha `510cbcb07a7f8fcb17b4da241bbee2a6e20a8eb9bb423cf4df4815b7cd6d1cc0` (Google Drive id `18Wre7XyRtu_wtFRzcsit6oNfHiFRt9vC`), `pyr_level=3, feat_channels=32`; bake-off venv: CPython 3.11.9, torch 2.11.0+cu128, torchvision 0.26.0+cu128, numpy 2.4.6, cupy_cuda12x 14.2.0, cuda_toolkit 12.9.2.0, nvidia_cuda_nvrtc_cu12 12.9.86, einops 0.8.2, omegaconf 2.4.0, easydict 1.15, timm 0.4.12, yacs 0.1.6, loguru 0.8.0, scipy 1.17.1. The bake-off's GIMM compatibility patches: `configs.py` and `modules/module_config.py` dataclass `field(default_factory=...)`, and `modules/softsplat.py` `cuda_launch` via `cupy.RawModule(code=..., options=())`. BiM needed none for compatibility; it now needs the tiled-synthesis patch (D5b, exact diff `docs/notes/vfi-bim-tiled-synthesis.diff`, two files). GIMM runs fp32 with `ds_factor = min(0.5, 960 / max(width, height))` (D5, user decisions); no GIMM memory/slicing patch exists in this plan.
  - Actions: [ ] exact old-text/new-text table for the three GIMM compatibility files (from the Kamino-3 `git diff`, read-only) and for BiM's `sn.py` and `bim_vfi.py` (from `docs/notes/vfi-bim-tiled-synthesis.diff`; the diff's paths are measurement-copy paths, the table must use repo-relative paths); [ ] minimal source file set per model (GIMM: `src/models/**`, `src/utils/**` incl. `lpips/alex.pth`, config; BiM: `modules/components/bim_vfi/*.py`, `utils/padder.py`) and how BiM's `from ..components import register` and `utils.padder` resolve without the training stack; [ ] every import-time or construct-time download (lpips/torchvision `pretrained`, timm, `torch.hub`, HF) and how to disable each offline; [ ] the complete pip closure with versions for `pip install --no-deps` (including transitive packages such as `antlr4-python3-runtime`, `PyYAML`, `fastrlock`), checked on PyPI for wheel availability on CPython 3.12.9 for win_amd64 and manylinux x86_64, marking which versions the bake-off proved (Windows, CPython 3.11.9) and which are not proven; [ ] how each model takes an arbitrary t in (0,1), its padding (GIMM `InputPadder(.., 32)`; BiM pads inside `forward` to a multiple of `2^(pyr_level+1)` and must unpad), its input range (GIMM [0,1] x 255 inside; BiM mean/std inside), **and how GIMM pads the downsampled flow input and rounds its size for `ds_factor` 0.5 and for 0.25 and other values from the D5 rule, and where `ds_factor` is set (D5 4K extension)**; [ ] BiM's padded frame size for 1080p (expected 1920x1152) and 4K (expected 3840x2176) and where the final-level `sn` call is made, to place the D5b patch (check the diff applies at the pinned commit); [ ] a download recipe for `bim_vfi.pth` that works with `urllib` (Google Drive confirm page) and verifies the sha above; [ ] sha256 of the two GitHub source archives at the pinned commits.
  - Verification + owner: orchestrator checks every item is filled with a file:line or URL; no technical judgment.
  - Deliverable: `docs/notes/vfi-engines-pins.md`, committed alone.
  - DONE: all items answered with evidence; BiM download recipe either proven by one verified download (sha match) or stated BLOCKED.
  - FAIL/stop: BiM weights cannot be fetched and sha-verified by script: BLOCKED for BiM only (GIMM continues; the user is told). A source needs `nvcc` or a toolchain pip cannot provide, or a wheel is missing for CPython 3.12.9 or Linux: report, do not work around.
  - Next gate: T1/T2.

- [x] **P2b: The remaining GIMM (half-size motion) and BiM measurements** *(done: results committed `15bc917`; 4K follow-ups P2c and P2c-2 done, committed `49941ed`; evidence `docs/notes/vfi-gimm-memory-result.md` sections P2b, P2c (4K), P2c-2 (BiM 4K tiled) and `docs/notes/vfi-bim-tiled-synthesis.diff`. Measured results: GIMM ds 0.25 at 4K fits, ds 0.5 at 4K does not; BiM 4K untiled does not fit, tiled 2x2 fits. Decisions: D5, D5b.)*
  - Purpose/expected behaviour: finish what the existing measurements did not cover so profile values are decided on numbers. GIMM runs at half-size motion (ds_factor 0.5, fp32) only; nothing else is measured for it.
  - Reused, not repeated: `.../gimm/report.md`: GIMM ds 0.5 fp32 at 1080p, 5.10 GiB allocated, about 751 ms per frame, ball kept at 8.5 and 26.5; BiM 1080p 290 ms, 8.9 GiB reserved (bake-off); frames `.../gimm/frames/{gimm-ds0.5-fp32,rife426}-{8.5,26.5}.png`. Only added to the table in the new result note, not re-run. The full-size fp16/slicing rows (A, B, C, C2) are not carried into the result note's profile figures.
  - Gate: debug/prerequisite (measurement). Owner: Implementer (hard), working only in `D:\ShiftloomBuild\vfi-bakeoff\fullres\`, venv `D:\ShiftloomBuild\vfi-bakeoff\venv-main\Scripts\python.exe`.
  - Inputs: P1 not required. Order: first GPU job on Kamino-3 that day; no build, no tester, no other measurement running (checked first).
  - Actions (each run its own process, `torch.cuda.set_per_process_memory_fraction(0.896)`, a self-ending 45 s watchdog, in-process logging of max allocated/reserved and `torch.cuda.mem_get_info()` before and after, no external watcher): [ ] BiM-VFI on pair 26/27 at t=0.25 and t=0.75 at 1080p, images saved; [ ] GIMM (ds 0.5, fp32) on pair 26/27 at t=0.25 and t=0.75 (proves arbitrary t for GIMM), images saved; [ ] GIMM (ds 0.5, fp32) on the same frames bicubic-scaled to 3840x2160 (memory, speed, finished y/n, failing stage); [ ] BiM-VFI once at 3840x2160 (memory, speed, finished y/n); [ ] cold first-frame time with an empty cupy kernel cache for GIMM and BiM (for `request_deadline_secs`); [ ] crop the ball region 1:1 of GIMM (ds 0.5) vs RIFE vs BiM for 8.5 and 26.5.
  - Verification + owner: orchestrator checks the table is complete and the images exist (evidence tracking only); the user judges the new images as usual (no approval gate).
  - Deliverable: `docs/notes/vfi-gimm-memory-result.md` (existing ds 0.5 and BiM rows plus the new ones: model, size, precision, peak allocated, peak reserved, free before/after, ms per frame, stage, finished y/n, image paths). Committed alone. No patch file.
  - DONE: every action above has a row (a "does not fit" result is a valid row); GIMM and BiM numbers named for 1080p and 4K.
  - FAIL/stop: a run exceeds 60 s without its own watchdog; another GPU job is running; a config silently spills (reserved above the cap). Not a plan failure: "BiM or GIMM does not fit at 4K" is the finding; the named out-of-memory error is the product behaviour and a later task would decide tiling.
  - Next gate: T1.

## Implementation tasks

- [ ] **T0: AE build and install scripts cover the Retimer and the worker scripts**
  - Purpose/expected behaviour: `build-ae.ps1` builds `ShiftloomRetimeAE`; `install-ae.ps1` installs `ShiftloomRetimeAE.aex`, `after_effects\cep\panel.js` (both CEP folders, next to `bridge.jsx`) and `rife_worker.py`, `vfi_worker.py` into the plug-in folder and its `tools` folder as the staging already lays them out; verified by hash like the existing files.
  - Gate: implementation. Owner: Implementer (small).
  - Scope: `scripts/windows/build-ae.ps1:19` (target list), `scripts/windows/install-ae.ps1:18-33` (file lists and hash echo). Read `cmake/AfterEffectsFrameRepair.cmake:98-105` and `AfterEffectsMotionAlign2.cmake:86-94` for the staged names. Nothing else.
  - Inputs: none (the `vfi_worker.py` staging lines come with T1/T15; T0 lists the name and tolerates its absence until T1). Order: first.
  - Actions: [ ] edit; [ ] on Kamino-3 run `build-ae.ps1` incrementally (no other build running) and read the log path; [ ] install is run by the orchestrator when AE is closed (script refuses while AfterFX runs).
  - Verification + owner: worker (build passes, log path), reviewer (reads the diff).
  - Deliverable: commit.
  - DONE: build log shows `ShiftloomRetimeAE.aex` built; install script lists the new files.
  - FAIL/stop: the build fails: stop, report the exact error.
  - Next gate: T1.

- [ ] **T1: `vfi_worker.py` serves GIMM-VFI and BiM-VFI by name**
  - Purpose/expected behaviour: `python -I vfi_worker.py` speaks the unchanged RIFE protocol; `open` with `"model": "gimm"|"bim"` loads that model from `python/vfi` and answers `F` float requests with a full-size frame at any t in (0,1); `rife_worker.py` is not modified.
  - Gate: implementation. Owner: Implementer (hard).
  - Scope: **new** `framerepair/vfi_worker.py` only. Contents: insert its own directory into `sys.path`; import `rife_worker`; refuse (named `Fail`) if sha256 of the imported file differs from the embedded constant; set `rife_worker.MAX_PAYLOAD` (value from T3b); replace `rife_worker.load_runtime` (reads the open message's `model`; first `os.chdir` to the staged GIMM root `<runtime>/source/gimm` (D9 item 2; FlowFormer reads `pretrained_ckpt/flowformer_sintel.pth` relative to it), then builds GIMM via `create_model` (source already carries the four D9/compat patches; no download happens, the twins weights are not fetched) with `ds_factor` 0.5 and `load_state_dict(strict=True)`, or `BiMVFI(pyr_level=3, feat_channels=32)` with `bim_vfi.pth` `weights_only=False` as the repo's own pickle; validates manifest schema `shiftloom-vfi-runtime-1`, digests, lock; returns `(adapter, torch, device, ident)`; the ident reuses rife's keys, adds `"model"`; `source_tree_sha256` = digest of `source/<model>`, `flownet_sha256` = sha256 of the model's main checkpoint (GIMM `gimmvfi_f_arb_lpips.pt`; every other digest is in `manifest_sha256`); one tiny warm-up pair inside `load_runtime` so cupy kernels compile within the open deadline) and `rife_worker.run_model` (own padding per P1; GIMM in fp32 with `ds_factor = min(0.5, 960 / max(width, height))` computed per request (D5 rule: 0.5 up to 1920 long side, 0.25 at 3840), output at full source size, no autocast; BiM via the D5b tiled synthesis: `tile_cfg` = (n, n, 128, 36) with `n = ceil(sqrt(padded_pixels / (1920 x 1152)))`, `tile_cfg` None when n is 1 (original path); logs ms and `torch.cuda.max_memory_reserved` / `mem_get_info` per request to stderr;  on `torch.cuda.OutOfMemoryError` the existing named out-of-memory error path, no retry at another size); then `rife_worker.leave(rife_worker.main())` under `__main__`. Offline guards stay; every download P1 lists is disabled. Out-of-memory exit code 3 and "no silent CPU fallback" stay (the CPU backend for these models is refused by name).
  - Inputs: P1, P2b. Order: after T0.
  - Actions: [ ] write; [ ] `python -I -m py_compile` with the RIFE venv python on Kamino-3 and here; [ ] run `vfi_worker.py` with a RIFE `open` message against the installed Kamino-3 RIFE runtime and one 64x64 request to prove the wrapper leaves RIFE behaviour unchanged; [ ] confirm `git diff --stat` shows no change to `framerepair/rife_worker.py` and compare its sha to the embedded constant; [ ] the worker logs the `ds_factor` used and the BiM tile count per request (for V3); [ ] the BiM source patch is carried as an exact old-text/new-text entry from the P1 table (applied by T2 at staging; T1 only reads `tile_cfg`, it does not edit model source).
  - Verification + owner: worker (compile, RIFE open and request, unchanged `rife_worker.py`); independent final review.
  - Deliverable: commit `framerepair/vfi_worker.py`.
  - DONE: compiles; the ds rule gives 0.5 for 1920x1080 and 0.25 for 3840x2160 and the tile rule gives n 1 and n 2 (checked by logged values in T2's runs); RIFE open and 64x64 inference through the wrapper pass; `rife_worker.py` has no diff; gimm/bim identity digests are distinct from RIFE's and from each other.
  - FAIL/stop: the wrapper needs any edit to `rife_worker.py`; a model cannot be constructed without network access (report which call); GIMM ds or BiM tiling needs a rule other than D5/D5b (stop and report, no invented rounding); the BiM patch does not apply at the pinned commit.
  - Next gate: T2 (model branches are exercised on a staged runtime there).

- [ ] **T2: `setup.py vfi` stages the shared GIMM/BiM runtime (Windows and Linux) into the real runtime**
  - Purpose/expected behaviour: `python -I runtime/setup.py vfi` creates `<runtime>/python/vfi` (`venv`, `source/gimm`, `source/bim`, weights, `runtime-lock.txt`, `manifest.json`) atomically from pinned downloads, refuses to overwrite an existing runtime, shows progress lines like `rife_setup.py`, downloads nothing at load or render time.
  - Gate: implementation. Owner: Implementer (hard).
  - Scope: new `runtime/vfi_setup.py` (modelled on `runtime/rife_setup.py`: staging dir, SHA-256 pins for both source archives and all three checkpoints from P1, exact-text replacement table from P1 (GIMM's three compatibility files, the one-line `encoders.py:10` `pretrained=False` patch of D9, and BiM's `sn.py` and `bim_vfi.py` tiled-synthesis patch, D5b) with a hard stop if an old text is not found (four GIMM entries, two BiM files), venv, `pip install --no-deps -r`, import check, `pip freeze` lock, manifest `shiftloom-vfi-runtime-1` with all digests and `source_tree_sha256` per model); new `runtime/vfi-runtime-lock.txt` (exactly the lock text of pins section 6.2: numpy 2.4.6, yacs 0.1.8, no `antlr4-python3-runtime`, no `fastrlock`; CUDA 12.8 torch index as in `rife_setup.py`); stages `flowformer_sintel.pth` at `<runtime>/source/gimm/pretrained_ckpt/`; nothing is staged for torch's hub cache or `TORCH_HOME`; `runtime/setup.py:665` (component `vfi`) and `:685` (branch calling `vfi_setup.py` with `root / "python/vfi"`). The `python_version() != "3.12.9"` guard (`setup.py:670-672`) is kept.
  - Inputs: P1, P2b, T1, question 1 answered YES (2026-12-17), so T2 is not blocked. Order: after T1.
  - Actions: [ ] write; [ ] run `setup.py vfi` once directly into the **real** default runtime on Kamino-3 (Windows, CPython 3.12.9) and once on Dathomir (Linux), each as a build-class run (one at a time, 15-minute ceiling, foreground checks of at most 15 s); [ ] on each machine run a second `setup.py vfi` and confirm it refuses; [ ] with the staged runtime, run the worker open for gimm and bim, one 64x64 request each, then one 1920x1080 request each at t=0.5 and t=0.25, then one 3840x2160 request each at t=0.5 using the bicubic-scaled shot-28 4K frames of P2b (`D:\ShiftloomBuild\vfi-bakeoff\fullres\p2b\src4k_26.png`, `src4k_27.png`, read only) on Kamino-3 (GIMM expected ds 0.25, BiM expected 2x2 tiles; worker logs kept for V3); the 4K check is Kamino-3 only (4090).
  - Verification + owner: worker records commands and results with log paths; independent final review reads exact-pin and refusal behaviour.
  - Deliverable: commit the three files; log paths of both runs.
  - DONE: both machines finish setup; both models answer 1920x1080 requests; on Kamino-3 both answer a 3840x2160 request with the logged ds 0.25 (GIMM) and 2x2 tiles (BiM) and no spill (reserved at or below the card); second run refuses; no network used by the model calls (constructing GIMM fetches no twins file).
  - FAIL/stop: a 4K request runs out of memory or spills past the card on a build the P2c numbers say fits (report the log, no patch on the spot); cupy cannot compile its kernels under CPython 3.12.9 or on Linux with pip-only CUDA pieces; a pinned digest differs; the run exceeds 15 minutes. Stop, report the exact error, no flag or script changes on the spot; a separate task decides (for example a pure-PyTorch replacement of the cupy kernels, which needs its own plan).
  - Next gate: T3a.

- [ ] **T3a: Client opens a worker by model and exposes the model to the retime API**
  - Purpose/expected behaviour: `RifeSession::open` and the retime calls take a model; GIMM and BiM use the `python/vfi` runtime, `vfi_worker.py` beside the RIFE script and their own profile; the warm Retimer session restarts when the model changes.
  - Gate: implementation. Owner: Implementer (hard).
  - Scope: `framerepair/Rife.h` (`enum class Model : uint8_t { Rife, Gimm, Bim }`, `RifeConfig::model`, `loadRifeProfile(dataDir, backend, model)`); `framerepair/Rife.cpp`: `loadRifeProfile :701` (path `rife-profiles/gimm-cuda.json` / `bim-cuda.json`, RIFE unchanged); `openExclusive :1100-1156` (runtime dir `python/vfi`, completeness check of `manifest.json` and `source/<model>`, script `config.workerScript.parent_path() / "vfi_worker.py"` for the new models, `"model"` in the open op at `:1148`); `verifyReady :713-795` also checks the ready event's `model`; GIMM/BiM with `Backend::Cpu` throw a named error; the user-facing strings that hardcode "RIFE" (`:108-115,391,708,1113-1119` and the not-installed texts) name the model; `retimeFrame`, `warmRetime`, `retimePreview`, `stopRetime` (`:1029-1095`) take a `Model` and, when it differs from the owned session's, call `shutdownChecked` (exceptions caught as at `:992-994`) then reset the session so `permitTaken` releases cleanly; RIFE calls keep working through a default `Model::Rife`; `framerepair/Retime.h:27-30` (`retime(..., model, ...)`). The single `permitTaken` stays. The profile parser's 16-field schema is unchanged.
  - Inputs: T1, T2. Order: after T2.
  - Actions: [ ] edit; [ ] Nuke module build on Dathomir with the incremental script (no other build running).
  - Verification + owner: worker (build passes, log path), reviewer.
  - Deliverable: commit those three files.
  - DONE: build passes; RIFE call sites compile unchanged through defaults.
  - FAIL/stop: build fails (stop, report the exact error); a second process-wide permit scheme turns out to be needed.
  - Next gate: T3b.

- [ ] **T3b: Message bounds for the new engines (no frame-size cap)**
  - Purpose/expected behaviour: a float frame of any size up to the header limit reaches GIMM/BiM; RIFE's bound is unchanged.
  - Gate: implementation. Owner: Implementer (small).
  - Scope: `framerepair/Rife.cpp:41,594,820-825` (`kMaxPayload` becomes a per-model value; GIMM/BiM bound = 1 GiB + 64, which covers 8K float32 requests of 796 MB; the u32 frame header is the only hard limit); `engine/perf/Sampling.cpp:13,159-160,224-225` (`kMaxMessage` per backend, same bound for the new backends); `framerepair/vfi_worker.py` `MAX_PAYLOAD` constant (same value, via T1's global); RIFE worker file untouched. The padded-grid check `:827` uses the profile's `max_padded_grid` (D9: set from P2b so it is not a cap).
  - Inputs: T3a, T4 (the backend identity), P2b. Order: with T4 (T4 first for the `Sampling.cpp` backend).
  - Actions: [ ] edit; [ ] Nuke build on Dathomir.
  - Verification + owner: worker (build), reviewer.
  - Deliverable: commit.
  - DONE: build passes; RIFE bounds byte-for-byte as before; a 3840x2160 float request is not refused by the host for gimm/bim.
  - FAIL/stop: the bound must change for RIFE (stop and report).
  - Next gate: T5.

- [ ] **T4: Engine/perf binds the new engines**
  - Purpose/expected behaviour: `Sampling::Gimm/Bim` and `RifeBackend::Gimm/Bim` run through the same analysis, restage, slot and record code as the other engines.
  - Gate: implementation. Owner: Implementer (hard).
  - Scope: `engine/perf/Timing.h:18` (append `Gimm = 4, Bim = 5`), `Sampling.h:15-19` (`RifeBackend`, `sampleBackend`), `Analysis.cpp:374` (upper bound now `Sampling::Bim`), `:379`, `:448` (backend text `"cuda"` for all CUDA engines), `Reuse.cpp:103,116` (`rustGroup` and the `cuda()` lambda include them), `Follow.cpp:222` (map to `RifeCuda` for the Rust call like `Ffmpeg`), `Dispatch.cpp:1732,1787` (read only), `RifeBinding.cpp:59` (identity reports `backend/device` `cuda` and the session's digests) and **`:116` (the `Backend::Cuda`/`Cpu` argument must become `Cuda` for Gimm/Bim; `fr::Model` chosen from the backend)**, plus every other reader/writer of these numeric values found by a grep for `Sampling::` and `RifeBackend` (listed in the report).
  - Inputs: T3a. Order: after T3a.
  - Actions: [ ] edit; [ ] Nuke build on Dathomir.
  - Verification + owner: worker (build), reviewer (list of touched value sites is complete).
  - Deliverable: commit.
  - DONE: build passes; a record written with `Sampling::Gimm` re-reads; a RIFE CUDA record from before still re-reads; `Sampling` values 0-3 unchanged.
  - FAIL/stop: any change to an existing numeric value or record layout would be needed.
  - Next gate: T3b, T5.

- [ ] **T5: Profiles for GIMM-VFI and BiM-VFI (RIFE profiles untouched)**
  - Purpose/expected behaviour: measured records (approved: true, set by this task) exist on each machine, so the engines become available.
  - Gate: implementation (data, no code). Owner: Implementer (small).
  - Scope: `<runtime>/rife-profiles/` on Kamino-3 (`C:\Users\Nick\AppData\Local\ShiftloomPlugins\runtime\`) and Dathomir (`~/.local/share/ShiftloomPlugins/runtime/`): new `gimm-cuda.json`, `bim-cuda.json` with the 16 fields (`Rife.cpp:322-366`): `worker_sha256` = sha256 of `vfi_worker.py`, digests from T2's ready event (no twins-weights digest exists; D9), `reserve_bytes` from P2b peak (GIMM: 5.1 GiB allocated at 1080p, reserved figure from P2b; BiM: 8.9 GiB at 1080p; at 4K GIMM 8.88 GiB reserved and BiM 20.78 GiB reserved) plus margin; the profile rows state both sizes, `max_padded_grid` and `request_deadline_secs` from P2b (including the cold first frame and the 4K figures; GIMM at 1080p takes about 0.75 s per request, so the deadline is several times that plus the cold first frame), `approved` true, set by T5 from the measured values (no user gate). `cuda.json` and `cpu.json` are **not touched** (no re-issue).
  - Inputs: P2b, T1, T2, T3b. Order: after T3b.
  - Actions: [ ] write records with the measured values; [ ] set `approved: true` from those values (no user gate; speed and memory figures go into the report for the user's reference only).
  - Verification + owner: worker runs the host's own parser through the Nuke build (a gimm open parses the record); reviewer.
  - Deliverable: record files listed by path and sha in the report (they live outside the repo).
  - DONE: gimm and bim records parse; RIFE still opens unchanged; approved flags are true and match the measured values in the report.
  - FAIL/stop: a record would need a field outside the 16.
  - Next gate: V1/V2 and step 4.

- [ ] **T6: AE Motion Align 2 menus (effect and dock) offer GIMM-VFI and BiM-VFI** *(after R2-DONE)*
  - Purpose/expected behaviour: the Engine popup ends with `GIMM-VFI|BiM-VFI` (values 6 and 7); both run the fractional-sampling path exactly like RIFE CUDA.
  - Gate: implementation. Owner: Implementer (hard).
  - Scope: `MotionAlign2AE.h:63` (append `kSamplingGimm`, `kSamplingBim`); `MotionAlign2AE.cpp`: popup string in `paramsSetup` (`:590`), `:1003` `engineOnly`, `:2469` `direct`, **`:2523` refusal upper bound (`> kSamplingBim`)**, `:2525` `sampleFast`, `:2546-2550` perf mapping, texts that name the engine (grep `RIFE`), manifest `sampling` already stored at `:933`; `after_effects/cep/panel.js:34` (Motion Align list in both tabs; Frame Repair list is T11). Re-grep each site first (line numbers verified at `4f377f2`).
  - Inputs: T4, T5, R2-DONE. Order: after R2-DONE; before T11.
  - Actions: [ ] edit; [ ] incremental Kamino-3 build with `build-ae.ps1`; log path.
  - Verification + owner: worker (build), V2.
  - Deliverable: commit.
  - DONE: build passes; selecting GIMM-VFI no longer refuses with "Choose a supported sampling method."
  - FAIL/stop: a new value collides with an existing id.
  - Next gate: independent final review.

- [ ] **T7: AE "Shiftloom RIFE Retimer" gets an Interpolator popup**
  - Purpose/expected behaviour: a last control "Interpolator: RIFE|GIMM-VFI|BiM-VFI" (id 8, default RIFE); the live render uses the chosen model; changing it restarts the warm worker.
  - Gate: implementation. Owner: Implementer (small).
  - Scope: `after_effects_fr/RetimeAE.inl`: params (`:5-39`, popup id 8, `out->num_params = 9`), `:42-60` (the `get` lambda treats ids 1 and 8 as popups), the call at `:127-129` (`retimePreview(..., model, ...)`), `RetimePiPL.r` only if it holds the count (read it). Read-only: `after_effects/cep/host/bridge.jsx:149-159` and `mixProperty :483-485` must not require an exact property count (`r(1)..r(7)` addressing is unchanged because the new parameter is last).
  - Inputs: T3a, T0. Order: after T3a; independent of R2-DONE.
  - Actions: [ ] edit; [ ] incremental Kamino-3 build including `ShiftloomRetimeAE` (T0).
  - Verification + owner: worker (build), V2.
  - Deliverable: commit.
  - DONE: build passes; `r(1)..r(7)` indices unchanged; old saved projects with the 8-parameter Retimer need the effect re-applied (accepted, no migration).
  - FAIL/stop: `bridge.jsx` compares the property count exactly: stop and report.
  - Next gate: independent final review.

- [ ] **T8: Nuke Retime node gets an Interpolator knob**
  - Purpose/expected behaviour: `ShiftloomRetime` has a last enum knob id `"interpolator"` (title "Interpolator"; RIFE, GIMM-VFI, BiM-VFI; default RIFE); the render uses it.
  - Gate: implementation. Owner: Implementer (small).
  - Scope: `nuke/Retime.cpp`: `knobs` (`:50-76`; flags `Knob::NO_ANIMATION | Knob::EARLY_STORE`, explicitly not `NO_RERENDER`), the `fr::retime(...)` call at `:173` passes the model, help text `:44`.
  - Inputs: T3a. Order: after T3a; independent of R2-DONE.
  - Actions: [ ] edit; [ ] Nuke build on Dathomir.
  - Verification + owner: worker (build), V1.
  - Deliverable: commit.
  - DONE: build passes; scripts saved before this change load with RIFE.
  - FAIL/stop: build fails.
  - Next gate: independent final review.

- [ ] **T9a: Nuke Motion Align records and status carry the engine** *(after R2-DONE)*
  - Purpose/expected behaviour: records written with GIMM/BiM reload; the node's status text and the dock rows name the real engine.
  - Gate: implementation. Owner: Implementer (hard).
  - Scope: `nuke/FollowNuke.cpp:467,618` (new tags `evaluated-gimm-v1`, `evaluated-bim-v1`, `evaluated-fast-gimm-v1`, `evaluated-fast-bim-v1` for the new backends; old tags unchanged), `:507-508` and `:650-652,734` (parse them: `restoreFollow`/`restoreFast`), `:536` (backend check), `nuke/MotionAlignNuke.h:282` (`ViewRecord` keeps a sampled backend in addition to or instead of `bool ffmpeg`), `nuke/MotionAlignNuke.cpp:1428` (engine name in `describeRecord`), `nuke/Plugin.cpp:475` (label in `shiftloomRows`: "GIMM-VFI"/"BiM-VFI"), `nuke/Shiftloom/native.py:583` (add both labels to the interpolated colour tuple).
  - Inputs: T4. Order: after R2-DONE; before T9b.
  - Actions: [ ] edit; [ ] Nuke build on Dathomir.
  - Verification + owner: worker (build), V1.
  - Deliverable: commit.
  - DONE: build passes; a record written with GIMM re-reads without "Unsupported Follow clip."; old records re-read.
  - FAIL/stop: an existing tag or layout would change.
  - Next gate: T9b.

- [ ] **T9b: Nuke Motion Align Engine list** *(after R2-DONE and T9a)*
  - Purpose/expected behaviour: Engine = `RIFE CUDA | FFmpeg | Warp / blend | GIMM-VFI | BiM-VFI`; values 3 and 4 run the Follow sampling path.
  - Gate: implementation. Owner: Implementer (small).
  - Scope: `nuke/Plugin.cpp:389-393` (list and tooltip), `:414,:650` (messages), `:632` (`engine > 2` becomes `> 4`), `:656,:664` (mapping: 0 RifeCuda, 1 Ffmpeg, 3 Gimm, 4 Bim, 2 not sampled).
  - Inputs: T4, T5, T9a. Order: after T9a.
  - Actions: [ ] edit; [ ] Nuke build on Dathomir.
  - Verification + owner: worker (build), V1.
  - Deliverable: commit.
  - DONE: build passes; a saved script from before opens with its old engine.
  - FAIL/stop: the index of an existing entry would change.
  - Next gate: independent final review.

- [ ] **T10: Frame Repair core offers GIMM-VFI and BiM-VFI**
  - Purpose/expected behaviour: `fr::Engine` has `GimmCuda`, `BimCuda`; Analyse admits the same runs as RIFE CUDA, Generate interpolates with the chosen model, labels name it.
  - Gate: implementation. Owner: Implementer (hard).
  - Scope: `framerepair/FrameRepair.h:23,74,107` (append), `Generate.cpp:56-60` (labels), `Analysis.cpp:140-147` (copy `c.options->rife` to a local `RifeConfig`, set `model`, open with it; `c.options` is `const GenerateOptions*`), `:193`, `:248` (u8 sent to Rust maps `GimmCuda/BimCuda` to the RIFE CUDA value 2; `bridge/src/repair.rs:256-262` accepts 0, 1, 2 only). No Rust edit.
  - Inputs: T3a. Order: after T3a; independent of R2-DONE.
  - Actions: [ ] edit; [ ] Nuke build on Dathomir.
  - Verification + owner: worker (build), reviewer.
  - Deliverable: commit.
  - DONE: build passes; engine values 0-2 unchanged.
  - FAIL/stop: Rust needs a new value (it must not).
  - Next gate: T11, T12.

- [ ] **T11: AE Frame Repair effect and dock list** *(after T6)*
  - Purpose/expected behaviour: Engine popup `FFmpeg|RIFE CPU|RIFE CUDA|GIMM-VFI|BiM-VFI` (values 4 and 5).
  - Gate: implementation. Owner: Implementer (small).
  - Scope: `after_effects_fr/FrameRepairAE.h:39-41`; `FrameRepairAE.cpp:2360` (`num_choices = 3` becomes 5), `:2363` (popup string), `:1656-1672` `engineFromPopup`, `:1731-1735`; `after_effects/cep/panel.js:34` Frame Repair list (same file as T6; after T6, never concurrent).
  - Inputs: T10, T6. Order: after both.
  - Actions: [ ] edit; [ ] incremental Kamino-3 build.
  - Verification + owner: worker (build), V2.
  - Deliverable: commit.
  - DONE: build passes.
  - FAIL/stop: build fails.
  - Next gate: independent final review.

- [ ] **T12: Nuke Frame Repair node lists the new engines**
  - Purpose/expected behaviour: `engine` knob `FFmpeg|RIFE CPU|RIFE CUDA|GIMM-VFI|BiM-VFI`; the native dock shows it with no dock edit (its combo reads `node["engine"].values()`, `native.py:204,242,302`).
  - Gate: implementation. Owner: Implementer (small).
  - Scope: `nuke/FrameRepairNuke.cpp:129-145` (accept 3 and 4 in the selection check), `:412-415`, `:460-461` (list and tooltips). `nuke/Shiftloom/panel.py` is **not** touched (retired OFX dock).
  - Inputs: T10. Order: after T10.
  - Actions: [ ] edit; [ ] Nuke build on Dathomir.
  - Verification + owner: worker (build), V1.
  - Deliverable: commit.
  - DONE: build passes.
  - FAIL/stop: build fails.
  - Next gate: independent final review.

- [ ] **T13: AE Retimer made from an analysis or from Frame Repair markers starts on the right engine** *(after R2-DONE, T6, T7, T11)*
  - Purpose/expected behaviour: Create RIFE Retimer, the auto-add on Analyse and Reset (all six callers: `MotionAlign2AE.cpp:3833,3841,3860`, `PanelAction.inl:130,135,221`) leave the Retimer's Interpolator on the engine stored in the analysis. A Retimer made from Frame Repair markers starts on the Frame Repair engine the user selected (question 2): GIMM-VFI to 2, BiM-VFI to 3, RIFE CPU, RIFE CUDA and FFmpeg to 1 (RIFE; the Retimer has no FFmpeg interpolator).
  - Gate: implementation. Owner: Implementer (small).
  - Scope: `after_effects_ma2/ExportRetime.inl` only: read `"sampling"` from `manifest.snapshot.settings` (`:9` already parses the manifest; written at `MotionAlign2AE.cpp:933`); map `kSamplingGimm` to 2, `kSamplingBim` to 3, anything else or absent to 1 (RIFE); add `r(8).setValue(model)` in the reuse branch (`:72-82`) and the create branch (`:83-89`). No signature change, no caller edits. Frame Repair markers: the same `r(8).setValue(model)` with the model taken from the Frame Repair Engine selection (values 4 and 5 from T11 map to 2 and 3, all other values to 1), at the point where the Frame Repair path creates or reuses the Retimer (`after_effects_fr/RetimeAE.inl` / `ExportRetime.inl`; the exact call site is not yet located: it is a bounded read-first step of this task, and if it is not in those two files the task stops and reports).
  - Inputs: T6, T7, T11. Order: after all three.
  - Actions: [ ] edit; [ ] Kamino-3 build of `ShiftloomMotionAlign2AE` and `ShiftloomFrameRepairAE` (incremental, one at a time).
  - Verification + owner: worker (build), V2.
  - Deliverable: commit.
  - DONE: build passes; RIFE CPU/CUDA, FFmpeg, Whole Frames and absent give RIFE; a Retimer from Frame Repair markers shows GIMM-VFI or BiM-VFI when that was the selected Frame Repair engine, and RIFE for RIFE CPU, RIFE CUDA and FFmpeg.
  - FAIL/stop: the stored settings do not carry `sampling` for old analyses (then RIFE, no failure). The Frame Repair Retimer creation site is outside the two named files, or the selected Frame Repair engine is not readable there: stop and report; no default to RIFE for a selected GIMM-VFI or BiM-VFI.
  - Next gate: independent final review.

- [ ] **T14: Nuke Retimer made from an analysis or from Frame Repair markers starts on the right engine** *(after R2-DONE, T8, T9b, T12)*
  - Purpose/expected behaviour: the ShiftloomRetime node created or updated by `place_retimer` sets `interpolator` from the Motion Align node's analysed engine. When made from Frame Repair markers (dock Frame Repair retimer, `native.py:384-413`, call at `:417`), it sets `interpolator` from the selected Frame Repair node `engine` (question 2): GIMM-VFI to GIMM-VFI, BiM-VFI to BiM-VFI, RIFE CPU, RIFE CUDA and FFmpeg to RIFE (the Retime node has no FFmpeg interpolator).
  - Gate: implementation. Owner: Implementer (small).
  - Scope: `nuke/Shiftloom/native.py:76-118` `place_retimer` (on create and update), reading the engine from the node's saved record/status that T9a exposes; for Frame Repair markers, reading the Frame Repair node's `engine` knob value (T12 list) at the `:384-413`/`:417` path; Python only.
  - Inputs: T8, T9a, T9b, T12. Order: after all.
  - Actions: [ ] edit; [ ] check that Nuke loads the module (V1).
  - Verification + owner: V1.
  - Deliverable: commit.
  - DONE: V1 row 4; a Retimer made from Frame Repair markers shows the interpolator mapped from the selected Frame Repair engine.
  - FAIL/stop: `place_retimer` was changed by the r2 final-review fixes in a way that conflicts: stop and report. A selected GIMM-VFI or BiM-VFI Frame Repair engine yields a Retimer on RIFE: FAIL.
  - Next gate: independent final review.

- [ ] **T15: Packaging lists and setup text (no installer build)**
  - Purpose/expected behaviour: the next release carries `vfi_worker.py`, `runtime/vfi_setup.py`, `vfi-runtime-lock.txt`, `python/vfi` and the two profiles; the text says how to set it up.
  - Gate: implementation. Owner: Implementer (small).
  - Scope: stage `vfi_worker.py` wherever `rife_worker.py` is staged: `cmake/AfterEffectsResources.cmake:59,81-82`, `AfterEffectsFrameRepair.cmake:105`, `AfterEffectsMotionAlign2.cmake:94`, `Nuke.cmake:68`, `packaging/windows/package.py:43,59-62`, `Installer.cs:148,168-176,302`, `packaging/linux/payload.sh:10,16,21`, `install.sh:19` (the running-worker `pgrep` pattern); runtime handling for `vfi`: **`Installer.cs:295` (add `"vfi"` to the venv list that writes `pyvenv.cfg`), `payload.sh:18` (copy `python/vfi`), `payload.sh:24` (strip `venv/bin` and `pyvenv.cfg` from `vfi` too), `install.sh:92` (recreate them for `vfi`), `install.sh:102-120`** (verify gimm/bim like rife), `runtime-files.sh:6`, the two profile files, `README.md:25-29` (setup size text: about 270 MB of model files, no 397 MB ImageNet file; D9), `docs/INSTALL.md`, `docs/INSTALL-AE-2026.md:30-36`.
  - Inputs: T2, T5. Order: after T5; independent of R2-DONE.
  - Actions: [ ] edit; [ ] read-only consistency check against the file lists; no installer, AppImage or release build.
  - Verification + owner: reviewer (read); build gate named missing.
  - Deliverable: commit.
  - DONE (limited): **IMPLEMENTED / UNVERIFIED**, missing gate: Windows installer and Linux package builds, which belong to a release that bundles finished work.
  - FAIL/stop: a list entry cannot be derived from T2's actual layout.
  - Next gate: independent final review.

## Verification tasks

- [ ] **V1: Nuke on Dathomir (after T8, T9a, T9b, T12, T14 built)**
  - Purpose: the Nuke menus, records, Retimer and a real GIMM/BiM run work on screen. Gate: verification. Owner: Tester, low-cost model, Block B-L inline; verification owner: orchestrator tracks the screenshots, the user judges the images.
  - Scope: Nuke 17.1 with the shot 28 script copy; Motion Align node, Frame Repair node, Retime node, the native dock.
  - Inputs/order: after the builds above and T5 (records with approved: true); no build or measurement running.
  - Actions: [ ] Motion Align Engine menu ends with GIMM-VFI, BiM-VFI; [ ] on shot 28 set GIMM-VFI, Analyze, view the in-between frames at 8.5 and 26.5, screenshot the ball region for RIFE, GIMM-VFI and BiM-VFI; [ ] the dock strip and status text name the engine; [ ] Retime node has the Interpolator menu and Create RIFE Retimer from the GIMM analysis shows GIMM-VFI; [ ] Frame Repair node Engine menu lists the new entries; [ ] Create Retimer from Frame Repair markers with Frame Repair set to GIMM-VFI shows GIMM-VFI (question 2); [ ] a phase that is not 0.5 (a 2.5x slow-down) renders with both models (arbitrary t, V4); [ ] one RIFE CUDA frame matches the earlier output by eye (V5).
  - Deliverable: screenshot paths and the worker log files left by the run (for V3).
  - DONE: every row seen with a screenshot. FAIL/stop: a job is running when exit is needed (Block rule 5); Nuke unresponsive after 2 tries.
  - Next gate: V3.

- [ ] **V2: After Effects on Kamino-3 (after T6, T7, T11, T13 built and installed by the orchestrator via T0's install script)**
  - Purpose: the AE menus, Retimer and a real GIMM/BiM run work on screen. Gate: verification. Owner: Tester, low-cost model, Block A inline; verification owner: orchestrator tracks the screenshots.
  - Scope: After Effects 2026 with the shot 28 comp copy; Motion Align 2 effect and dock, Frame Repair effect and dock, Retimer effect.
  - Inputs/order: after the builds and T5; AE restarted by the orchestrator when installed (the install script refuses while AE runs); no build or measurement running.
  - Actions: [ ] Motion Align 2 Engine popup and dock Engine box end with GIMM-VFI, BiM-VFI; [ ] Analyse with GIMM-VFI, then BiM-VFI, then RIFE CUDA, screenshot Status; [ ] Create RIFE Retimer: Interpolator shows the analysed engine; switch it by hand and scrub two frames; [ ] Frame Repair Engine popup lists the new entries; [ ] a Retimer made from Frame Repair markers starts on the selected Frame Repair engine (GIMM-VFI or BiM-VFI shown as such; RIFE CPU, RIFE CUDA, FFmpeg show RIFE) (question 2).
  - Deliverable: screenshot paths and worker logs.
  - DONE: every row seen with a screenshot. FAIL/stop: Block A rule 5.
  - Next gate: V3.

- [ ] **V3: Memory and speed through the real path, read from logs (after V1 and V2 finished)**
  - Purpose: the real path stays inside the measured numbers. Gate: verification. Owner: Reviewer-role observer reading files only (no UI, no watcher); verification owner: orchestrator tracks that the table is attached.
  - Scope: worker stderr logs written by `vfi_worker.py` during V1/V2 (ms per request, `max_memory_reserved`, `mem_get_info`, ds size used if any) and the host's saved worker log lines.
  - Inputs/order: after V1 and V2; P2b table.
  - Actions: [ ] read the logs; [ ] build a table per model at 1920x1080; [ ] add a 3840x2160 row per model from T2's 4K request logs (ms, `max_memory_reserved`, `ds_factor` used for GIMM, tile count for BiM); [ ] compare with the P2b/P2c table.
  - Deliverable: `docs/notes/vfi-real-path-numbers.md`.
  - DONE: GIMM within P2b's peak (5.1 GiB allocated at 1080p) and about 0.75 s per frame, BiM about 9 GiB and 0.3 s; at 3840x2160 GIMM about 5.5 GiB allocated (8.9 reserved) and 0.8 s with ds 0.25, BiM about 18.1 GiB allocated (20.8 reserved) and 1.2 s with 2x2 tiles; table attached. FAIL/stop: a run spills past the card or a number is missing from the logs (INCOMPLETE; the worker logging is fixed in a separate task).
  - Next gate: integration.

- [ ] **V4: Arbitrary phases (folded into V1 and V2)**
  - Purpose: the engines work at phases other than 0.5. Gate: verification. Owner: Tester in V1/V2; verification owner: orchestrator.
  - Scope/Inputs: the same runs, a 2.5x slow-down on shot 28.
  - Actions: [ ] the result renders in-between frames with GIMM-VFI and BiM-VFI.
  - Deliverable: screenshots in V1/V2.
  - DONE: frames at phases other than 0.5 are produced. FAIL/stop: the worker rejects the timestep.
  - Next gate: integration.

- [ ] **V5: RIFE regression (after T1, T3a, T5)**
  - Purpose: RIFE output and profiles are unchanged. Gate: verification. Owner: Tester in V1/V2; verification owner: orchestrator.
  - Scope: one RIFE CUDA frame pair from shot 28 in Nuke and AE; `git diff` of `framerepair/rife_worker.py` and sha of `rife-profiles/cuda.json` before and after.
  - Actions: [ ] the frame matches the bake-off reference `rife426_08.5.png` by eye; [ ] `rife_worker.py` has no diff and the RIFE profiles' sha are unchanged; [ ] FFmpeg and Whole Frames unaffected.
  - Deliverable: screenshot paths, the two sha lines.
  - DONE: all three match. FAIL/stop: any change in RIFE output or profile.
  - Next gate: integration.

## Review gate (step 5)

Independent Reviewer, never an implementer or debugger of T0-T15. Reads the exact combined diff against the DONE/FAIL lines. Focus on new glue only: the wrapper's module-global replacement and the embedded sha (T1), the client model plumbing and retimer restart (T3a), message bounds (T3b), every numeric-value site of `Sampling`/`RifeBackend` (T4), the r2-overlap edits (T6, T9a/b, T13, T14), the Retimer parameter order (T7), the packaging venv sites (T15). Up to 3 rounds; findings fixed in scope without asking (user directive), out-of-scope findings dropped.

## Open unknowns (each stays open until the named task answers it)

1. **Setup time box:** question 1 answered yes (build-class run, 15 minutes).
2. **BiM weights download** (P1): only a Google Drive source exists; whether `urllib` fetches it with a sha check is unproven. A HF mirror `SKitsu/bim_vfi` (27.5 MB safetensors) is unproven against the 82.7 MB checkpoint and is not used.
3. **cupy under CPython 3.12.9 and on Linux** with pip-only CUDA pieces (both models need it; the bake-off proved only Windows, 3.11.9). P1 checks wheels, T2 proves it.
4. **GIMM at 4K:** 1080p is solved (half-size motion, 5.1 GiB); **answered by P2c (committed `49941ed`)**: 4K works with `ds_factor` 0.25 (5.5 GiB, 0.8 s); ds 0.5 at 4K does not fit and is not used (D5). Above 4K not measured; named out-of-memory error applies.
5. **Wire bound:** the 128 MiB bound that blocks float frames above about 2.5K in RIFE (`rife_worker.py:67`, `Rife.cpp:41`, `Sampling.cpp:13`) stays for RIFE because RIFE's worker must stay byte-identical; raising it for RIFE would need a worker edit and a profile re-issue and is not part of this plan (your call if you want it).
6. **BiM at 4K:** BiM used 8.9 GiB reserved at 1080p; **answered by P2b/P2c-2**: it does not fit untiled at 4K; the tiled final-level synthesis fits (18.1 GiB allocated, 20.8 reserved, 1.16 s), see D5b. Above 4K not measured; named out-of-memory error applies.
7. **Second venv on disk** (a few GB more than RIFE alone): accepted by D1.
8. **GIMM precision:** decided, fp32 at half-size motion (user decision 2026-12-17); nothing open.
9. **Frame Repair scope** (T10-T12) is droppable as one unit.
10. **Old saved AE projects** with the 8-parameter Retimer need the effect re-applied after T7 (same accepted cost as the RIFE-keys plan; no migration).
