# Review of Plan r1: GIMM-VFI and BiM-VFI as extra retime/interpolation engines (AE + Nuke)

- **Role:** Independent plan Reviewer (single allowed review per project rule; planner applies dispositions without another review round).
- **Plan reviewed:** `docs/notes/vfi-engines-plan-r1.md` (commit `0346db2`, checked against repo HEAD `9de0c09`, where all `ma2-rife-keys-ui-plan-r2.md` implementation commits `2b91b01..9de0c09` are now committed and the working tree is clean).
- **Verdict:** **Approval-ready after corrections** (9 blocking findings, 4 should-fix findings, 1 minor bundle must be applied before user approval).

---

## Numbered Findings

### 1. [blocking] T6 misses the `MotionAlign2AE.cpp` engine upper-bound refusal and cites pre-r2 line numbers
- **Plan location:** `Where RIFE is selectable or used today` (line 38); `T6` (line 190).
- **Evidence:**
  - `after_effects_ma2/MotionAlign2AE.cpp:2524-2525`:
    ```cpp
    if (opt.sampling < ma2::kSamplingAuto || opt.sampling > ma2::kSamplingFfmpeg)
      refuse("Choose a supported sampling method.");
    ```
    T6 lists only the three "is a sampling engine" checks and the `perf::Sampling` mapping, omitting this upper-bound check. Selecting GIMM-VFI (`6`) or BiM-VFI (`7`) will always refuse before reaching the engine.
  - Line numbers in `MotionAlign2AE.cpp` shifted under r2 (`1d8c277..9de0c09`): `engineOnly` lambda is `:1004` (cited `:1003`), `direct` is `:2470` (cited `:2395`), `sampleFast` is `:2526` (cited `:2451`), `performance.sampling` mapping is `:2547-2550` (cited `:2472-2474`), `makeRifeFactory` is `:2647` (cited `:2572`), `stageSamples`/`restage` are `:2992-3021` (cited `:2852, :2875`).
- **Exact correction:** Add `after_effects_ma2/MotionAlign2AE.cpp:2524` (`opt.sampling > ma2::kSamplingBim`) to T6's scope and update all `MotionAlign2AE.cpp` citations in line 38 and T6 to current HEAD (`9de0c09`).

### 2. [blocking] T9 misses `nuke/FollowNuke.cpp` record-tag parsers, misclassifies `nuke/MotionAlignNuke.cpp` as legacy OFX, and misses `ViewRecord` / `shiftloomRows` backend plumbing
- **Plan location:** `Where RIFE is selectable or used today` (line 43); out-of-scope note (line 49); `T9` (line 226).
- **Evidence:**
  - `nuke/FollowNuke.cpp:507-508` (`restoreFollow`: `v.ffmpeg = tag == "evaluated-ffmpeg-v1"; v.sampled = v.ffmpeg || tag == "evaluated-cuda-v1";`), `:650-652` (`restoreFast`: `const bool ffmpeg = tag == "evaluated-fast-ffmpeg-v1"; const bool sampled = ffmpeg || tag == "evaluated-fast-cuda-v1";`), and `:734` (`v.ffmpeg = ffmpeg;`). T9 only cites `:467,536,615-618,675`; without `:507-508` and `:650-652`, any new header tags written for GIMM/BiM fail to reload with `"Unsupported Follow clip."` / `"Unsupported evaluated record."`.
  - `cmake/Nuke.cmake:11-13` compiles `nuke/MotionAlignNuke.cpp` into the native NDK plugin `ShiftloomMotionAlignNuke17_1` — it is **not** a legacy OFX node. `nuke/Plugin.cpp:926,1855` calls `mn::describeRecord(*st)` at `nuke/MotionAlignNuke.cpp:1407-1436`, where `:1428` formats `(v.ffmpeg ? " FFmpeg: " : " RIFE CUDA: ")`.
  - `nuke/MotionAlignNuke.h:282` (`ViewRecord`) only stores `bool sampled = false, ffmpeg = false, performance = false;` (cannot represent 4 sampled backends).
  - `nuke/Plugin.cpp:475` (`shiftloomReadMapping`) emits `view.sampled ? (view.ffmpeg ? "FFmpeg" : "RIFE") : "Warp"` into `shiftloomRows` for the native Nuke dock (`nuke/Shiftloom/native.py:583` checks `m in ("Warp", "RIFE", "FFmpeg")`).
- **Exact correction:**
  1. Remove `nuke/MotionAlignNuke.cpp` from the out-of-scope legacy OFX note (line 49).
  2. Add to T9's scope: `nuke/FollowNuke.cpp:507-508,650-652,734` (parse new `gimm`/`bim` tags alongside `cuda`/`ffmpeg`, e.g., `evaluated-gimm-v1`/`evaluated-bim-v1` and `evaluated-fast-gimm-v1`/`evaluated-fast-bim-v1`, matching `:467,536,615-618,675`), `nuke/MotionAlignNuke.h:282` (replace or augment `bool ffmpeg` on `ViewRecord` with the sampled backend, e.g. `perf::RifeBackend` or equivalent enum), `nuke/MotionAlignNuke.cpp:1428` (emit the true engine name in `describeRecord`), and `nuke/Plugin.cpp:475` (emit the true engine label in `shiftloomRows`), plus `nuke/Shiftloom/native.py:583` (include `"GIMM-VFI", "BiM-VFI"` in the interpolated color tuple if `Plugin.cpp:475` emits them).

### 3. [blocking] T12 edits the retired legacy OFX dock (`nuke/Shiftloom/panel.py:105`) instead of leaving it alone
- **Plan location:** `Where RIFE is selectable or used today` (line 46); `File overlap` (line 63); `T12` (lines 262, 268).
- **Evidence:** `nuke/Shiftloom/panel.py:1,31-35` is the retired OpenFX dock (`OFXcom.shiftloom.MotionAlign_v1` and `OFXcom.shiftloom.FrameRepair_v1`), which is out of scope. The native NDK dock is `nuke/Shiftloom/native.py` (`REPAIR = "ShiftloomFrameRepairNDK"`, `:10`), which populates its Engine combo box dynamically from `node["engine"].values()` (`native.py:204,242,302`). Adding GIMM-VFI/BiM-VFI to `panel.py:105` exposes them on the un-updated legacy OFX Frame Repair node while the native dock needs zero edits for the Frame Repair list.
- **Exact correction:** Remove `nuke/Shiftloom/panel.py:105` and the `panel.py` dirty-file check from T12 (and line 63). Note in T12 that `native.py:204,242,302` picks up the new `engine` entries from `nuke/FrameRepairNuke.cpp:412` automatically.

### 4. [blocking] T13 cites stale `ExportRetime.inl` lines, misses 4 of 6 callers (and omits `MotionAlign2AE.cpp`/`PanelAction.inl` from scope), and reads the live popup instead of the analysed manifest
- **Plan location:** `T13` (lines 271-281).
- **Evidence:**
  - After r2 (`fdca8b6`, `752b36e`, `f35c5dd`, `37b6dcf`), `exportRetime` has **six** callers across two files: `after_effects_ma2/MotionAlign2AE.cpp:3833` (`kParamExport`), `:3841` (`kParamReset`), `:3860` (`kParamAnalyze`), and `after_effects_ma2/PanelAction.inl:130` (action 3), `:135` (action 11), `:221` (action 2). T13 says "both callers pass it through r2's new `exportRetime` signature" without listing `MotionAlign2AE.cpp`, `PanelAction.inl`, or the `ShiftloomControls` build target.
  - The ExtendScript in `after_effects_ma2/ExportRetime.inl` is now at `:58-92` (reuse branch `:72-82`, create branch `:83-89`), not `:53-86`.
  - `ExportRetime.inl:9` already parses `auto manifest = store::parseManifest(text);`, and `after_effects_ma2/MotionAlign2AE.cpp:933` already writes `("sampling", std::to_string(o.sampling))` into `manifest.snapshot.settings`. Reading the live Engine popup instead of `manifest.snapshot.settings` would also return the wrong engine if the user changed Engine after Analyse without re-analysing.
- **Exact correction:** Rewrite T13 so `ExportRetime.inl` reads `"sampling"` directly from `manifest.snapshot.settings` (mapping `kSamplingGimm` -> `2`, `kSamplingBim` -> `3`, anything else/absent -> `1` = RIFE) and runs `r(8).setValue(model)` in **both** the reuse branch (`:72-82`) and create branch (`:83-89`). No signature change and no edits to the 6 callers are needed.

### 5. [blocking] Existing 128 MiB wire payload limit blocks all 4K float32 requests, contradicting T5 and Open Unknown #5
- **Plan location:** `T5` (line 178); `Open unknowns` #5 (line 340).
- **Evidence:**
  - `framerepair/rife_worker.py:67,176`: `MAX_PAYLOAD = 128 * 1024 * 1024 + 64` (134,217,792 B; comment notes it covers two 4K *uint8* frames).
  - `framerepair/Rife.cpp:41,819-825`: `kMaxPayload = 128ull * 1024 * 1024 + 64`.
  - `engine/perf/Sampling.cpp:13,159-161,224-226`: `kMaxMessage = 134217792`.
  - A 3840×2160 float32 `'F'` request is `17 + 24 * 3840 * 2160 = 199,065,617` B (~190 MiB > 128 MiB). All three sites reject 4K before `profile.maxPaddedGrid` is ever checked (the ceiling for `'F'` under 128 MiB is 5,592,407 px, ~2.5K).
- **Exact correction:** State this existing 128 MiB wire cap accurately in Open Unknown #5 and T5. Either (a) keep this plan scoped to ≤2K for real host runs (measuring 4K in P2 for user information only, leaving any wire-cap raise to a separate user-approved decision) or (b) explicitly add raising `MAX_PAYLOAD` / `kMaxPayload` / `kMaxMessage` (e.g., to 256 MiB+ to cover 4K float32) in T1, T3, and T4 if 4K is intended to run through the real path.

### 6. [blocking] T15 omits three venv-reconfiguration / staging sites in the Windows and Linux installers
- **Plan location:** `T15` (line 298).
- **Evidence:**
  - `packaging/windows/Installer.cs:295`: `foreach(string env in new[]{"motion-align-face/1.4.0","rife"})` writes `venv\pyvenv.cfg` (stripped during packaging by `packaging/windows/package.py:18`). Without `"vfi"` here, `python/vfi/venv` fails to launch after install.
  - `packaging/linux/payload.sh:18`: copies only `runtime/python/{rife,motion-align-face}` (omits `vfi`).
  - `packaging/linux/payload.sh:24`: strips `venv/bin` and `venv/pyvenv.cfg` only from `{rife,motion-align-face/1.4.0}` (omitting `vfi` leaves absolute symlinks that abort packaging at `:30`).
  - `packaging/linux/install.sh:92`: recreates `venv/bin/python` and `pyvenv.cfg` only for `{rife,motion-align-face/1.4.0}` (omitting `vfi` leaves `python/vfi/venv` unrunnable).
- **Exact correction:** Add `packaging/windows/Installer.cs:295`, `packaging/linux/payload.sh:18,24`, and `packaging/linux/install.sh:92` to T15's scope.

### 7. [blocking] AE build and install scripts omit `ShiftloomRetimeAE`, `panel.js`, and `rife_worker.py`
- **Plan location:** `Rules` (line 67); `T6` (line 192); `T7` (line 204); `T11` (line 252); `V2` (line 314).
- **Evidence:**
  - `cmake/AfterEffectsFrameRepair.cmake:77,88` defines the Retimer target as `ShiftloomRetimeAE`.
  - `scripts/windows/build-ae.ps1:19` hardcodes `--target ShiftloomFrameRepairAE ShiftloomMotionAlign2AE ShiftloomControls` (no `-Target` parameter, and **no `ShiftloomRetimeAE`**).
  - `scripts/windows/install-ae.ps1:18-24` installs only `ShiftloomMotionAlign2AE.aex`, `ShiftloomFrameRepairAE.aex`, `ShiftloomControls.aex`, and `bridge.jsx` — it does **not** install `ShiftloomRetimeAE.aex`, `after_effects/cep/panel.js`, `rife_worker.py`, or `tools/rife_worker.py`.
  - Under AGENTS.md build rule 4, an implementer may not alter build scripts on its own when a build/install misses a target.
- **Exact correction:** Name `ShiftloomRetimeAE` explicitly in Rules and T7. Either specify the exact `cmake --build <BuildDir> --config Release --target ShiftloomRetimeAE ...` command for T7 and exact copy commands for V2 installation, or explicitly include updating `scripts/windows/build-ae.ps1` (add `ShiftloomRetimeAE`) and `scripts/windows/install-ae.ps1` (add `ShiftloomRetimeAE.aex`, `panel.js`, and the staged worker script(s)) as a bounded item in scope before V2.

### 8. [blocking] PLAN APPROVAL GATE violations: V1-V5 missing required fields, V3 implies a banned background watcher, T11/T6 execution-step order contradicts T11's own dependency, and T5 user gate is missing from Execution steps
- **Plan location:** `Execution steps` (lines 87-96); `T11` (lines 250-251); `Verification tasks` `V1-V5` (lines 307-329).
- **Evidence:**
  - `AGENTS.md` PLAN APPROVAL GATE requires every task (`V1-V5` included) to specify: purpose/expected behaviour, owner + role, exact scope, inputs/order, actions checklist, observable pass/fail verification + owner, deliverable, DONE target, FAIL/stop condition, and next gate. `V1-V5` omit purpose, scope, inputs/order, verification owner, deliverable path, and next gate.
  - `V3` (line 321): `"during V1 and V2 runs, record nvidia-smi peak memory"` requires a concurrent polling monitor while V1/V2 run, violating `AGENTS.md` build rules 6 & 7 (no background watchers, non-build commands ≤ 1 min, waits ≤ 15 s).
  - Step 3 (line 92) runs `T11` before Step 4 (line 93) runs `T6`, contradicting `T11` line 251 (`Order: after T10 and after T6` because both edit `after_effects/cep/panel.js:34`).
  - `T5` (line 180) requires `"USER APPROVED: profile values"` before setting `approved: true`, yet `Execution steps` (lines 89-96) has no `[user gate]` between T5 and Step 6 (V1-V5).
- **Exact correction:**
  1. Add all missing PLAN APPROVAL GATE fields (`Purpose`, `Scope`, `Inputs/Order`, `Verification + owner`, `Deliverable`, `Next gate`) to `V1-V5`.
  2. Replace V3's live `nvidia-smi` watcher with passive logging: have the worker log per-frame elapsed ms and `torch.cuda.max_memory_reserved()` + `torch.cuda.mem_get_info()` to stderr (in T1), and have V3 read the saved logs after V1/V2 complete.
  3. Order T6 before T11 consistently in `Execution steps` (move T11 into Step 4 after T6, or collapse Steps 3/4 cleanly now that r2 is committed at `9de0c09`).
  4. Insert an explicit `[user gate]` for T5's profile values (`"USER APPROVED: profile values"`) before verification Step 6.

### 9. [blocking] P2 omits the BiM-VFI arbitrary-timestep (`t=0.25/0.75`) measurement, contradicting Open Unknown #6
- **Plan location:** `P2` (line 117); `Open unknowns` #6 (line 341).
- **Evidence:** Open Unknown #6 states BiM at `t != 0.5` `"is proven only by P2's t=0.25/0.75 frames"`, whereas P2's actions (line 117) run `t=0.25` and `t=0.75` on pair 26/27 **only** for GIMM-VFI and run BiM-VFI only at 3840×2160 (`t=0.5`).
- **Exact correction:** Add one action to P2 to run BiM-VFI on pair 26/27 at `t=0.25` and `t=0.75` (1080p) and record the result and image paths in `docs/notes/vfi-gimm-memory-result.md`.

### 10. [should-fix] T5's RIFE profile re-issue is avoidable via a thin `framerepair/vfi_worker.py` delegating to unmodified `rife_worker.py`
- **Plan location:** `D1` (line 24); `D4` (line 27); `T1` (line 130); `T3` (line 154); `T5` (line 178).
- **Evidence:** `framerepair/Rife.cpp:787`, `packaging/windows/Installer.cs:174`, and `packaging/linux/install.sh:109-111` pin `sha256(rife_worker.py)` inside `rife-profiles/cuda.json` and `cpu.json`. Editing `rife_worker.py` invalidates every existing RIFE profile on every machine (requiring T5 re-issue and re-approval, and breaking RIFE on any dev host if `rife_worker.py` and profiles drift). Yet `framerepair/rife_worker.py:397` invokes module-global `load_runtime(v)` inside `main()`, so a ~40-line sibling `framerepair/vfi_worker.py` can import unmodified `rife_worker` from its own directory, assign `rife_worker.load_runtime = load_vfi_runtime`, and call `rife_worker.leave(rife_worker.main())` — zero duplicated protocol/framing code, zero second subsystem, **zero bytes changed in `rife_worker.py`**, and **zero RIFE profile re-issue**. `Rife.cpp:1105-1140` simply uses `config.workerScript` for `Model::Rife` and `config.workerScript.parent_path() / "vfi_worker.py"` for `Model::Gimm`/`Model::Bim`.
- **Exact correction:** Adopt `framerepair/vfi_worker.py` importing unmodified `rife_worker.py` (staging `vfi_worker.py` alongside `rife_worker.py` in `cmake/AfterEffectsResources.cmake:81`, `cmake/AfterEffectsFrameRepair.cmake:105`, `cmake/AfterEffectsMotionAlign2.cmake:94`, `cmake/Nuke.cmake:68`, `packaging/windows/package.py:43`, `packaging/windows/Installer.cs:148`, `packaging/linux/payload.sh:16`, `packaging/linux/install.sh:19`, and `scripts/windows/install-ae.ps1`) and drop RIFE `cuda.json`/`cpu.json` re-issue from T5. *(If D1 instead stays single-file, T5's re-issue is mandatory and the install steps must explicitly deploy the updated `rife_worker.py` to both `<PluginDir>/rife_worker.py` and `<PluginDir>/tools/rife_worker.py` on Kamino-3 and `tools/rife_worker.py` on Dathomir in lockstep with the re-issued profiles.)*

### 11. [should-fix] P2's full-resolution GIMM optimisation (C4) and memory-fraction guard need technical refinement
- **Plan location:** `D5` (line 28); `P1` (line 105); `P2` (lines 117-118); `T1`/`T2`/`T5`.
- **Evidence:**
  - At 1920×1088 (`ds_factor=1.0`), FlowFormer's 1/8 grid has `240×136 = 32,640` tokens. While raw `corr` (`einsum("bhid,bhjd->bhij")`) is ~4.26 GB fp32 (~2.13 GB fp16), `CostPerceiverEncoder`'s `PatchEmbed` conv stem over `(B*32640, C, H2/s, W2/s)` is far larger (tens of GB). Chunking `corr` alone without wrapping `PatchEmbed` / per-source-pixel cost-token projection in the same chunk loop will still OOM.
  - `torch.cuda.set_per_process_memory_fraction(16/24)` caps only PyTorch's caching allocator, **not** CuPy's independent memory pool (`softsplat.py`, `costvol.py`) or CUDA context (~0.5–1 GiB). Total process VRAM can still exceed 16 GiB and trigger WDDM spill.
  - Cold-start first-frame CuPy NVRTC kernel compilation can take several seconds and eat into `request_deadline_secs` (`Rife.cpp:381` floor is 15 s) unless warmed in `load_runtime` (within the 60 s `open_deadline_secs`) or accounted for in T5.
  - At `ds_factor=0.75` (C5), `1920×1088` becomes `1440×816` (`816 % 32 == 16`), so P1 should verify how GIMM pads the downsampled flow input inside `gimmvfi_f.py`.
- **Exact correction:**
  1. In P2 C4, specify that row-chunking wraps **both** `corr` and the per-source-pixel `PatchEmbed` / cost-token projection together, discarding each chunk's correlation slice immediately.
  2. In P2, log `torch.cuda.mem_get_info()` alongside `max_memory_reserved()`, free/bound CuPy's default memory pool, and use a PyTorch fraction that leaves headroom for CuPy + context (e.g. `15/24`).
  3. Have P1 check GIMM's internal padding for non-0.5 `ds_factor` (such as `0.75`).
  4. Have T1/T2 either warm-compile the CuPy kernel during `load_runtime` or measure cold-cache first-frame time for T5's `request_deadline_secs`.

### 12. [should-fix] T2 stages only into a scratch directory (leaving the real runtime empty for T5/V1/V2), and P1 should pre-check CPython 3.12.9 / Linux wheel closure
- **Plan location:** `P1` (line 105); `T2` (line 144); `T5` (line 178); `Open unknowns` #3 (line 338).
- **Evidence:**
  - T2 runs `setup.py vfi` into a scratch `SHIFTLOOM_PLUGIN_RUNTIME`, while T5 writes profiles to the real `<runtime>/rife-profiles/` and V1/V2 launch Nuke/AE against the real runtime. Moving a Python venv breaks `pyvenv.cfg` / launcher paths, so a second multi-GB O1 run would be required before T5/V1/V2.
  - `runtime/rife_setup.py:260` installs with `pip install --no-deps`, so every transitive dependency (`antlr4-python3-runtime`, `PyYAML`, `fastrlock`, platform-specific CUDA/colorama wheels) must be explicitly listed in `runtime/vfi-runtime-lock.txt` for both Windows and Linux under CPython 3.12.9.
- **Exact correction:** Have T2 run `setup.py vfi` directly into the real default runtime `<runtime>/python/vfi` (safe: `python/vfi` does not exist yet and `python/rife` is untouched) and run the second-invocation refusal check against that same path. Have P1 verify PyPI wheel availability for CPython 3.12.9 (win_amd64 + manylinux x86_64) and record the complete `--no-deps` transitive package closure.

### 13. [should-fix] Implementation contract gaps in T3, T4, T8, T10, and T11
- **Plan location:** `T3` (line 154); `T4` (line 166); `T8` (line 214); `T10` (line 238); `T11` (line 250).
- **Evidence:**
  - **T4 (`engine/perf/RifeBinding.cpp:116`):** `fr::RifeSession::open(config, backend == RifeBackend::Cuda ? fr::Backend::Cuda : fr::Backend::Cpu, ...)` passes `Backend::Cpu` for `RifeBackend::Gimm`/`Bim` unless updated alongside `:59`. T4 mentions `:59` and `fr::Model`, but omits `:116`.
  - **T8 (`nuke/Retime.cpp:50-76,173`):** T8 omits the knob's internal identifier (`"interpolator"`, assumed by T14), omits its flags (`Knob::NO_ANIMATION | Knob::EARLY_STORE`, explicitly **not** `Knob::NO_RERENDER`), and cites wrong lines (`:~62-95` instead of `:50-76`, `:~158` instead of `:173`).
  - **T3 (`framerepair/Rife.cpp:108-115,391,708,1113-1119`):** User-facing error strings hardcode `"RIFE"`, contradicting line 14 (`"GIMM-VFI is not set up ..."`). Also, when `RetimeWorker` (`:1029-1085`) switches models, calling `session->shutdownChecked(...)` (catching exceptions, as in `:992-994`) before `session.reset()` ensures `permitTaken` releases cleanly without relying on cancel+reap.
  - **T10 (`framerepair/Analysis.cpp:145`):** `c.options` is `const GenerateOptions*`, so `prepare()` must copy `RifeConfig cfg = c.options->rife; cfg.model = ...;` before calling `RifeSession::open(cfg, ...)`.
  - **T11 (`after_effects_fr/FrameRepairAE.cpp:2360`):** `def.u.pd.num_choices = 3;` IS hardcoded at `:2360` and must be updated to `5` (not "if set").
- **Exact correction:** Add each of these exact lines/contracts to T3, T4, T8, T10, and T11.

### 14. [minor] Clarify Frame Repair "Create RIFE Retimer" scope, update remaining stale citations/r2 status, and tighten Rules/Block B-L wording
- **Plan location:** `What the user will see` (line 12); `Where RIFE is selectable or used today` (lines 36-46); `File overlap` (lines 51-63); `Rules` (line 67); `Block B-L` (line 85); `T15` (line 298).
- **Evidence:**
  - Frame Repair also creates a Retimer in AE (`after_effects/cep/host/bridge.jsx:419-446` `exportRepairs`) and Nuke (`nuke/Shiftloom/native.py:384-413`), neither of which is mentioned in T13/T14.
  - Remaining minor line-number slips: `framerepair/rife_worker.py` `load_runtime` is `:218-290` (not `:219-286`), `run_model` is `:293-309` (not `:290`), `main` is `:362-420` (not `:439`, which is `os._exit(code)` in `leave()`); `after_effects_fr/RetimeAE.inl` `num_params = 8` is `:39` (not `:38`); `after_effects/cep/host/bridge.jsx` `:325` -> `:320-321`, `:141-156` -> `:149-159`, `:~486` -> `:483-485`; `nuke/Shiftloom/native.py` `place_retimer` is `:76-118`, Create button is `:305` (not `:216`).
  - All r2 implementation commits (`2b91b01..9de0c09`) are now committed on `main` and the working tree is clean.
  - `Block B-L` rule 5 (line 85) omits the final sentence of AGENTS.md testing rule 2 (`"The app's own job list showing nothing running is not proof."`), which Block A (line 78) includes.
  - `Rules` (line 67) Dathomir process check omits `cmake|make|ninja|cc1plus` (checked by `scripts/build-nuke-linux.sh:22`); `T15` doc list omits `docs/INSTALL-AE-2026.md:30-36` ("Changing interpolation engines").
- **Exact correction:** State explicitly whether Frame Repair's Create RIFE Retimer copies the engine or stays default RIFE; refresh the listed line numbers and r2 overlap status; append the missing sentence to Block B-L rule 5; add `cmake|make|ninja|cc1plus` to Dathomir's process check and `docs/INSTALL-AE-2026.md` to T15.

---

## Assessment of the Planner's Open Unknowns (lines 334-345)

| # | Unknown | Handled adequately? | Assessment |
|---|---|---|---|
| 1 | **O1** user ruling on `setup.py vfi` time box | **Mostly yes** | Explicitly gated on user ruling before T2 runs. Fix Finding 12 so T2 stages directly into the real runtime and doesn't need a second O1 run per machine. |
| 2 | **BiM weights download** (Google Drive via `urllib`) | **Yes** | Bounded in P1 with SHA-256 verification and clean partial-BLOCKED fallback (GIMM continues). |
| 3 | **CuPy under CPython 3.12.9 and Linux** | **Partially** | T2's FAIL/stop is clear, but discovering missing cp312/Linux wheels only at T2 is late; P1 should pre-check PyPI wheel availability and transitive `--no-deps` closure (Finding 12). |
| 4 | **Highest GIMM motion-estimation size that fits** | **Partially** | P2 -> user judgment gate is right, but C4 must chunk `corr` + `PatchEmbed` together and account for CuPy/context VRAM outside PyTorch's fraction cap (Finding 11). |
| 5 | **4K behaviour** | **No** | Contradicts the codebase: existing 128 MiB wire payload cap (`rife_worker.py:67`, `Rife.cpp:41,820`, `Sampling.cpp:13,159,224`) rejects 4K float32 (~190 MiB) before `max_padded_grid` is checked (Finding 5). |
| 6 | **BiM at `t != 0.5`** | **No** | Internal contradiction: claims P2's `t=0.25/0.75` proves it, but P2 only runs `t=0.25/0.75` for GIMM, not BiM (Finding 9). |
| 7 | **Second venv on disk** | **Yes** | Trade-off clearly stated in D1 for user approval. |
| 8 | **Profile approval (T5)** | **Partially** | T5 enforces `approved: true` only after user approval, but the Execution steps omit that user gate (Finding 8), and RIFE profile re-issue is avoidable via `vfi_worker.py` (Finding 10). |
| 9 | **Frame Repair scope (T10-T12)** | **Partially** | Cleanly droppable as a unit, except T12 targets legacy OFX `panel.py:105` (Finding 3) and Frame Repair's Create RIFE Retimer scope is unstated (Finding 14). |
| 10 | **Old saved AE projects (8-param Retimer)** | **Yes** | Accepted cost matches user's no-migration rule; `bridge.jsx` verified not to check exact property count. |

---

## Verdict

**Approval-ready after corrections.** Apply Blocking Findings 1–9 (and Should-fix Findings 10–13, plus Minor Finding 14) with a recorded disposition for each, then submit r2 directly to the user for explicit `USER APPROVED` (no further review round per the single-review rule).
