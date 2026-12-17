# VFI engines + memory warning — final code review (round 1 of 3)

**Verdict: CHANGES REQUIRED**

- Repo: `/home/npittas/.t3/projects/shiftloom-motion-align` (`main`, HEAD `68bd4dd`)
- Reviewed diff: `git diff 5949688 HEAD -- . ':!docs'` (47 files; commits `4ced442..68bd4dd`)
- Standards: `docs/notes/vfi-engines-plan-r2.md` (T0–T15), `docs/notes/vfi-memory-warning-plan-r2.md` (MT1–MT2, D1–D5, D2b), `docs/notes/vfi-memory-warning-spec.md`, plus evidence `vfi-gimm-memory-result.md`, `vfi-engines-pins.md`, `vfi-bim-tiled-synthesis.diff`, `vfi-memory-warning-cep-facts.md`, `docs/notes/vfi-profiles/*.json`.
- Scope: new glue only; no code edited, no builds run.

---

## Findings

### 1. [blocking] `scripts/windows/install-ae.ps1` does not install `rife_worker.py` / `vfi_worker.py` into `<PluginDir>\` (T0)

- **Evidence:**
  - `scripts/windows/install-ae.ps1:22-33,44-47` only copies `rife_worker.py` and `vfi_worker.py` into `<PluginDir>\tools\` and only verifies hashes there.
  - `after_effects_fr/FrameRepairAE.cpp:1639-1654` (`rifeWorkerPath()`, used by both `ShiftloomFrameRepairAE.aex` at `:1737` and `ShiftloomRetimeAE.aex` via `after_effects_fr/RetimeAE.inl:143,192`) resolves `parent / L"rife_worker.py"` flat beside the `.aex` (`<PluginDir>\rife_worker.py`), so `framerepair/Rife.cpp:1144-1145` resolves `<PluginDir>\vfi_worker.py` for GIMM-VFI / BiM-VFI.
  - CMake (`cmake/AfterEffectsFrameRepair.cmake:98,105`), the Windows packager (`packaging/windows/package.py:43`), and the Windows installer (`packaging/windows/Installer.cs:148,187`) all stage and ship both workers in `<PluginDir>\` as well as `<PluginDir>\tools\`.
  - Plan T0 (`docs/notes/vfi-engines-plan-r2.md:157`) requires installing `rife_worker.py` and `vfi_worker.py` "into the plug-in folder and its `tools` folder as the staging already lays them out; verified by hash like the existing files."
- **Impact:** After running `install-ae.ps1` on Kamino-3, `ShiftloomMotionAlign2AE.aex` finds `tools\vfi_worker.py`, but `ShiftloomRetimeAE.aex` and `ShiftloomFrameRepairAE.aex` fail with `the GIMM-VFI/BiM-VFI worker <PluginDir>\vfi_worker.py is not installed` (breaks V2).
- **Exact fix:** In `scripts/windows/install-ae.ps1`:
  - Line 25: search `(Join-Path $stage $n)` alongside `(Join-Path $stage "tools\$n")` and `(Join-Path $RepoPath "framerepair\$n")`.
  - Line 33: copy each `$t` to **both** `(Join-Path $PluginDir $t.Name)` and `(Join-Path $PluginDir "tools\$($t.Name)")`.
  - Lines 44-47: verify hashes for both `(Join-Path $PluginDir $t.Name)` and `(Join-Path $PluginDir "tools\$($t.Name)")`.

---

### 2. [blocking] AE dock `onchange` does not repaint `#engine`, so the closed `<select>` colour does not update on dock picks (MT2)

- **Evidence:**
  - `after_effects/cep/panel.js:321-328`:
    ```js
    $("controls").onchange=e=>{
      editing=true;visibility();
      if(e&&e.target&&e.target.id==="engine"){
        const name=engineName();
        if(engineRed(name))message(WARN+name+".");
        else if($("status").textContent.startsWith(WARN))message("Ready");
      }
    };
    ```
  - `paint()` (`panel.js:91-99`) is never called here. Because `editing = true` suppresses `stamp()` auto-refresh (`panel.js:398`), `render()` does not run either.
- **Impact:** Picking a red engine (`BiM-VFI` on a 5K layer) in the AE dock leaves the closed `<select id="engine">` text in the normal colour instead of red; picking a non-red engine afterwards leaves it stuck red (violates MT2 purpose `:122` and MV2 steps 2–3 `:164`).
- **Exact fix:** Call `paint();` inside `if (e && e.target && e.target.id === "engine")` in `after_effects/cep/panel.js:323-327`.

---

### 3. [blocking] AE dock `paint()` leaves non-red `<option>` items inheriting `RED` from `<select>` when a red engine is selected (MT2)

- **Evidence:**
  - `after_effects/cep/panel.js:91-99`:
    ```js
    function paint() {
      let selected = false;
      for (const option of $("engine").options) {
        const red = engineRed(option.text);
        option.style.color = red ? RED : "";
        if (red && option.selected) selected = true;
      }
      $("engine").style.color = selected ? RED : "";
    }
    ```
  - `after_effects/cep/panel.css:3,9` sets `color:#e3eaf0` on `body` and `color:inherit` on `select`, with no `color` rule on `option`.
- **Impact:** When a red engine is selected (`$("engine").style.color = "#ff6b6b"`), every non-red `<option>` (`option.style.color = ""`) inherits `#ff6b6b` from its parent `<select>`, turning every entry in the dropdown popup red (violates MT2 DONE `:134` / MT1 DONE `:117` / MV2 FAIL `:167`: "popup entries of non-red engines keep the normal colour while a red engine is selected").
- **Exact fix:** In `after_effects/cep/panel.js:95`, set non-red options to the explicit normal text colour instead of `""`:
  ```js
  option.style.color = red ? RED : "#e3eaf0";
  ```

---

### 4. [blocking] AE dock `render()` guard `!data.message` is always false on `inspect`, so Effect Controls picks never show the memory warning (MT2)

- **Evidence:**
  - `after_effects/cep/panel.js:227-235`:
    ```js
    message(data.error||data.notice||data.message||"Ready",!!data.error);
    paint();
    if(data.name){
      // An effect-menu pick on the same layer reaches the status line; errors, notices and finished actions stay.
      if(!data.error&&!data.notice&&!data.message&&data.layer===lastLayer&&data.tab===lastTab&&data.engine!==lastEngine){
        const name=engineName();
        if(engineRed(name))message(WARN+name+".");
      }
    ```
  - On every `inspect` (and `read`) for a layer with Motion Align 2 or Frame Repair applied, `after_effects/cep/host/bridge.jsx:309` queues native read action 1 or 8, and `bridge.jsx:231,242,253` **always** sets `state.message` to a non-empty string (`job.result` such as `"45 Target frames solved"` / `"Choose Target and press Analyse."` / `"0 repaired · 0 unresolved"`, or the fallback `"Ready"`).
- **Impact:** `!data.message` is always `false`, making `panel.js:231-234` dead code. Picking a red engine in After Effects' Effect Controls menu never displays `"Not enough graphics memory for <engine>."` in the dock status line (fails spec `vfi-memory-warning-spec.md:8`, MT2 `:122,127`, and MV2 step 3 `:164`).
- **Exact fix:** Gate on `action` (already passed to `render(data, action)` at `panel.js:196,305`) instead of `!data.message`, and require `lastEngine !== undefined` so adding an effect is not treated as an engine pick:
  ```js
  if((action==="inspect"||action==="read")&&!data.error&&!data.notice&&data.layer===lastLayer&&data.tab===lastTab&&lastEngine!==undefined&&data.engine!==lastEngine){
    const name=engineName();
    if(engineRed(name))message(WARN+name+".");
  }
  ```
  Errors (`data.error`), notices (`data.notice`), and finished actions (`analyse`, `retime`, `generate`, `apply`, `export`, etc.) are still never overwritten, and a subsequent non-red Effect Controls pick clears the warning via line 227.

---

### 5. [blocking] AE dock `freeMib()` returns `null` instead of `-1` on empty or non-numeric `nvidia-smi` output (MT2 / MT3 parity with D1 and `native.py`)

- **Evidence:**
  - `after_effects/cep/panel.js:29-33`:
    ```js
    function parse() {
      const lines = out.split(/\r?\n/).map(line => line.trim()).filter(Boolean);
      if (lines.length !== 1 || !/^\d+$/.test(lines[0])) return null;
      return Number(lines[0]);
    }
    ```
  - Compare D1 (`docs/notes/vfi-memory-warning-plan-r2.md:18`): "exactly one numeric GPU line = MiB; two or more lines = `None` (ambiguous, nothing red); **empty output, process start failure, 'no devices' or unparsable output = `-1` (no NVIDIA card, CUDA engines red)**; a 5 s timeout or a start error that is not a missing file = `None`."
  - Compare `nuke/Shiftloom/native.py:39-46`: empty stdout -> `-1`; any non-integer line (e.g. `"No devices were found"` or NVIDIA driver failure text) -> `-1`; 2+ integer lines -> `None`; 1 integer line -> `values[0]`.
  - MT3 (`docs/notes/vfi-memory-warning-plan-r2.md:139`) requires: `"ambiguous", "no NVIDIA card" and timeout mean the same in both docks.`
- **Impact:** When `nvidia-smi.exe` is present in `System32` without a working NVIDIA card/driver and prints an error (e.g., `"No devices were found"` or `"NVIDIA-SMI has failed..."`) or empty stdout, `panel.js` returns `null` (nothing red) instead of `-1` (CUDA engines red), diverging from D1 and `native.py`.
- **Exact fix:** In `after_effects/cep/panel.js:29-33`:
  ```js
  function parse() {
    const lines = out.split(/\r?\n/).map(line => line.trim()).filter(Boolean);
    if (!lines.length || !lines.every(line => /^\d+$/.test(line))) return -1;
    return lines.length === 1 ? Number(lines[0]) : null;
  }
  ```
  (Keep line 39 as-is: `ERR_NOT_FOUND` (3) / `ERR_NOT_FILE` (8) -> `-1`; other `createProcess` errors -> `null`; 5 s timeout -> `null`.)

---

## Verification of required checklist areas

### 1. End-to-end GIMM/BiM worker identity trace — PASS

Traced through every stage:

1. **Profile JSON on disk (`docs/notes/vfi-profiles/{dathomir,kamino}-{gimm,bim}-cuda.json`):** carries all 16 fields (`schema: "shiftloom-rife-profile-2"`, `protocol: "shiftloom-rife-1"`, `adapter: "shiftloom-rife-worker-1"`, `backend: "cuda"`, `worker_sha256: "e43cc9a9..."` matching `sha256sum framerepair/vfi_worker.py`, distinct `source_tree_sha256` and `flownet_sha256` per model, `max_padded_grid: 268435456`, `reserve_bytes` 8/9 GiB, `approved: true`).
2. **`framerepair/Rife.cpp:335-337` (`parseProfile`):** checks `schema == kSchema`, `protocol == kProtocol`, `adapter == kAdapter` (`"shiftloom-rife-worker-1"`). Matches the installed profiles and passes. `RifeProfile` does not store `adapter`.
3. **`framerepair/vfi_worker.py:34,214-229` (`load_runtime`):** emits `"protocol": "shiftloom-rife-1"`, `"adapter": "shiftloom-vfi-worker-1"`, `"model": "gimm"|"bim"`, `"backend": "cuda"`, `"device": "cuda"`, `"transport": "f32-extended-1"`, and the 4 runtime digests.
4. **`framerepair/Rife.cpp:778-811` (`verifyReady`):** checks `adapter == (model == Model::Rife ? kAdapter : kAdapterVfi)` (`"shiftloom-vfi-worker-1"` for GIMM/BiM), `model == modelKey(model)`, `backend`, `device`, `transport`, `scriptSha == profile.workerSha256`, and all 4 runtime digests. Matches `vfi_worker.py` and the profile; passes.
5. **`engine/perf/RifeBinding.cpp:54-69` (`SharedSampler::identity()`):** sets `out.protocol = kRifeProtocol`, `out.adapter = kRifeAdapter` (`"shiftloom-rife-worker-1"`), `out.backend = out.device = "cuda"` (for `Gimm`/`Bim`), and copies all 5 verified SHA-256 digests. Slot cache keying (`engine/perf/Sampling.cpp:52-74`) hashes all 5 digests, which differ between RIFE, GIMM, and BiM, so slot keys stay separated across models.
6. **`engine/perf/Analysis.cpp:445-451` (`validate`):** checks `r.protocol == kRifeProtocol`, `r.adapter == kRifeAdapter`, `r.backend == "cuda"` (since `sampling != Sampling::RifeCpu`), and 64-char lowercase hex on all 5 digests. Matches `RifeBinding.cpp:58-67` and passes.
7. **Installer smoke checks (`packaging/linux/install.sh:128`, `packaging/windows/Installer.cs:184`):** neither compares `profile['adapter'] == i['adapter']` for GIMM/BiM, so both pass.

Conclusion: GIMM/BiM analysis and restage pass worker identity end-to-end with no rejection.

### 2. RIFE behaviour unchanged — PASS

- `framerepair/rife_worker.py` has zero diff from `5949688` (`sha256` = `c696d26ce65d864ee586e0a173b287f269c89d3c700f63e3eceb3929177250ed`, identical to `vfi_worker.py:31`).
- RIFE message bounds untouched (`framerepair/Rife.cpp:42,45` `128 MiB + 64`; `engine/perf/Sampling.cpp:13,17` `134217792`).
- RIFE profile paths (`cuda.json`, `cpu.json`), runtime (`python/rife`), worker script (`config.workerScript`), `open` op (no `"model"` key), `verifyReady` (`kAdapter`, optional `"model"`), and Retimer startup warm-up (`after_effects_fr/RetimeAE.inl:192`) are unchanged.
- Existing enum values and record tags preserved: `Sampling` 0–3 (`Timing.h:18`), `RifeBackend` 1–3 (`Sampling.h:15`), `fr::Engine` 0–2 (`FrameRepair.h:23`), Rust engine mapping `GimmCuda/BimCuda -> 2` (`framerepair/Analysis.cpp:252-254`, `engine/perf/Follow.cpp:222`, no Rust edit), Nuke tags (`evaluated-clip-v1/v2`, `evaluated-cuda-v1`, `evaluated-ffmpeg-v1`, `evaluated-fast-*`), and all existing AE/Nuke popup indices.

### 3. Engine value/index mapping consistency — PASS

- **AE Motion Align 2:** `MotionAlign2AE.h:63` (`kSamplingGimm = 6`, `kSamplingBim = 7`), `MotionAlign2AE.cpp:590,1003,2469,2523,2525,2546-2551`, `panel.js:121-122` (1–7), `ExportRetime.inl:10-15,82,90` (6->2, 7->3, else 1; `Automatic` never picks GIMM/BiM).
- **AE Frame Repair:** `FrameRepairAE.h:39-43` (4/5), `FrameRepairAE.cpp:1656-1664,2362-2365` (`num_choices = 5`), `panel.js:121-122` (1–5), `bridge.jsx:440` (`exportRepairs`: 4->2, 5->3, else 1).
- **AE Retimer:** `RetimeAE.inl:40-49,58,86-89,141-144` (popup id 8, `num_params = 9`, 1=RIFE / 2=GIMM-VFI / 3=BiM-VFI; `r(1)..r(7)` unchanged; `RetimePiPL.r` has no param count).
- **Nuke Motion Align:** `Plugin.cpp:389-390,475,632-633,656,664` (0 RIFE CUDA, 1 FFmpeg, 2 Warp/blend, 3 GIMM-VFI, 4 BiM-VFI), `FollowNuke.cpp:26-38,482-483,523-527,555,634,637,669-672,696,754-756`, `MotionAlignNuke.h:284`, `MotionAlignNuke.cpp:1428`, `native.py:189-195,244,747`.
- **Nuke Frame Repair:** `FrameRepairNuke.cpp:143-145,412,461` (0–4 matching `fr::Engine`), `native.py:552-553` (GIMM-VFI/BiM-VFI -> same, others -> RIFE); retired `panel.py` untouched.
- **Nuke Retime:** `Retime.cpp:15,18,79-80,178-182` (`"interpolator"`, `NO_ANIMATION | EARLY_STORE`, not `NO_RERENDER`; 0/1/2 -> Rife/Gimm/Bim).
- **`engine/perf` & `framerepair`:** `Timing.h`, `Sampling.h`, `Sampling.cpp`, `Analysis.cpp`, `Reuse.cpp`, `Follow.cpp`, `RifeBinding.cpp`, `FrameRepair.h`, `Generate.cpp`, `framerepair/Analysis.cpp`, `Rife.h`, `Rife.cpp`, `Retime.h` all agree.

### 4. `vfi_worker.py` and `vfi_setup.py` — PASS

- `framerepair/vfi_worker.py`:
  - Verifies `rife_worker.py` sha256 (`:31,68-76`) before import, refusing with framed `worker_sha` error (`:59-65`) on mismatch.
  - Pre-imports native modules (`:86-102`) after `rife_worker` redirects `sys.stdout = sys.stderr` and sets offline env vars (`HF_HUB_OFFLINE`, `TRANSFORMERS_OFFLINE`, `PYTHONDONTWRITEBYTECODE`).
  - `VFI_MAX_PAYLOAD = 1024**3 + 64` matches `Rife.cpp:44` and `Sampling.cpp:15`.
  - `VFI_MEM_FRACTION = 0.896` set via `set_per_process_memory_fraction` (`:53,173`); CPU backend refused (`:150-151`); no silent CPU fallback (`:168-169`).
  - GIMM `ds = min(0.5, 960.0 / max(w, h))` (`:236`), pad-to-32 replicate split top/bottom and left/right + crop (`:237-249`), `os.chdir(source)` (`:178`).
  - BiM `pyr_level = 6`, `div = 128`, `n = ceil(sqrt(padded / (1920*1152)))`, `tile_cfg = (n, n, 128, 36) if n > 1 else None` (`:43-45,254-262`).
  - `VFI_MIN_SIDE = 256` replicate pad/crop (`:52,278-286`), 256x256 warm-up in `load_runtime` (`:209-211`), stderr logging of ms, `ds_factor`/`tiles`, `reserved_max`, `free/total` (`:290-292`).
- `runtime/vfi_setup.py`, `runtime/vfi-runtime-lock.txt`, `runtime/setup.py`: exact pins, allowlist, 8 GIMM patches (4 files) and 4 BiM patches (2 files) with exact-count hard stops, verbatim P1 lock, overwrite refusal, atomic rename, Python 3.12.9 guard kept.

### 5. Memory warning (MT1 & MT2) — CHANGES REQUIRED (Findings 2–5 above)

- **D2 formulas & constants:** Verified digit-for-digit identical across `docs/notes/vfi-memory-warning-plan-r2.md` D2, `nuke/Shiftloom/native.py:76-91,107`, and `after_effects/cep/panel.js:62-77,84` (GIMM `5.40 + 0.42 * Mpx` pad 32; BiM untiled `3.92 * Mpx` and tiled `0.73 + 2.40 * Mpx` pad 128, ref `1920 * 1152`; RIFE CUDA `reserve_bytes / 1024**3`; margins `1.05` / `1.0`; `free / 1024`).
- **D2b order:** Identical and exact in `native.py:94-107` and `panel.js:78-85`.
- **D4 source size:** `native.py:49-58` (`input(1)` Motion Align, `input(0)` Frame Repair); `bridge.jsx:75-78` (`l.source.width`, `l.source.height`, guarded `smi` and `runtime`).
- **Warn-only:** Neither dock disables items or blocks runs; `panel.js:282,313` locks before `measure(go)` and always continues in `finally`.
- **MT1 (`nuke/Shiftloom/native.py`, `nuke/menu.py`):** Clean — selector-scoped stylesheet preserves popup colour, per-item `QBrush`, hooks on `build()` / `sync()` size change / `command()` pre-run, two `addKnobChanged` registrations in `menu.py`, status only touched on `engine` change.
- **MT2 (`after_effects/cep/panel.js`):** Blocked by Findings 2, 3, 4, and 5 above.
- **Unverified by design (MT3):** No-NVIDIA-card and multi-GPU branches cannot run on single-card hosts and stay **UNVERIFIED** (code-reviewed only; Finding 5 fixes the AE no-card/driver-error branch).
- **T15 (packaging):** Consistent across `cmake/`, `packaging/linux/`, `packaging/windows/`, `README.md`; remains **IMPLEMENTED / UNVERIFIED** (missing gate: installer/AppImage release build, as planned).
- **Out-of-scope / rule check:** No tests, no extra features, no licence work, no frame-size caps added.
