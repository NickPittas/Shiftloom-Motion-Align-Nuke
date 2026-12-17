# Review: VFI CUDA reserve skip (`47285d1`)

**Verdict: PASS**

Reviewed commit `47285d1b9a64803cdb75f033830f2660fc042053` (`framerepair/Rife.cpp`) against diagnosis `docs/notes/vfi-reserve-mismatch-debug.md` (`ffa5b1a`) and user spec `docs/notes/vfi-memory-warning-spec.md`. Source-only review; no code edits, builds, or tests.

## Checks

1. **Condition against `Model` and `Backend` enums (`framerepair/Rife.h:22,28`, `framerepair/Rife.cpp:1138,1141,1182-1184`):**
   - `Backend` is `{ Cpu, Cuda }` (`Rife.h:22`); `Model` is `{ Rife, Gimm, Bim }` (`Rife.h:28`).
   - `parseProfile` sets `p.backend = backend` after verifying the profile's `"backend"` field matches `backendLabel(backend)` (`Rife.cpp:339-343`), so `impl->profile.backend == backend` holds at `:1183`.
   - Truth table for `if (!(model != Model::Rife && impl->profile.backend == Backend::Cuda)) requireReserve(impl->profile, model);`:
     - `(Model::Gimm, Backend::Cuda)` → skipped (warn-only per spec).
     - `(Model::Bim, Backend::Cuda)` → skipped (warn-only per spec).
     - `(Model::Rife, Backend::Cuda)` → `requireReserve` still runs (unchanged; matches dock's `cuda.json` `reserve_bytes` check).
     - `(Model::Rife, Backend::Cpu)` → `requireReserve` still runs (unchanged).
     - `(Model::Gimm | Model::Bim, Backend::Cpu)` → already refused earlier at `Rife.cpp:1138-1139` (and would still enter `requireReserve` if ever reached).
   - All other `requireReserve` calls in `framerepair/Rife.cpp` (`:853`, `:930`, `:1208`) remain guarded by `Backend::Cpu` and are unchanged.

2. **No dependencies on the pre-spawn reserve check for GIMM/BiM:**
   - `RifeProfile::reserveBytes` (`Rife.h:56`) is read only inside `requireReserve` (`Rife.cpp:394,396`). `parseProfile` (`Rife.cpp:312,352,356`) still validates `reserve_bytes > 0` for `gimm-cuda.json` and `bim-cuda.json` (both keep positive values), so no profile or digest re-issue is needed.
   - Neither dock (`nuke/Shiftloom/native.py:71`, `after_effects/cep/panel.js:56`) reads `gimm-cuda.json`/`bim-cuda.json`; both read `reserve_bytes` only from `cuda.json` for RIFE CUDA.
   - Both Nuke (`nuke/Retime.cpp`, `framerepair/Analysis.cpp`, `engine/perf/RifeBinding.cpp`) and After Effects (`after_effects_fr/RetimeAE.inl`, `engine/perf/RifeBinding.cpp`) share `RifeSession::open` / `openExclusive` and propagate `std::exception::what()` without matching on `"insufficient VRAM"`.
   - When no CUDA device is present, skipping `requireReserve` spawns `vfi_worker.py`, which checks `torch.cuda.is_available()` (`vfi_worker.py:168-169`) and returns `Fail("no_cuda", ...)` → `errorText` surfaces `"<model> needs a CUDA GPU for the cuda backend and none is available"` (`Rife.cpp:116,773`), with no silent CPU fallback.

3. **Worker OOM path and client error/cleanup handling (`framerepair/vfi_worker.py`, `framerepair/rife_worker.py`, `framerepair/Rife.cpp`, `framerepair/Process.cpp`):**
   - `vfi_worker.py` sets `torch.cuda.set_per_process_memory_fraction(VFI_MEM_FRACTION, 0)` (`:173`) and runs inside `rife_worker.py`'s `main()` loop (`vfi_worker.py:302`).
   - On `torch.cuda.OutOfMemoryError` (during either `open` weight load/256x256 warm-up at `vfi_worker.py:185,202,211` or `interpolate` forward at `:285`), `rife_worker.py:411-413` catches `torch_oom()`, writes and flushes `{"event":"error","id":null,"code":"out_of_memory","message":str(e)[:2000]}` via `send()` (`:119-121,124-128`), and returns `3`; `vfi_worker.py:308` calls `rw.leave(3)`, flushing stdout/stderr again before `os._exit(3)`.
   - On the client side, `Worker::readFrames` (`Rife.cpp:604-628`) accepts the `'J'` error event while `expectEvent_` is true (true for both `open` and `interpolate`, before any `'I'` frame is sent), queues `Message::Kind::Event`, and only later sees pipe EOF (`got == 0`, `ended_ = true`). `Worker::pop` (`:495-501`) drains `queue_` before returning `Eof`, so the `out_of_memory` event is always delivered before EOF.
   - During `open`, `verifyReady` (`Rife.cpp:773`) throws `engine(worker->withLog(errorText(ready, label)))`; `~Impl()` (`:759-764`) runs `spend()`, reaps the exited worker, joins threads, and releases `permitTaken`.
   - During `interpolate`, `Impl::interpolate` (`Rife.cpp:894`) throws `engine(worker->withLog(errorText(m.event)))`. Because `rife_worker.py`'s `Inbox._read` reads the full request payload before queueing `infer_f`, `writer_` has already completed `writeAll` (and even on an early broken pipe, `ChildProcess::writeAll` handles `EPIPE` / `WriteFile` failure cleanly without `SIGPIPE` or hang, `Process.cpp:193-204,339-364`). `RifeSession::interpolate` (`Rife.cpp:1217-1219`) calls `impl_->spend()`: `stop()` skips sending `"cancel"` because `writer_.joinable()` is still true, `reap()` observes the worker's `os._exit(3)` (or kills after 5 s grace), `joinThreads()` joins `writer_`/`stdoutThread_`/`stderrThread_`, and `releaseIfExited()` releases `permitTaken`. Both `retimeFrame` (`:1070`) and `retimePreview` (`:1105`) reset the warm session. No hang, crash, or leaked permit.

## Findings

No blocking findings.

### Non-blocking observations (pre-existing, outside `47285d1`)

- **`framerepair/Rife.cpp:894` (wrong model label prefix on interpolate-phase errors):** `Impl::interpolate` calls `errorText(m.event)` without passing `modelLabel(model)` (unlike `verifyReady` at `Rife.cpp:773`, which passes `label`). Because `errorText` defaults `label = "RIFE"` (`Rife.cpp:112`), a real CUDA OOM during `interpolate` for GIMM-VFI or BiM-VFI (e.g., BiM-VFI at 1080p/4K on a 10 GB GPU, where the 256x256 warm-up in `open` succeeds and inference OOMs) surfaces as `"RIFE ran out of memory (CUDA out of memory. ...)"` instead of `"BiM-VFI ran out of memory (...)"` / `"GIMM-VFI ran out of memory (...)"`. It still surfaces a clear CUDA OOM message without hanging or crashing; worth a 1-line follow-up (`errorText(m.event, modelLabel(model))`) if desired.
- **`framerepair/Rife.h:6`:** Header comment still says `"CUDA checks its full memory reserve once before spawn."`, which now applies to RIFE CUDA only.
