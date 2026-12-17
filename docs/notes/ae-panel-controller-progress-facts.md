# AE panel controller: progress facts (plan r3, T2)

Role: Researcher, read-only. Only `/home/npittas/.t3/projects/shiftloom-motion-align` (branch `main`, `dd4dd82`) was searched. No app, no build, no tests. Observations only; no design.
Abbreviations: `AE_Effect.h`, `AE_EffectCB.h` = `third_party/ae-sdk/AfterEffectsSDK/Examples/Headers/`; `Examples/` = `third_party/ae-sdk/AfterEffectsSDK/Examples/`; RT = `after_effects_fr/RetimeAE.inl`; MA = `after_effects_ma2/MotionAlign2AE.cpp`; FR = `after_effects_fr/FrameRepairAE.cpp`. Quotes are verbatim with leading whitespace trimmed.

## Q1. May `PF_PROGRESS` / `PF_ABORT` be called from `PF_Cmd_SMART_RENDER` in an effect that sets `PF_OutFlag2_SUPPORTS_THREADED_RENDERING`?

**Answer: unknown.** No source line in the SDK headers, the SDK samples or the public guide states that the interaction callbacks are allowed or forbidden from `PF_Cmd_SMART_RENDER` in a threaded effect. Nothing found forbids it: the header describes the two callbacks as interchangeable interrupt checks for any running effect with no selector restriction, the repo's own Retimer already calls `PF_ABORT` from SmartRender, and a SmartFX + threaded SDK sample enables host progress reporting from SmartRender through `PF_ITERATE`. Per plan D4 / T14, "unknown" selects the panel-only route.

### Q1.1 Header text on calling context (no selector named)

- `AE_Effect.h:2681-2685` (section "Interaction Callbacks"):
  ```
  While running, effects modules are responsible for checking for user
  interrupts.  This checking can be done with either the abort callback,
  which will return a value indicating if the user has taken any action,
  or with the progress callback, which performs user interrupt checking
  just like the abort callback, and also displays a progress display.
  ```
- `AE_Effect.h:2721-2727` (abort):
  ```
  abort
      Periodically, you should check if the user wants to interrupt the
      current processing.  The abort proc here will return non-zero if
      the effects module should suspend its current processing.  If you
      call this routine and it returns a value other than zero, you should
      return that value when your effect returns.  That will let us know
      if the effect completed rendering or not.
  ```
- `AE_Effect.h:2729-2739` (progress):
  ```
  progress
      Alternatively, you may wish to display a progress bar while you are
      processing the image.  This routine combines the abort proc user
      interrupt checking with code that will display a progress bar for
      you.  The current and total params represent a fraction (current/total)
      that describes how far you are along in your processing.  Current
      should equal total when done.  Additionally, this routine will return
      non-zero if you should suspend/abort your current processing.  You
      should probably try not to call this too frequently (e.g. at every pixel).
      It is better to call it, say, once per scanline, unless your filter is
      really really slow.
  ```
- `AE_Effect.h:2766-2771` (both are members of the same frozen struct; comment at 2747 "IMPORTANT: This structure is FROZEN."):
  ```
  PF_Err (*abort)(PF_ProgPtr effect_ref); /* reference from in_data */

  PF_Err (*progress)(
      PF_ProgPtr effect_ref, /* reference from in_data */
      A_long current,
      A_long total);
  ```
- `AE_Effect.h:2819` and `:2821`:
  ```
  #define PF_ABORT(IN_DATA) (*(IN_DATA)->inter.abort)((IN_DATA)->effect_ref)
  #define PF_PROGRESS(IN_DATA, CURRENT, TOTAL) (*(IN_DATA)->inter.progress)((IN_DATA)->effect_ref, (CURRENT), (TOTAL))
  ```
- `AE_Effect.h:3150` (the struct lives in `PF_InData`, which every selector receives):
  ```
  PF_InteractCallbacks inter;      /* effect interaction related callbacks */
  ```
- The threaded flag's own text names selectors only for thread-safety, not for callbacks. `AE_Effect.h:941-947`:
  ```
  PF_OutFlag2_SUPPORTS_THREADED_RENDERING
  Indicates effect supports rendering on multiple threads same time. Single or multiple
  applications this effect on layer be called render same time on multiple threads.

  UI selectors still sent on main thread, however Sequence Setup, Sequence Resetup, Sequence SetDown,
  PreRender, and Render may sent on multiple threads same time UI selectors handled
  so all selectors must thread safe.
  ```
- `AE_Effect.h:2487`: `PF_Cmd_SMART_RENDER gets a PF_SmartRenderExtra struct in the extra pointer, if pre-render was invoked.`
- `AE_EffectCB.h:836` (inside `iterate_generic`; the one header line found that mentions abort/progress together with a thread index): `A_long thread_indexL, // only call abort and progress from thread_indexL == 0.`
- `AE_EffectCB.h:562-567` (PF_ITERATE reports progress itself):
  ```
  This function will automatically make the progress bar go as it iterates.
  To allow your effect to have the progress bar go across just once and
  still perform multiple iterations, "iterate" starts progress at a base
  number you specify, and goes to that number + the height of the image,
  reporting the progress out of a possible maximum that you also specify.
  Pass the max number as zero to turn off progress reporting.
  ```
  `AE_EffectCB.h:745-748` (`iterate_origin` signature): `PF_Err (*iterate_origin)(` / `PF_InData* in_data,` / `A_long progress_base,` / `A_long progress_final,`

### Q1.2 SDK samples

Files under `Examples/` that contain `PF_PROGRESS` or `PF_ABORT` at all (`rg -l`): `Effect/Transformer/Transformer.cpp`, `UI/CCU/CCU.cpp`, `Headers/AE_Effect.h`. No SmartFX sample contains either macro.

Classic (non-SmartFX) samples that call them from render, both with the threaded flag:

- `Examples/UI/CCU/CCU.cpp:46`: `out_data->out_flags2 |= PF_OutFlag2_SUPPORTS_THREADED_RENDERING;` (line 44 sets no `SUPPORTS_SMART_RENDER`).
  `CCU.cpp:233-237` (inside `Render`):
  ```
  // Check for interrupt!
  if ((yL) && (err = PF_PROGRESS(in_data, yL + 1, outputP->height)))
  {
      return err;
  }
  ```
  `CCU.cpp:289-291`: `case PF_Cmd_RENDER:` … `err = Render(in_data, out_data, params, output);`
- `Examples/Effect/Transformer/Transformer.cpp:52`: `out_data->out_flags2 = PF_OutFlag2_PARAM_GROUP_START_COLLAPSED_FLAG | PF_OutFlag2_SUPPORTS_THREADED_RENDERING;` (line 50 sets no `SUPPORTS_SMART_RENDER`); `:175`, `:190`, `:208`, `:244`, `:287`: `ERR(PF_ABORT(in_data));`; `:346-348`: `case PF_Cmd_RENDER:` … `ERR(Render(in_data, out_data, params, output));`

SmartFX samples set both flags but call neither macro directly:

- `Examples/Effect/SmartyPants/SmartyPants.cpp:263-265`:
  ```
  out_data->out_flags2 = PF_OutFlag2_PARAM_GROUP_START_COLLAPSED_FLAG | PF_OutFlag2_SUPPORTS_SMART_RENDER |
                         PF_OutFlag2_FLOAT_COLOR_AWARE | PF_OutFlag2_SUPPORTS_QUERY_DYNAMIC_FLAGS |
                         PF_OutFlag2_I_MIX_GUID_DEPENDENCIES | PF_OutFlag2_SUPPORTS_THREADED_RENDERING;
  ```
  Its SmartRender path enables host progress reporting through PF_ITERATE: `:996-997` `case PF_Cmd_SMART_RENDER:` → `SmartRender(...)`; `:851` `ERR(ActuallyRender(in_data, input_worldP, &blend_param, &channel_param, out_data, output_worldP));`; `:812-813` (also 800-801 float, 806-807 16-bit):
  ```
  ERR(suites.Iterate8Suite2()->iterate_origin(
      in_data, 0, output->height, input, &areaR, &origin, (void*)(&idp), InvertPixel8, output));
  ```
  (arguments 2 and 3 are `progress_base` / `progress_final`, `AE_EffectCB.h:747-748`).
- `Examples/Effect/SDK_Noise/SDK_Noise.cpp:58-59`:
  ```
  out_data->out_flags2 =
      PF_OutFlag2_FLOAT_COLOR_AWARE | PF_OutFlag2_SUPPORTS_SMART_RENDER | PF_OutFlag2_SUPPORTS_THREADED_RENDERING;
  ```
  `:319-322` (inside classic `Render`, 289): `iterate8Suite->iterate(` / `in_dataP,` / `0,                          // progress base` / `linesL,                     // progress final`. Its `SmartRender` (468) is dispatched at `:608-609`.
- `Examples/Effect/Shifter/Shifter.cpp:47` and `Examples/Effect/SDK_Invert_ProcAmp/SDK_Invert_ProcAmp.cpp:98` also set `SUPPORTS_SMART_RENDER | ... | SUPPORTS_THREADED_RENDERING`; neither file contains `PF_PROGRESS` / `PF_ABORT`.

### Q1.3 The repo's Retimer already does this with `PF_ABORT`

- `RT:280`: `out->out_flags2 = 0x08021400;` = bit 27 `0x08000000` `PF_OutFlag2_SUPPORTS_THREADED_RENDERING` (`AE_Effect.h:1041`) + bit 17 `0x00020000` `PF_OutFlag2_AUTOMATIC_WIDE_TIME_INPUT` (`:1031`) + bit 12 `0x00001000` `PF_OutFlag2_FLOAT_COLOR_AWARE` (`:1026`) + bit 10 `0x00000400` `PF_OutFlag2_SUPPORTS_SMART_RENDER` (`:1024`). Same decode is written at `after_effects/MotionAlignAE.h:19`: `constexpr A_long kOutFlags2 = 0x08021400;                   // THREADED | AUTOMATIC_WIDE_TIME_INPUT | FLOAT_COLOR_AWARE | SMART_RENDER`.
- `RT:286-287`: `case PF_Cmd_SMART_RENDER:` / `return retimeRender(in, static_cast<PF_SmartRenderExtra *>(extra));`
- `RT:192`: `PF_Err retimeRender(PF_InData *in, PF_SmartRenderExtra *x) {`
- `RT:221-224` (inside `retimeRender`):
  ```
  image = fr::RifeSession::retimePreview(std::move(image),
                         worldToImage(*b.w, worldFormat(ws.get(), b.w)), data->t,
                         rifeWorkerPath(),
                         [in] { return PF_ABORT(in) != PF_Err_NONE; }, data->model);
  ```
- Motion Align 2 calls `PF_PROGRESS` only from the Analyse job on the UI thread, not from SmartRender. `MA:12-13`:
  ```
  // Threading: Analyse runs on UI thread. Every frame read (the only AEGP render call) happens on UI thread, and progress
  // and Cancel pumped reads. engine's solver threads only atomics; never call host.
  ```
  `MA:1294`: `// Progress dialog with Cancel (PFAppSuite6). Created, pumped and disposed on UI thread only.`; `MA:1339-1340`:
  ```
  // No dialog suite: keep the frozen PF_PROGRESS / PF_ABORT fallback (either refusal is a cancellation).
  if (PF_PROGRESS(in_, dl, tl) != PF_Err_NONE || PF_ABORT(in_) != PF_Err_NONE) {
  ```
  `MA:1372`: `if (PF_PROGRESS(in_, dl, tl) != PF_Err_NONE || PF_ABORT(in_) != PF_Err_NONE) cancelled_ = true;`; constructed at `MA:2466` `AnalyzeProgress progress(in);` inside `analyse()`.

Related observation (calling context in the Retimer): `retimePreview` holds a `std::timed_mutex` for its whole duration (`framerepair/Rife.cpp:950` `std::timed_mutex admission;`, `:1051` `acquireRetime`, `:1089` `auto guard = acquireRetime(cancel);`). The public MFR guide says (see Q1.4): "If an effect uses any blocking synchronization mechanisms, such as mutexes or gates, these must not be held when calling back into the host."

### Q1.4 Public guide (outside the repo; supplementary)

The in-repo `third_party/ae-sdk/AfterEffectsSDK/After_Effects_SDK_Guide.pdf` is a stub whose extracted text is only `After Effects SDK Guide moved` / `https://ae-plugins.docsforadobe.dev/`. Page fetched during this task: `https://ae-plugins.docsforadobe.dev/effect-details/multi-frame-rendering-in-ae/`.

- "UI selectors are still sent on the main thread, however `PF_Cmd_SEQUENCE_SETUP`, `PF_Cmd_SEQUENCE_RESETUP`, `PF_Cmd_SEQUENCE_SETDOWN`, `PF_Cmd_SMART_PRE_RENDER`, `PF_Cmd_RENDER` and `PF_Cmd_SMART_RENDER` may be sent on multiple threads at the same time as the UI selectors are being handled so all of these selectors must be thread safe."
- "If an effect uses any blocking synchronization mechanisms, such as mutexes or gates, these must not be held when calling back into the host. Common calls would be when using a suite or making a checkout call. Failing to do so will very likely result in deadlocks."
- That page has no statement about `PF_PROGRESS` / `PF_ABORT`. The search-result highlight of `https://ae-plugins.docsforadobe.dev/effect-details/interaction-callback-functions/` (not fetched in full) reads: "`PF_PROGRESS` | Displays a progress bar during processing; current and total describe the percentage complete. Returns non-zero if you should suspend or abort your current processing; return that value to After Effects. Call once per scanline, unless your effect is very slow. If total is `0`, `PF_ABORT` is used instead (presenting the user with different choices)." It names no selector or threading condition.

## Q2. Does the worker protocol return any progress value during one `retimePreview` call?

**Answer: no.** One `retimePreview` call is one worker request and one reply: one `'I'` frame message and one `"result"` event carrying geometry and a digest only. There is no progress event, no percentage, and no per-step callback; any other event is rejected as an error.

- One interpolation per call. `framerepair/Retime.h:15` (`retimeWith`): `auto out = interpolate(a, b, phase);` (single call). `framerepair/Rife.cpp:1100` / `:1103` (inside `retimePreview`, `:1088`): `return retimeWith(std::move(a), std::move(b), phase, [&](const Image& x, const Image& y, double t) {` … `return session->interpolate(x, y, t, closing);`
- One write, then read until the result. `framerepair/Rife.cpp:884`: `worker->beginWrite(std::move(wire), reply);` `:887-899`:
  ```
  for (;;) {
    Message m = worker->next(cancel, deadline, "interpolating");
    if (m.kind == Message::Kind::Frame) {
      if (!frame.empty()) throw engine("the worker returned two frames for one request");
      frame = std::move(m.frame);
      continue;
    }
    if (text(m.event, "event") == "error") throw engine(worker->withLog(errorText(m.event, modelLabel(model))));
    if (text(m.event, "event") != "result")
      throw engine(worker->withLog("the " + std::string(modelLabel(model)) + " worker sent an unexpected event while interpolating"));
    result = std::move(m.event);
    break;
  }
  ```
- Fields of the result event that the host checks: `framerepair/Rife.cpp:909-915` `seq`, `nonce`, `width`, `height`, `sha256`, `id` (must be null), `dtype`, `layout`, `range` — no progress field.
- Protocol event list. `framerepair/rife_worker.py:30-38`:
  ```
  worker -> host JSON events:
    ready     {"event": "ready", "id", "nonce", "protocol", "adapter", "backend", "device",
               "device_name", "torch", "python", "source_tree_sha256", "flownet_sha256",
               "runtime_lock_sha256", "manifest_sha256", "transport": "f32-extended-1"}
    result    {"event": "result", "id", "seq", "nonce", "width", "height", "sha256",
               "dtype": "float32", "layout": "HWC", "range": [0, 1]}
               ("sha256" covers the whole 'I' payload: tag + header + pixels)
    error     {"event": "error", "id", "code", "message"}
    cancelled {"event": "cancelled", "id", "nonce"}
  ```
- What the worker sends per request. `rife_worker.py:381`: `w, h, pixels = step(model, torch, device, v)`; `:385`: `send_frame(TAG_IMG, payload)`; `:387-389`:
  ```
  send({"event": "result", "id": None, "seq": seq, "nonce": inbox.nonce,
        "width": w, "height": h, "sha256": hashlib.sha256(bytes([TAG_IMG]) + payload).hexdigest(),
        "dtype": "float32", "layout": "HWC", "range": [0, 1]})
  ```
- One model call, no hook. `rife_worker.py:306` (inside `run_model`, 293-310): `out = model.inference(to_model(t0), to_model(t1), timestep=float(timestep), scale=1.0)`. `note()` (stderr line) is called only at `:232`, `:252`, `:273`, all inside `load_runtime` (the `open` op), never per interpolation.

## Q3. Do the Frame Repair or Motion Align 2 render paths compute an engine frame at AE render time?

**Answer: no AI-engine compute at AE render time in either path.** Both SmartRender paths verify saved results through the store and decode or reconstruct from them. Frame Repair only decodes stored payload bytes. Motion Align 2 additionally runs a deterministic CPU reconstruction (`perf::render`) from the saved analysis and saved sample slots; whether that counts as "engine computes a frame" is not decided here.

### Q3.1 Frame Repair

- `FR:2601-2605`:
  ```
  case PF_Cmd_SMART_RENDER:
      return renderGuard(out_data, [&] { return smartRender(in_data, out_data, static_cast<PF_SmartRenderExtra*>(extra)); });
  case PF_Cmd_RENDER:
      setMessage(out_data, "Shiftloom Frame Repair requires SmartFX rendering (After Effects 26.5).");
      return PF_Err_BAD_CALLBACK_PARAM;
  ```
- `FR:2035`: `PF_Err smartRender(PF_InData* in, PF_OutData* /*out*/, PF_SmartRenderExtra* x) {`. Its only result source, `FR:2104` and `:2111-2113`:
  ```
  const st::RenderResult rr = st::verifyForRender(plan->manifest, plan->frame, std::string(kAeView), false, reader);
  ```
  ```
  const fr::Image solved = decodePayload(rr.files.front(), blend);
  const fr::Image restored = fr::restoreAlpha(ownFrame, solved, blend);
  writeImage(outW, outputFmt, restored);
  ```
  Otherwise `copyPassthrough()` (`FR:2061-2064` when not requested, `FR:2105-2109` when not repairable).
- `FR:2022-2023`: `// Decodes a payload written by ResultSink::stage.` / `fr::Image decodePayload(const std::vector<std::uint8_t>& bytes, float& blend) {` — a `memcpy` of `12 + W*H*16` bytes (`FR:2029`, `:2031`).
- `store/ResultStore.h:195-197`:
  ```
  // Verifies the required inputs against the active snapshot, then loads and verifies the saved files. Never reads live
  // settings, never writes anything. Throws StoreError RenderRefused with the F-4 / M-5 text; reader errors propagate.
  RenderResult verifyForRender(const Manifest& active, std::int64_t frame, const std::string& view, bool maskConnected,
  ```
  `store/ResultStore.h:192`: `std::vector<std::vector<std::uint8_t>> files;  // verified bytes, in record->files order`. Body `store/ResultStore.cpp:221-252`: input digests plus `loadVerified(dir, *f, kind, frame)`; no engine symbol.
- Engine symbols in FR appear only in the Analyse / Generate jobs (`FR:1319` `result = fr::analyse(source, job, opts);`, `FR:1737` `go.rife.workerScript = rifeWorkerPath();`, dispatched from `PF_Cmd_USER_CHANGED_PARAM` / `PF_Cmd_ARBITRARY_CALLBACK` at `FR:2481`, `:2548`, `:2593-2596`), not in `smartRender`.

### Q3.2 Motion Align 2

- `MA:3959-3963`:
  ```
  case PF_Cmd_SMART_RENDER:
      return smartRender(in_data, out_data, static_cast<PF_SmartRenderExtra*>(extra));
  case PF_Cmd_RENDER:
      setMessage(out_data, "Shiftloom Motion Align 2 requires SmartFX rendering (After Effects 26.5 or later).");
      return PF_Err_BAD_CALLBACK_PARAM;
  ```
- `MA:3663`: `PF_Err smartRender(PF_InData* in, PF_OutData* out, PF_SmartRenderExtra* x) {`. Passthrough (`MA:3670-3675`) and thumbnail (`MA:3678-3696`) paths copy pixels only.
- Store verification and saved inputs, `MA:3721`, `:3744`, `:3752`, `:3761`:
  ```
  // Verify through the store (the saved files and every recorded input digest). Any mismatch is the named F-4 / M-5 text.
  ```
  `verified = store::verifyForRender(plan->active, plan->row.frame, "main", false, storeReader);`
  `const std::string analysisText(verified.files[0].begin(), verified.files[0].end());` (parsed by `perf::parseAnalysis`, `:3753`)
  `slots.load(slot, std::move(verified.files[i]));`
- The one compute call. `MA:3764`:
  ```
  // Reconstruction: the shared engine, with the verified frames only.
  ```
  `MA:3780`: `const perf::Status status = perf::render(analysis, plan->row.frame, sources, result, failure);` then `MA:3782`: `writeOutput(in->pica_basicP, x->cb, in, result, true);`
- What `perf::render` is. `engine/perf/Reconstruction.h:1-2`: `// Port app's Motion Align render node (src/comp/nodes_core.rs align_node/flow_warp_cpu): reconstructs one Target` / `// frame from saved Analysis and verified full inputs. CPU, deterministic, reflect101 donor sampling.` Body `engine/perf/Reconstruction.cpp:215-224`: `out = readFrame(*s.reader, Role::Source, frame);` outside the analysed range, else `out = renderRow(a, static_cast<std::size_t>(row), s);`.
- RIFE symbols in MA (`#include "engine/perf/RifeBinding.h"`, `framerepair/Rife.h` at `MA:69`, `:72`) are used by the sampling / Analyse job (`MA:590` Engine popup, `MA:999-1003`), not inside `smartRender` (`MA:3663-3784` contains none).

## Scope notes

- Q3 covers only the two paths named in T2 (FR, MA2). Other AE plugin folders in the repo (`after_effects/`, `after_effects_b6722596/`) and `nuke/` were not read.
- No live After Effects observation was made (T1 owns that); Q1 is source-only, hence "unknown".
