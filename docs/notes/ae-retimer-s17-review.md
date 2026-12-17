# Final Diff Review: AE Retimer Checkout Fix (`80f3643`)

- **Reviewed commit:** `80f364385475c7b17c349a886afa10959e70ed27` (`after_effects_fr/RetimeAE.inl`)
- **Diagnosis reference:** `docs/notes/ae-retimer-s17-debug.md` (`18d274b`)
- **Verdict:** **FAIL**

## Findings (real defects on normal use)

### 1. `retimeRender` does not handle an empty `result_rect` from `retimePre`
- **Locations:**
  - `after_effects_fr/RetimeAE.inl:156-165` (`retimePre` empty `r.result_rect` branch)
  - `after_effects_fr/RetimeAE.inl:170-177` (`retimePre` final `result_rect` intersection)
  - `after_effects_fr/RetimeAE.inl:179-184` (`retimeRender` `pre_render_data` check)
  - `after_effects_fr/RetimeAE.inl:211-214` (`retimeRender` `checkout_output` null check)
- **Failure scenario:**
  1. When `checkout_layer` returns an empty `r.result_rect` (e.g., source time outside the layer's active range), `retimePre` sets `x->output->result_rect = PF_LRect{}` and returns `PF_Err_NONE` at line 164 **without** setting `x->output->pre_render_data` (`data` is destroyed on return, leaving `pre_render_data == nullptr`). If the host still invokes `PF_Cmd_SMART_RENDER` for that pre-render, `retimeRender` hits `if (!data || !ws) refuse("Missing RIFE render context");` (lines 183-184), which `EffectMain` catches and converts into a modal AE error dialog (`"Shiftloom RIFE Retimer: Missing RIFE render context"`) plus `PF_Err_INTERNAL_STRUCT_DAMAGED` — reintroducing a modal dialog on the exact empty-rect path this change adds.
  2. Similarly, when both `checkout_layer` calls return non-empty `r.result_rect` but line 170 (`intersect(available, x->input->output_request.rect)`) yields an empty `x->output->result_rect` (for instance, an empty `output_request.rect` or a disjoint tile/crop), `retimePre` sets an empty `result_rect` with no empty-render marker in `RetimeData`. If `retimeRender` is called, it proceeds to check out input pixels, run RIFE if `t > 0`, and then fail at `if (!dst) refuse("Missing RIFE output");` (lines 213-214) with a modal error dialog when `checkout_output` returns a null output world for the empty region.
- **Required fix:** Mirror `after_effects/MotionAlignAE.cpp:1537-1548, 1652-1655`: add `bool empty = false;` to `RetimeData`, set `data->empty = true` and still attach `pre_render_data` + `delete_pre_render_data_func` whenever `x->output->result_rect` is empty (both at lines 156-165 and when line 170 produces an empty rect), and return `PF_Err_NONE` immediately at the top of `retimeRender` when `data->empty` is true (before checking out layer pixels or output).

### 2. `retimeLog` uses narrow `std::getenv("LOCALAPPDATA")`, breaking non-ACP Windows profile paths
- **Location:** `after_effects_fr/RetimeAE.inl:21-22`
- **Failure scenario:** On Windows, `%LOCALAPPDATA%` contains the user profile name (`C:\Users\<user>\AppData\Local`), stored as UTF-16. `std::getenv("LOCALAPPDATA")` narrows the value through the active ANSI code page (ACP). On any Windows account whose username contains characters outside the system ACP (e.g., Greek/Cyrillic/CJK/accented characters on an English-locale Windows install), `std::getenv` substitutes `'?'`, turning `std::filesystem::path(local)` into an invalid path. `create_directories` and `std::ofstream` then fail silently and `retimer-ae.log` is never created. Additionally, if `LOCALAPPDATA` is set to an empty string (`""`), `local` is non-null and `file` resolves to a relative path under AE's current working directory instead of skipping.
- **Required fix:** Read `LOCALAPPDATA` as UTF-16 using `GetEnvironmentVariableW(L"LOCALAPPDATA", ...)` (from `<windows.h>`, checking length `> 0`) or `_wgetenv(L"LOCALAPPDATA")` (checking `local && *local`, with `<cstdlib>`), and construct `std::filesystem::path` directly from `wchar_t` (matching `store/Platform.cpp:147`, `nuke/Storage.h:35`, and `framerepair/Rife.cpp:58`).

### 3. `retimeLog` writes without synchronization on a Multi-Frame Rendering effect
- **Locations:** `after_effects_fr/RetimeAE.inl:13-32`, `after_effects_fr/RetimeAE.inl:265` (`out_flags2 = 0x08021400`, `PF_OutFlag2_SUPPORTS_THREADED_RENDERING`)
- **Failure scenario:** The Retimer opts into After Effects Multi-Frame Rendering (`PF_OutFlag2_SUPPORTS_THREADED_RENDERING`, bit 27 in both `RetimeAE.inl:265` and `RetimePiPL.r:42`), so AE 26.5 invokes `retimePre` and `retimeRender` concurrently across worker threads. When multiple frames fail checkouts simultaneously (e.g., on project open or scrubbing an out-of-range section), concurrent calls to `retimeLog` race on `create_directories` and `std::ofstream(..., std::ios::app | std::ios::binary)` without a lock (unlike `after_effects_ma2/MotionAlign2AE.cpp:257, 274`, which guards its otherwise identical log helper with `std::mutex`). On Windows UCRT, `O_APPEND` seeks to EOF before writing rather than performing an atomic append, so concurrent failures can overwrite or interleave diagnostic lines.
- **Required fix:** Guard the file creation/append inside `retimeLog` with a `static std::mutex` (adding `#include <mutex>`), and prefer `GetEnvironmentVariableW` over `std::getenv` for thread safety.

## Verified Passing Checks
- **Checkin / checkout lifecycle (`RetimeAE.inl:185-210`, `FrameRepairAE.cpp:1970-1987`):** `grab` sets `p.held = (ce == PF_Err_NONE)` and `~LayerPix()` checks in only held ids on every return or exception path. If `grab(a)` fails, neither `a` nor `b` is checked in; if `grab(b)` fails, only `a` is checked in; no double checkin can occur.
- **Error code propagation (`RetimeAE.inl:150-155, 197-202, 269-272`):** Both `retimePre` (`checkout_layer`) and `retimeRender` (`checkout_layer_pixels`) return the raw host `PF_Err` directly through `EffectMain`'s `switch` without throwing, without calling `setMessage(out, ...)`, without setting `PF_OutFlag_DISPLAY_ERROR_MESSAGE`, and without writing a blank frame.
- **Log exception safety & silent success path (`RetimeAE.inl:13-32, 150-165, 188-196`):** `retimeLog` wraps its body in `try { ... } catch (...) {}` so it cannot throw into AE, and no log line is emitted on successful frames.
- **Scope isolation & normal rendering:** `git show --stat 80f3643` touches only `after_effects_fr/RetimeAE.inl`. Frame Repair's shared `LayerPix::get()` (`FrameRepairAE.cpp:1982-1986`), `RetimePiPL.r`, `FrameRepairAE.h`, and effect version/flags are untouched. Normal frame rendering is unchanged.

---

# Round 2

- **Reviewed range:** `80f3643~1..24fdb4b` (`after_effects_fr/RetimeAE.inl`, commits `80f3643` and `24fdb4b`)
- **Diagnosis reference:** `docs/notes/ae-retimer-s17-debug.md` (`18d274b`)
- **Verdict:** **PASS**

## Findings

None. All three Round 1 findings are fixed and no new real defects on normal use were introduced.

## Round 1 Finding Dispositions

1. **Empty `result_rect` handling in `retimePre` / `retimeRender` (`after_effects_fr/RetimeAE.inl:11, 161-175, 183-189, 193-195`) — FIXED:**
   - `RetimeData` now carries `bool empty = false;`.
   - Both empty-result paths in `retimePre` — empty `r.result_rect` from `checkout_layer` (`:161-175`) and empty final `intersect(available, output_request.rect)` (`:183-185`) — set `data->empty = true` and attach `x->output->pre_render_data = data.release()` with `x->output->delete_pre_render_data_func`.
   - `retimeRender` checks `if (data && data->empty) return PF_Err_NONE;` at `:194-195`, before `PF_WorldSuite2` lookup, `LayerPix` checkout, or `checkout_output`, preventing both `"Missing RIFE render context"` and `"Missing RIFE output"` dialogs.
2. **Wide `LOCALAPPDATA` lookup (`after_effects_fr/RetimeAE.inl:24-27`) — FIXED:**
   - `retimeLog` now reads `LOCALAPPDATA` via `_wgetenv(L"LOCALAPPDATA")`, checks `local && *local` (skipping unset and empty values instead of writing relative to CWD), and constructs `std::filesystem::path(std::wstring(local))` directly in UTF-16. (`_CRT_SECURE_NO_WARNINGS` is set by `shiftloom_ma_apply_policy` in `cmake/Dependencies.cmake:29`, matching `store/Platform.cpp:147`, `nuke/Storage.h:35`, and `framerepair/Rife.cpp:58`.)
3. **Synchronized log writes under Multi-Frame Rendering (`after_effects_fr/RetimeAE.inl:4, 23, 28-33`) — FIXED:**
   - Added `#include <mutex>` at global scope (`FrameRepairAE.cpp:2529` includes `RetimeAE.inl` after closing the anonymous namespace).
   - `static std::mutex logMutex;` + `std::lock_guard<std::mutex> lock(logMutex);` serializes `create_directories`, file open, write, and close (`out` is destroyed before `lock` releases).

## Verified Passing Checks

- **`pre_render_data` ownership & deletion (`RetimeAE.inl:117, 155-190`):** Error return at `:159` destroys `std::unique_ptr<RetimeData>` cleanly with no leak. Both `PF_Err_NONE` exits (`:170-174`, `:186-190`) transfer ownership via `data.release()` paired with `delete_pre_render_data_func`.
- **Checkin on all exits (`RetimeAE.inl:194-225`, `FrameRepairAE.cpp:1970-1987`):** Empty renders exit before constructing `LayerPix`. `grab` sets `p.held = ce == PF_Err_NONE`, so `~LayerPix()` checks in only layers whose `checkout_layer_pixels` succeeded on every return and exception path.
- **Error code propagation & logging (`RetimeAE.inl:15-37, 155-160, 203-217`):** Failed `checkout_layer` and `checkout_layer_pixels` log one UTC-timestamped line to `%LOCALAPPDATA%\ShiftloomPlugins\logs\retimer-ae.log` (wrapped in `try/catch(...)`) and return the raw host `PF_Err` unchanged to AE. Successful frames emit no log lines.
- **Scope isolation:** `git show --stat 80f3643` and `git show --stat 24fdb4b` modify only `after_effects_fr/RetimeAE.inl`. Frame Repair's shared `LayerPix::get()`, `RetimePiPL.r`, `FrameRepairAE.h`, effect version/flags, and normal rendering are untouched.
