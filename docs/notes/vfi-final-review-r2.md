# VFI small fix review (commit `89fd375`)

- **Role:** independent reviewer (source-only review; no builds, app runs, tests, or code edits)
- **Reviewed commit:** `89fd375528f3e9b3d730ec3e39e3f5dd80813ccb`
- **Diagnosis reference:** `docs/notes/vfi-ae-check-debug.md` (`2d12dec`)
- **Overall verdict:** 3 PASS, 1 BLOCKING FINDING (`framerepair/Rife.cpp`)

---

## 1. `runtime/vfi_setup.py` — PASS

- `import uuid` is present (`runtime/vfi_setup.py:41`); `import tempfile` is removed and no `tempfile` call remains in code (only mentioned in the explanatory comment at `:442`).
- `main()` creates the parent directory (`os.makedirs(os.path.dirname(root), exist_ok=True)` at `:441`), builds `stage = os.path.join(os.path.dirname(root), ".vfi-staging-" + uuid.uuid4().hex)` (`:444`) next to `root`, and creates it with `os.mkdir(stage)` (`:445`) so the directory inherits the parent folder's ACL on Windows.
- The `try:` block begins immediately after `os.mkdir(stage)` (`:446`); on success `os.rename(stage, root)` (`:506`) renames within the same parent directory, and on `BaseException`, `shutil.rmtree(stage, ignore_errors=True)` (`:508`) removes `stage`.

## 2. `framerepair/Rife.cpp` — BLOCKING FINDING

- **Location:** `framerepair/Rife.cpp:1156-1160`
- **What breaks:** The project builds with C++17 (`CMakeLists.txt:20`). In ISO C++17, `std::filesystem::is_regular_file(p, ec)` is specified as `is_regular_file(status(p, ec))` (`[fs.op.is_regular_file]`) and—unlike `std::filesystem::exists(p, ec)`—does **not** clear `ec` when `status(p, ec)` returns `file_type::not_found` (`[fs.op.status]`). On both MSVC STL (Windows) and libstdc++ (Linux), when `python` genuinely does not exist (runtime never set up), `fs::is_regular_file(python, ec)` returns `false` with `ec` still set to `ERROR_FILE_NOT_FOUND`/`ERROR_PATH_NOT_FOUND` or `ENOENT`. Because line 1158 checks `ec ? " is not readable: " + ec.message() : " is missing"`, a missing runtime is reported as `" is not readable: <No such file / path not found>"` instead of `" is missing"`. The `" is missing"` branch is only reached when `python` exists as a non-regular file (for example, a directory).
- **Smallest fix:** Call `fs::status(python, ec)` directly and distinguish unknown status (`!fs::status_known(st)`, i.e. `file_type::none` such as access denied) from `file_type::not_found` / non-regular:
  ```cpp
  ec.clear();
  const fs::file_status st = fs::status(python, ec);
  if (!fs::is_regular_file(st)) {
    const std::string state = (!fs::status_known(st) && ec) ? " is not readable: " + ec.message() : " is missing";
    throw engine("the " + label + " runtime is not set up (" + python.u8string() + state + "); run the " + setup + " first");
  }
  ```

## 3. `after_effects/cep/panel.js` — PASS

- `freeMib().parse()` (`after_effects/cep/panel.js:29-33`) returns `null` on empty output, any non-digit line, or multiple lines, and returns `Number(lines[0])` only for a single numeric line.
- `-1` is produced solely at `:39` when `made.err !== 0` and `(made.err === 3 || made.err === 8)`.
- All consumers of `mem` route through `engineRed(name)` (`:90`) → `isRed(name, w, h, free)` (`:78-85`), which returns `false` at `:80` when `free === null || free === undefined` (before checking `free < 0` or dividing by 1024). Callers in `paint()` (`:94`), `render()` (`:233`), and `$("controls").onchange` (`:326-327`) all treat `null` as nothing red and emit no warning.

## 4. `engine/perf/Sampling.cpp` — PASS

- `opaque()` (`engine/perf/Sampling.cpp:76-81`) accepts alpha `>= 1.0f - 1.0f / 512.0f` instead of requiring exact `1.0f`.
- Interpolation output does not depend on input alpha on any backend called from `stageSamples` (`:237`):
  - RIFE / GIMM-VFI / BiM-VFI (`engine/perf/RifeBinding.cpp:71-84` → `framerepair/Rife.cpp:826-933`): range scan (`:829`) and wire packing (`:872`) read RGB channels `0..2` only; alpha is never sent to the worker, and decoded output sets alpha to `0.0f` (`:927`).
  - FFmpeg (`engine/perf/RifeBinding.cpp:28-40` → `framerepair/Ffmpeg.cpp:67-98`): `rgbToYuv444` reads RGB channels `0..2` only (`:71-73`), and `yuv444ToRgb` writes alpha `1.0f` (`:95`).
  - `engine/perf/Sampling.cpp:243` forces every output pixel's alpha to `1.0f` before hashing and writing to `SlotStore`.
- Truly opaque footage (`alpha == 1.0f`) is unchanged in acceptance, interpolation, output pixels, and slot keys.
