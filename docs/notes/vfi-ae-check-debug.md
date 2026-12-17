# Debug: three failures of the AE check of the VFI engines and the memory warning (Kamino-3, HEAD 3e4e0ea)

Static debugging from code plus read-only reads on Kamino-3. Nothing reproduced, nothing built, After Effects not touched.
Kamino-3 reads: `dir`, `icacls`, `attrib`, `tasklist`, `nvidia-smi` (query only), the vfi `manifest.json`, `cuda.json` (via PowerShell `ConvertFrom-Json`), and one non-elevated `dir` through `runas /trustlevel:0x20000` whose output is the new file `D:\ShiftloomBuild\dbg\vfi-nonelev.txt` (the only write; the folder `D:\ShiftloomBuild\dbg` already existed or was created empty by `mkdir`). The plugin log (`ShiftloomPlugins\logs`) was not read: it is not one of the named paths.

## 1. "the GIMM-VFI runtime is not set up (…\vfi\venv\Scripts\python.exe is missing)"

**Cause (confidence: high, proven on the machine): the `vfi` runtime tree has a private owner-only ACL, and After Effects (a non-elevated process) is denied access to it, so `is_regular_file` returns false. The file exists; AE cannot see it.**

Evidence chain:
- The message is built at `framerepair/Rife.cpp:1157`, after exactly one test, `!fs::is_regular_file(python, ec)` at `Rife.cpp:1156`. `python` = `<dataDir>/python/vfi/venv/Scripts/python.exe` (`Rife.cpp:1141-1147`). The `ec` is thrown away, so "access denied" and "missing" read the same ("is missing"). No manifest, lock, sha or profile check can emit this text; those have other messages (`:1160-1164`, `requireReserve`).
- The check ran in AE: the Analyse path reaches it through `perf::makeRifeFactory` (`engine/perf/RifeBinding.cpp:109-124`) → `RifeSession::open` → `openExclusive`, called by `stageSamples` after the analysis reads (`engine/perf/Sampling.cpp:182`, "factory(backend…)"). That is why it fails after ~40 s at ~50%.
- Kamino-3 ACL (read with `icacls`):
  - `…\runtime\python\vfi` (and `vfi\venv\Scripts`, `vfi\source`, `vfi\manifest.json`, `python.exe`): only `NT AUTHORITY\SYSTEM`, `BUILTIN\Administrators`, `OWNER RIGHTS` (owner = `BUILTIN\Administrators`); the directory entries have no `(I)` (inheritance is cut). `KAMINO-3\Nick` has no entry.
  - The working siblings `…\python\rife`, `…\python\motion-align-face`, `…\runtime\cpython` carry the inherited entries `KAMINO-3\Nick:(I)(OI)(CI)(F)`, `CodexSandboxUsers`, SYSTEM, Administrators.
- My ssh session token is **High Mandatory Level with Administrators enabled** (`whoami /groups`), so `dir`, `is_regular_file` and the T2/T5 direct worker runs all succeeded there. A non-elevated token (what AE has; Administrators is deny-only) gets: `runas /trustlevel:0x20000 "cmd /c dir …\vfi\venv\Scripts"` → **"Access is denied."**, while the same command on `…\rife\venv\Scripts` lists `python.exe` (`D:\ShiftloomBuild\dbg\vfi-nonelev.txt`).
- Why the ACL is private: `runtime/vfi_setup.py:442` creates the stage with `tempfile.mkdtemp(prefix=".vfi-staging-", dir=…)`; with the Python 3.12.9 that built the venv (`vfi\venv\pyvenv.cfg`: `version = 3.12.9`) `mkdtemp` on Windows creates the folder with a protected owner-only ACL (SYSTEM, Administrators, OWNER). The setup ran in an elevated session (owner = Administrators). `os.rename(stage, root)` (`vfi_setup.py:503`) keeps that ACL, so the finished `vfi` folder never inherits the user's entries from `runtime\python`. The RIFE and Face setups do not use `mkdtemp` for the final tree and show inherited ACLs.
- Cross-check from failure 3: the RIFE CUDA run got past `factory(...)` (Sampling.cpp:182) and failed later at `:226`, so the identical `is_regular_file` test passes for `…\python\rife` and fails only for `…\python\vfi`.
- It will also block the worker itself (python reading `vfi\source`, `manifest.json`, weights) for a non-elevated user, so fixing only the one `is_regular_file` is not enough.

Smallest fix:
- Code: `runtime/vfi_setup.py:442`: make the stage with a plain `os.mkdir` of a unique name (for example `os.path.join(dirname, ".vfi-staging-" + uuid4().hex)`) instead of `tempfile.mkdtemp`, so the tree inherits the parent's ACL; keep the rest. (Alternative after the rename: `icacls <root> /reset /T`, worse because it hides the cause.)
- Diagnostic: `Rife.cpp:1156-1157` should append `ec.message()` and say "not readable" when `ec` is set, so access-denied is not reported as "missing".
- This machine (not done, needs an elevated shell and the user's go-ahead): `icacls C:\Users\Nick\AppData\Local\ShiftloomPlugins\runtime\python\vfi /reset /T`, then re-run the check. Do not delete the runtime.

Unknown: which other tool elevated the setup (not needed for the cause).

## 2. RIFE CUDA, GIMM-VFI and BiM-VFI all red on the 1080p layer (MA2 and FR tabs)

**Cause (confidence: medium-high on the mechanism, the exact stdout content is unobserved): the dock's free-memory reading is `-1` ("no NVIDIA card"), and `isRed()` paints every checked engine red when `free < 0`. A reading of `-1` comes from `parse()` when the captured `nvidia-smi` text is empty or not purely numeric lines. That mapping was introduced in the final-review fix 3e4e0ea.**

Evidence chain:
- With 23,331 MiB free on Kamino-3 (`nvidia-smi` now: 23331 of 24564 MiB, AE open) no formula can make an engine red: RIFE CUDA needs `reserve_bytes` 2,491,416,576 = 2.32 GiB (`cuda.json`, read on Kamino-3); GIMM 1920x1080 padded to 1920x1088 = 5.40 + 0.42·2.09 = 6.28 GiB ×1.05 = 6.6; BiM untiled (1920x1152 padded, 2.21 Mpx) = 3.92·2.21 = 8.67 GiB ×1.05 = 9.1; free = 22.8 GiB. `RIFE CUDA` red depends only on the free value (`panel.js:82-84`), so the three-way red can only come from `free < 0` (`panel.js:81`: `if (free < 0) return true;` for every engine in the list at `:79`). Units are fine (MiB / 1024), the reserve lookup is fine (a wrong reserve could not redden GIMM/BiM).
- `-1` sources in `freeMib` (`panel.js:21-47`): (a) `parse()` (`:30-33`): `if (!lines.length || !lines.every(l => /^\d+$/.test(l))) return -1;` — empty stdout or any non-digit line gives -1; (b) `createProcess` `err === 3 || 8` (`:39`), i.e. `nvidia-smi.exe` not found at `$.getenv("SystemRoot") + "\System32\nvidia-smi.exe"` (that path exists on Kamino-3, so (b) is unlikely).
- History: before 3e4e0ea `parse()` was `if (lines.length !== 1 || !/^\d+$/.test(lines[0])) return null;` (unknown, nothing red). 3e4e0ea (`git show 3e4e0ea -- after_effects/cep/panel.js`) changed empty/unparsable to -1. The CEP facts note says exactly this cannot be told apart in CEP: `docs/notes/vfi-memory-warning-cep-facts.md` §5.3 ("A failing nvidia-smi … looks like 'no stdout, then onquit', the same as a lost capture"); the cookbook limitation is a one-time stdout capture. The plan text (r2 D1) said "empty output = -1", the facts note (a research input) says it is ambiguous; the code followed the plan.
- Why "nothing red right after Add / Connect": `measure()` runs only when the layer or its size key changes (`panel.js:237`, key `layer:WxH`, so once at the first inspect of the layer) and right before Analyse / Render timing / Generate (`panel.js:313`). Add / Connect and the Target change keep the key, so they repaint with the reading taken earlier. The all-red state is what the reading taken at the Analyse press produced (Analyse with GIMM, BiM and RIFE all started after the Target was set). The tabs share one `mem`, hence red in both MA2 and FR.
- Unknown: whether the capture really came back empty, or the earlier reading at dock open differed (null/real) from the one at Analyse. That needs one value: read `mem` in the CEP debug console, or log the raw `out` once. Not decidable from code.

Smallest fix (`after_effects/cep/panel.js`, `freeMib()` `parse()` only):
- Empty or non-numeric output → `null` (unknown, nothing red), the pre-3e4e0ea behaviour and the "never turn everything red on an ambiguous reading" rule. Keep `-1` only for `createProcess` err 3/8 (the real "no nvidia-smi" case).
- Optionally make the digit test tolerant (`/^\s*(\d+)\s*$/` after stripping `\0`/BOM) and retry the read once when `out` is empty. `isRed()` stays.

## 3. RIFE CUDA Analyse: "Target row 1, Source pair 0/1: RIFE needs opaque Source frames"

**Cause (confidence: low-medium; the refusing condition is exact, the reason the pixels are not opaque is not settleable from code): in `stageSamples`, `opaque(*a->picture)` or `opaque(*b->picture)` is false for Source frames 0 and 1, i.e. at least one pixel of the Source frame as After Effects returned it has alpha ≠ exactly `1.0f`. Not new with T3a/T4/T6.**

Evidence chain:
- Raised at `engine/perf/Sampling.cpp:226`: `if (!opaque(a->picture) || !opaque(b->picture)) refuse(at + "RIFE needs opaque Source frames")`; `at` = "Target row 1, Source pair 0/1: " (`:191-192`). `opaque()` (`Sampling.cpp:76-81`): true if `alpha == Alpha::None`, else every fourth float must equal `1.0f` exactly.
- AE never sends `Alpha::None`: `worldToPicture` sets `out.alpha = perf::Alpha::Premultiplied` for every checkout (`after_effects_ma2/MotionAlign2AE.cpp:1710`; the same fact is recorded in `docs/notes/debug-analyse-no-start.md:65`). So the full-pixel scan always runs on AE footage.
- What AE returns: Source frames come from `AEGP_NewFromUpstreamOfEffect(effect_)` (`MotionAlign2AE.cpp:2011`), a full-size layer render. For an opaque H.264 mp4 the alpha conversion is exact in all three depths (`:1721-1733`): 8-bit `255/255.0f`, 16-bit `32768/32768.0f`, 32-bit float as is. So a plain mp4 layer gives alpha exactly 1.0 and passes.
- Old behaviour, not a regression: `git log -S"RIFE needs opaque"` → only `8fa1faf` (restore from the dev repo, 2026-12-17 02:06). The diff `8fa1faf..HEAD` for `Sampling.cpp` (T3b `571242e`) changes only the message bound (`kMaxMessageVfi`, `maxMessageFor`), not `opaque()`; T3a (`7bf0282`, `Rife.cpp`), T4 (`e041c18`) and T6 (`868ea52`) do not touch the alpha path (T6 only adds the engine ids). A previous AE RIFE CUDA Analyse on 1920x1080 shot28 footage passed this exact check (`docs/notes/debug-rife-duplicates.md`: build bc64ee17, RIFE CUDA ran, 1920x1080x16-byte slots).
- Therefore the alpha of the Source pixels in AE for this layer should be 1.0 everywhere, yet the check says it is not; the difference lies in this layer's state in comp "T20 Run 10 Base", not in the new code. Candidates the code cannot separate:
  1. an upstream effect on the Source layer producing alpha ≠ 1.0, for example the paired "Shiftloom RIFE Retimer" left active above Motion Align 2 (Analyse switches it off by script, `MotionAlign2AE.cpp:2291-2317`, `2455-2463`; its output alpha is not guaranteed exactly 1.0);
  2. a project depth/colour setting that turns the decoded alpha into a value such as 0.99999994 or 32767/32768 for some pixels;
  3. layer/footage that really carries partial alpha (mp4 should not).
- Unknown and the one-step check: log, once, the first offending index and value in `opaque()` (or in the refusal text), or read `motion-align-ae.log` for the Source checkout lines; that separates 1/2/3.

Smallest fix, decided by that value (not before):
- If a non-1 value near 1 (rounding): `Sampling.cpp:76-81` `opaque()` compare with a tolerance (for example `< 1.0f - 1.0f/512`), since RIFE only needs RGB and the worker returns RGB only (`:241-245` forces alpha to 1).
- If an upstream effect: make the refusal name it ("an effect above Motion Align 2 changes the Source alpha"), no change to `opaque()`.
- In all cases: put the offending frame index and the alpha value into the refusal message so the next report settles it.

## Summary

| # | Cause | file:line | Confidence |
|---|-------|-----------|------------|
| 1 | `vfi` folder has an owner-only ACL (created by `tempfile.mkdtemp`, Python 3.12, elevated setup); AE's non-elevated token is denied, `is_regular_file` false, `ec` ignored | `framerepair/Rife.cpp:1156-1157`, `runtime/vfi_setup.py:442,503` | high (proven with `icacls` and a non-elevated `dir`) |
| 2 | dock reading is `-1` (empty/unparsable `nvidia-smi` capture → `parse()` returns -1 since 3e4e0ea) and `isRed` paints all engines red when `free < 0` | `after_effects/cep/panel.js:30-33, 41, 81` | medium-high (mechanism certain; raw stdout unobserved) |
| 3 | Source frame alpha not exactly 1.0 as AE returned it (AE always labels premultiplied, full scan); old check, not new; why this layer differs is unproven | `engine/perf/Sampling.cpp:76-81, 226`; `MotionAlign2AE.cpp:1710` | low-medium |
