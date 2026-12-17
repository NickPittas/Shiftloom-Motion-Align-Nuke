# VFI final review round 3

- **Role:** independent reviewer, final review round 3 (source-only; no builds, app runs, tests, or code edits)
- **Reviewed commits:**
  - `2c58efee3667fdbc265a3a6eee0cb828390e35c4` (`framerepair/Rife.cpp`)
  - `f47ef501dbcc5c1c0edac26bb9ccca3e719fdd4c` (`engine/perf/Sampling.cpp`)
  - `48378deb306dd9bb9c88503aad5cc96e093cd763` (`engine/perf/Sampling.cpp`)
- **Background references:** `docs/notes/vfi-final-review-r2.md`, `docs/notes/vfi-rife-opaque-debug.md`
- **Overall verdict:** 2 PASS (`2c58efe`, `f47ef50`), 1 BLOCKING FINDING (`48378de`)

---

## 1. `2c58efe` (`framerepair/Rife.cpp`) — PASS

- **Checked:** `framerepair/Rife.cpp:1156-1161` under ISO C++17 (`CMakeLists.txt:20`, `fs = std::filesystem` at `:29`).
- `ec.clear()` precedes `const fs::file_status pythonStatus = fs::status(python, ec);`.
  - **Missing venv python** (`ENOENT`/`ENOTDIR` on libstdc++, `ERROR_FILE_NOT_FOUND`/`ERROR_PATH_NOT_FOUND` etc. on MSVC STL): `fs::status(python, ec)` returns `file_status(file_type::not_found)` (even while setting `ec`). `fs::is_regular_file(pythonStatus)` is `false` and `fs::status_known(pythonStatus)` is `true` (`file_type::not_found != file_type::none`), so `!fs::status_known(pythonStatus)` is `false` and `state` is `" is missing"`.
  - **Filesystem error** (e.g. `EACCES` / `ERROR_ACCESS_DENIED`): `fs::status(python, ec)` sets `ec` and returns `file_status(file_type::none)`. `fs::is_regular_file(pythonStatus)` is `false`, `fs::status_known(pythonStatus)` is `false`, and `ec` is set, so `state` is `" is not readable: " + ec.message()`.
  - **Existing non-regular file** (e.g. directory): `status` clears `ec` and returns `file_type::directory`, so `status_known` is `true` and `state` is `" is missing"`.
  - **Existing regular file** (or symlink to one): `fs::is_regular_file(pythonStatus)` is `true` and execution proceeds.

---

## 2. `f47ef50` (`engine/perf/Sampling.cpp`) — PASS

- **Checked:** `engine/perf/Sampling.cpp:223-227, 243-249`.
- `a->picture.alpha != b->picture.alpha` is already refused at `:224-225`, so both donors share the same `Alpha` kind at `:226`.
- `:226-227` refuses non-opaque donors only when `a->picture.alpha == Alpha::Straight`; `Alpha::Premultiplied` and `Alpha::None` donors are accepted.
- `:245-249` sets output alpha to `1.0f` for `Alpha::None`, and to `static_cast<float>((1.0 - fraction) * a->picture.rgba[i] + fraction * b->picture.rgba[i])` otherwise. Both donor pictures are verified `wellFormed()` in `readFrame` (`engine/perf/Images.cpp:28`) and matched in `width`/`height` against `image.rgba.size() == pixels * 4` (`Sampling.cpp:223, 241`), so indexing is in bounds. For opaque donors (`1.0f` and `1.0f`), `(1.0 - fraction) * 1.0 + fraction * 1.0` casts to exact `1.0f` for all `fraction` in `(0, 1)`.

---

## 3. `48378de` (`engine/perf/Sampling.cpp`) — BLOCKING FINDING

- **Location:** `engine/perf/Sampling.cpp:246-254` (interacting with `engine/perf/Sampling.cpp:265`, `engine/perf/Reconstruction.cpp:166-172`, `after_effects_ma2/MotionAlign2AE.cpp:3625-3661, 3780-3782`, and `nuke/MotionAlignNuke.cpp:1713-1737, 1913-1920`).
- **What passes:**
  - `s.key` (`:258`), `s.payloadSha256` (`:259`), and `store.put` (`:271`) are computed/written after the loop from the final `image.rgba` bytes, so digests and slot keys stay consistent.
  - For fully opaque footage (`al == 1.0f`), `image.rgba[c] / 1.0f` is bit-identical to `image.rgba[c]`, so opaque results are unchanged.
- **What breaks (round-trip fails for non-opaque `Alpha::Premultiplied` donors on BOTH hosts):**
  1. **After Effects / `perf::render` fast path (`engine/perf/Reconstruction.cpp:166-172`):** Every sampled recipe has `recipe.method == 0` (`engine/perf/Analysis.cpp:358, 362`). When `perf::render` loads a `Between` slot (`Reconstruction.cpp:131-149`), `donor[0]` receives `synthesized` with `alpha = slot.alpha` (`Alpha::Straight`) and the un-premultiplied RGB written by `48378de`. In After Effects every frame has `isFormatGrid() == true` (`originX == 0 && originY == 0 && width == formatWidth && height == formatHeight`, `MotionAlign2AE.cpp:1704-1709`), so whenever `s.sourceFormat` is true or Source and Target have the same resolution, `Reconstruction.cpp:167-172` takes the early bit-copy return and **skips `associatedOnFormat(donor[0])` (`:50, :196`) completely**. `perf::render` therefore returns `out.alpha == Alpha::Straight` with un-premultiplied RGB. `MotionAlign2AE.cpp:3782` passes `result` straight to `writeOutput` (`:3625-3661`), which ignores `pic.alpha` and copies `s[0..3]` verbatim into After Effects' premultiplied `PF_EffectWorld`. Consequently, for any semi-transparent pixel (`0 < al < 1`) in a same-size or `sourceFormat` AE render, `Between` rows output un-premultiplied RGB (boosted by `1/al`), while `Direct` rows (`Alpha::Premultiplied`) and resized `Between` rows (which do run `associatedOnFormat`) output premultiplied RGB.
  2. **Nuke render path (`nuke/MotionAlignNuke.cpp:1713-1737, 1913-1920`):** Nuke supplies RGBA Source frames as `Alpha::Premultiplied` (`nuke/MotionAlignNuke.cpp:880`, `nuke/FollowNuke.cpp:369`), so `48378de` divides their RGB by `al` when saving the slot. At render time, `nuke/MotionAlignNuke.cpp:1713-1737` reads the raw float slot payload directly from disk into `e.donor[0].rgba` (flipping row order only), sets `e.kind = OptionKind::Direct`, and outputs those floats through `renderDecision` (`engine/Reconstruction.cpp:547, 585`) to Nuke's output `Row` without ever inspecting `slot.alpha` or multiplying RGB by alpha. Every RGBA `Between` row with partial alpha (`0 < al < 1`) therefore outputs un-premultiplied RGB into Nuke's premultiplied pipeline, while `Direct` rows stay premultiplied.
- **Smallest fix:** Keep premultiplied interpolated RGB premultiplied in the slot instead of un-premultiplying and relying on consumers to re-premultiply:
  1. In `engine/perf/Sampling.cpp:246-254`, remove the `premultiplied` un-premultiplication division (keep only the alpha blend from `f47ef50`).
  2. In `engine/perf/Sampling.cpp:265`, preserve the donor's alpha kind: `s.alpha = a->picture.alpha;` (so `Alpha::Premultiplied` donors save as `Alpha::Premultiplied`, `Alpha::Straight` as `Alpha::Straight`, `Alpha::None` as `Alpha::None`).
  3. In `engine/perf/Analysis.cpp:427`, accept `Alpha::Premultiplied`:
     ```cpp
     if (s.alpha > Alpha::Premultiplied) refuse("the slot names an unknown alpha");
     ```
  This round-trips premultiplied RGB through `Reconstruction.cpp:167-172` (fast path bit-copy), `Reconstruction.cpp:50, 196` (`associatedOnFormat` sets `k = 1.0f`, avoiding double-premultiplication), `MotionAlign2AE.cpp:3625-3661`, and `nuke/MotionAlignNuke.cpp:1713-1737`, preserves backward compatibility with existing saved records (`0`/`1` remain valid), remains byte-identical for opaque footage, and avoids precision loss / division blow-up on small alpha.
