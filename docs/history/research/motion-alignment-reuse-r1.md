# Motion Alignment reuse, dependency pinning, ABI isolation, and notices — r1 (T02)

**Status:** RESEARCH DELIVERABLE. Not USER APPROVED. Not implementation. Documentation only; this is the sole changed file of this task.
**Inputs used:** `docs/design/revision-02-requirements.md`, `docs/implementation/motion-alignment-plugins-plan-r1.md` (§2.2, §2.3, T02), `docs/implementation/motion-alignment-engine-contract-r1.md` (algorithm operations only; its cut-statistic (B2) and proxy (B1) clarifications are independent of this file), the bounded EffectCraft files listed in plan §2.2, their license files, `vendor/effectcraft-effects/Cargo.toml`, and official upstream OpenCV metadata for one pinned revision. Web research is cited by URL. No host launches, builds, verification runs, installations, fresh source trees, license acceptances, code edits, or nested delegation. No system-wide or mounted-drive scans.
**Legend:** [E] inspected evidence (file + location cited). [W] upstream/web evidence (URL cited). [P] proposed decision, subject to T04 independent review and T05 user approval. [U]/BLOCKED — unverified; carries a bounded resolution and owner. Nothing here authorizes implementation.

---

## 1. Component-by-component reuse decisions

The M1 engine is native C++17 (`plugins/motion_alignment/`, plan §3.1). All EffectCraft sources are Rust; nothing can be *linked*, only reused as **semantics/ideas re-implemented in the engine**, or the pinned OpenCV implementation called directly. M1 does not modify any vendored EffectCraft file (plan §2.2).

### 1.1 Content cache / analysis identity → re-implement semantics in C++ `Cache.h` [P]

Evidence [E] `vendor/effectcraft-effects/src/analysis_cache.rs` (97 lines, whole file inspected; pinned at EffectCraft `c3131ef6ee6431cab059a981227d01b266777376`, crates/effects tree matching fork base `ff41f29c…` per `vendor/effectcraft-effects/Cargo.toml` header):
- Lookup compares the **full owned source text** (`e.json.as_ref() == json`, line ~26), never a hash alone; FNV (`fnv`, lines 20–25) is only the opaque key emitted to consumers.
- Values are immutable `Arc<T>` clones; a concurrent renderer may have filled the entry while this one parsed (duplicate-fill re-check, lines 33–36).
- Poison-tolerant lock (`lock().unwrap_or_else(|e| e.into_inner())`).
- Nine-entry bound with clear-on-overflow (`if m.len() > 8 { m.clear(); }`).

Decision [P]: `engine/Cache.h` re-implements exactly these semantics in C++: full serialized-content comparison for lookup (FNV or any hash is a hint only, never identity), immutable shared parsed entries, poison-tolerant mutex, a two-entry bound per plan §3.5 (more restrictive than EffectCraft's nine; that is fine — the plan fixes two). This is a small new implementation (~60 lines), not a port. The plan §3.5 rule is respected: FNV is never proof of identity.

### 1.2 Warp / remap sampling → call OpenCV `cv::remap` directly; EffectCraft warp semantics recorded but NOT reused for M1 output [P]

Evidence [E]:
- `/home/npittas/.cargo/git/checkouts/effectcraft-94cd5c2ee1a609f7/1fc85a0/crates/raster/src/warp.rs` (657 lines inspected; symbols: `Sampling::{Bilinear,Bicubic}`, `WarpOpts`, `sample_bilinear`, `sample_bicubic`, `composite_warp_impl`, `resample` with box pre-filter). It samples **f32 premultiplied RGBA** images with explicit pixel-center coordinates, clamped sampling, and no reflect border mode.
- `vendor/effectcraft-gpu/src/shaders/fx_distort.wgsl` (header inspected; note: the plan §2.2 name `shaders/fx_warp.wgsl` does **not exist** in the vendored tree — the actual GPU warp shader surfaces are `fx_distort.wgsl` and the CPU dispatch `vendor/effectcraft-gpu/src/fx_warp.rs`, 502 lines, containing `warp()`, `stabilize_frame()` and workgroup-size-16×16 dispatch infrastructure). All are WGSL/wgpu — a different execution model from the engine.

Decision [P]: the engine calls `cv::remap(donor, out, x+fx, y+fy, cv::INTER_LINEAR, cv::BORDER_REFLECT_101)` per the contract §6 [E repair.py L46–50], with the flow-upscale resize flag pinned to bilinear (contract B5). EffectCraft's premultiplied bilinear sampler is **not** used for reconstruction output; premultiplied blend and boundary straight↔premultiplied conversion are engine code per plan §3.4. EffectCraft warp semantics are recorded only as prior-art for review, not as a linking or parity target.

### 1.3 Analysis cache identity, persistence → new small C++ implementation [P]

Persistence is engine-own `MA1` ASCII via locale-independent `std::to_chars` (contract §9; plan §3.5). No EffectCraft or other third-party persistence component is reused. Cache key/identity per component:
- Analysis record identity: full serialized `MA1` content + algorithm/OpenCV version + all invalidation keys listed in contract §9 (content/topology identity via full comparison, frame range, fps rational, time origin, geometry/proxy/view, color interpretation).
- EffectCraft's `warp_stab.rs` pattern of a separate *analysis* and *analysis-key* parameter [E, `ANALYSIS`/`ANALYSIS_KEY` consts, warp_stab.rs L45–46] maps directly to the Nuke hidden multiline knob holding the bytes plus derived keyable knobs — reuse of the *pattern*, nothing more.

### 1.4 EffectCraft block flow vs OpenCV DIS MEDIUM — no substitution [P, binding]

Evidence [E] `crates/raster/src/flow.rs` (383 lines inspected; `block_flow`, `block_flow_window`, `sad`, `luma_pair`, `Flow::at`): hierarchical SAD block matching with sub-pixel parabola fitting and vector median filtering — a completely different estimator from DIS (dense inverse search with patch inverse-search + variational refinement [W] https://docs.opencv.org/4.12.0/javadoc/org/opencv/video/DISOpticalFlow.html).

Decision [P, restating plan §2.2]: the engine calls the pinned OpenCV `cv::DISOpticalFlow::create(DISOPTICAL_FLOW_PRESET_MEDIUM)` implementation directly. EffectCraft block flow is not a validated DIS replacement and must not silently replace it, any border behavior, or any blend arithmetic. Any future substitution requires deterministic quality/parity evidence and independent approval (plan T02 FAIL clause).

### 1.5 Component decision summary

| Component | Decision | Exact reused source | Integration surface |
|---|---|---|---|
| Content cache / identity | Re-implement semantics in `engine/Cache.h` | `analysis_cache.rs` (ideas) | C++ engine code; MIT OR Apache-2.0 attribution if text copied |
| Warp/remap | Call `cv::remap` INTER_LINEAR REFLECT_101 | OpenCV imgproc | Engine calls OpenCV; no EffectCraft code |
| Optical flow | Call `cv::DISOpticalFlow` PRESET_MEDIUM | OpenCV video | Engine calls OpenCV; no substitution |
| Persistence | New `MA1` writer/reader, `std::to_chars` | none | Engine code |
| GPU warp dispatch (`fx_warp.rs`/wgsl) | Not used in M1 | — | none (M1 is CPU single-thread) |

---

## 2. Pinned dependency: OpenCV

### 2.1 Pin [P]

- **Pinned revision: OpenCV tag `4.12.0`** [W] https://github.com/opencv/opencv/releases/tag/4.12.0 (published 2025-07-02; the current 4.x stable summer-2025 release [W] https://opencv.org/opencv-4-12-0-is-now-available/). Build from the official tagged source archive or a git checkout of exactly tag `4.12.0`; the build manifest must record the source tarball SHA-256 and the tag commit. No `master` builds, no distro packages.
- **Rationale:** DISOpticalFlow with PRESET_MEDIUM is present and API-stable in 4.x [W doc link above]; 4.12.0 is the newest tagged 4.x release, minimizing both staleness and unknown churn of an untagged 5.x (5.1.0 exists on Maven [W] but is a new major line with unreviewed API/ABI — out of scope).

### 2.2 Licenses and notices [W]

- OpenCV 4.x is licensed **Apache License 2.0** [W] https://github.com/opencv/opencv/blob/master/LICENSE (also recorded for the 4.12.0 artifact on Maven [W]). **But not all redistributed files are Apache-2.0**: several modules carry per-file licenses — notably the 3-clause BSD license in `modules/imgproc/src/{resize,imgwarp,smooth.dispatch,morph.dispatch,distransform}.cpp` and the Intel license in `modules/video/src/ecc.cpp` / `modules/imgproc/src/shapedescr.cpp` [W third-party reproduction, e.g. https://exosolutions.nl/apps/easydart/licenties/opencv-LICENSE.txt]. OpenCV's own `LICENSE` file aggregates the copyright block (Intel, Willow Garage, NVIDIA, AMD, Itseez, OpenCV Foundation, others) and these per-file agreements; it contains **no separate NOTICE file**.
- **Redistribution obligations for the plug-in packages [P]:** ship the unmodified upstream `LICENSE` file (Apache-2.0 text + OpenCV copyright block + the BSD/Intel per-file agreements) plus the Apache-2.0 appendix notice text, in each Linux bundle and beside each Windows DLL. Apache-2.0 additionally requires stating significant changes (none are made — unmodified pinned build) and, for the BSD files, the binary-redistribution notice in documentation. No endorsement use.
- EffectCraft license evidence [E]: `licenses/effectcraft-c20c1f15-LICENSE-MIT` (Copyright (c) 2026 ArtCraft Team and the EffectCraft contributors) and `licenses/effectcraft-c20c1f15-LICENSE-APACHE` — dual **MIT OR Apache-2.0**; `vendor/effectcraft-effects/Cargo.toml` `license = "MIT OR Apache-2.0"`, vendored from `github.com/storytold/effectcraft` (raster deps pinned to `github.com/NickPittas/effectcraft.git` rev `1fc85a0ab5a538a7b7cc44fce59fafd235237a05`). Since M1 links no Rust code, the notice obligation applies only if EffectCraft-derived text is copied into engine files [P]: attribute under the MIT notice in that case. Bundled notice files already exist in `licenses/`.

### 2.3 Minimal module set and transitive dependencies [P, exact build metadata to be re-verified at T06 against the pinned tree]

Engine needs only:
- `core` — `cv::Mat`, `GaussianBlur` backend, arithmetic.
- `imgproc` — `remap`, `resize`, `GaussianBlur`, `Laplacian`.
- `video` — `DISOpticalFlow` (`modules/video/src/dis_flow.cpp`, `variational_refinement.cpp` [W source layout per OpenCV repo structure at the pinned tag]).

CMake configure (exact flags; command re-run and re-verified by T06 against the actual pinned `CMakeLists.txt`):

```sh
cmake -S <opencv-4.12.0-src> -B build/opencv-4.12.0-<os> \
  -DBUILD_LIST=core,imgproc,video \
  -DCMAKE_BUILD_TYPE=Release \
  -DWITH_OPENCL=OFF            # plan §3.4: no OpenCL
  -DWITH_IPP=OFF               # remove Intel IPP CPU-dispatch variance (determinism/cross-CPU)
  -DWITH_ITT=OFF               # no ittnotify 3rdparty
  -DWITH_TBB=OFF -DWITH_OPENMP=OFF  # single-thread engine scheduling; cv::setNumThreads(1)
  -DWITH_EIGEN=OFF -DWITH_OPENEXR=OFF -DWITH_JPEG=OFF -DWITH_PNG=OFF -DWITH_WEBP=OFF \
  -DWITH_FFMPEG=OFF -DWITH_GSTREAMER=OFF -DWITH_V4L=OFF -DWITH_1394=OFF -DWITH_WIN32UI=OFF -DWITH_GTK=OFF \
  -DBUILD_TESTS=OFF -DBUILD_PERF_TESTS=OFF -DBUILD_EXAMPLES=OFF -DBUILD_APPS=OFF \
  -DBUILD_opencv_apps=OFF -DBUILD_JAVA=OFF -DBUILD_opencv_python3=OFF -DBUILD_opencv_python2=OFF \
  -DBUILD_SHARED_LIBS=ON \
  -DCPU_BASELINE=REQUIRE_NONE_VARIANCE  # placeholder: final baseline/dispatch pin decided at T06 (see [U] D2)
```

- **Transitive dependencies [P]:** with the flags above, `core`+`imgproc`+`video` require **no external third-party libraries**. Bundled 3rdparty that can still appear: `carotene` (aarch64 Linux HAL only; Apache-2.0, inside the OpenCV source) and `zlib` (only pulled when image/video I/O is enabled — off here). Exact bundled set is confirmed by inspecting the pinned tag's `3rdparty/` and the configure summary at T06; anything not predicted here is a finding for review, not silently accepted.
- **Determinism settings:** `WITH_IPP=OFF` (IPP dispatch differs per CPU model and can change floating results), `WITH_OPENCL=OFF`, single-thread (`cv::setNumThreads(1)`, engine never enables OpenCV parallel loops) per plan §3.4. MSVC `/fp:strict`, GCC `-fno-fast-math -ffp-contract=off` on engine translation units; apply the same to the OpenCV build so flow/remap arithmetic is strict on both platforms.
- **CPU dispatch [U] D2:** the exact `CPU_BASELINE`/`CPU_DISPATCH` pin for x86-64 (e.g. baseline SSE3 + no dispatch vs AVX2) is not fixed here; the choice trades determinism-per-build against speed. Owner: T06 implementer selects and records one pin, both platforms identical; DONE = recorded flags + configure summary in the dependency manifest; FAIL = dispatch enabled only on one platform or left at defaults undocumented.

### 2.4 Static vs shared [P]

Build **shared** OpenCV libs (`.so`/`.dll`) carried privately beside the plug-in (plan §4). Static linking everything into the plug-in binary is the alternative that eliminates runtime symbol collision risk entirely; it is acceptable but makes the export surface (only host entry points) harder to audit. Decision: shared private libs first; if T06/T11 evidence shows an unresolvable symbol collision, the bounded fallback is static-linking OpenCV into the plug-in with `-fvisibility=hidden`/`.def` exports limited to host entry points. This is a named fallback, not a scope change.

---

## 3. ABI isolation and private packaging per platform

### 3.1 Package layout [P]

```text
Linux   ~/.nuke/ShiftloomMotionAlign/            (or any NUKE_PATH dir)
        ShiftloomMotionAlignNuke17_1.so          (only DDImage/host symbols imported; export map)
        libopencv_core.so / libopencv_imgproc.so / libopencv_video.so   (private)
        NOTICE + LICENSE files
Windows ~/.nuke/ShiftloomMotionAlign/
        ShiftloomMotionAlignNuke17_1.dll         (only host entry points exported via .def/.lib)
        ShiftloomMotionAlignNuke17_1.dll.dependencies/  (private opencv_*.dll + vc runtime policy, see 3.3)
        NOTICE + LICENSE files
```

- **Linux [P]:** plug-in and private OpenCV `.so`s carry `RUNPATH=$ORIGIN` (linker `-Wl,-rpath,'$ORIGIN'`, and `$ORIGIN` on the private OpenCV libs for their own deps). A version-script **export map** on the plug-in exports only the mandatory host entry points (the DDImage plugin-load symbol used by Nuke's plugin loader); all engine/OpenCV symbols hidden. No `LD_LIBRARY_PATH`, no installation into `/usr/local`, no global OpenCV, no symbol interposition with Nuke or other plug-ins (plan §4). Precedent: bundling dependent libs beside the plug-in and `$ORIGIN`/home-dir-relative lookup is the established community solution [W] https://community.foundry.com/discuss/post/898845 and [W] https://www.mail-archive.com/nuke-dev@support.thefoundry.co.uk/msg01784.html ("put your dependent libraries in your plugin Bundle … load them dynamically if at all possible").
- **Windows [P]:** DLL default dependent-DLL search does **not** include the plug-in's own directory when Nuke loads it from a plugin path, so one of (decided at T06 against real load behavior): (a) `SetDllDirectory`/`AddDllDirectory` from the plugin-load hook before OpenCV first use; (b) delay-loaded OpenCV DLLs resolved via `SetDllDirectory`; or (c) static-link fallback of §2.4. Private side-by-side folder per plan §4. Exports limited via `.def`. CRT: the plug-in and private OpenCV DLLs must be built with the same VS2022 `vc143` toolset (14.44.35207 per plan §2.3) and link the matching redistributable CRT version; redist terms permit shipping Microsoft's VC++ redistributable installer/merge modules — this is verified against the actual installed CRT at T06 rather than assumed [U] D3.

### 3.2 Collision elimination obligations [P]

At T06/T10, for each package: enumerate exported symbols (`nm -D --defined-only` Linux; `dumpbin /exports` Windows) and confirm the only exports are host entry points; enumerate imported symbols of Nuke's `libDDImage.so`/`DDImage.lib` relevant to the plug-in and confirm no OpenCV/engine symbol shares a name (no `cv::*` or engine symbols exported). Nuke 17.1's own dependency set is not inspected beyond this bounded comparison — a broader host-dependency audit stays out of scope unless a load failure names one.

### 3.3 Nuke NDK discovery / mandatory registration [P]

- Discovery: `find_package(Nuke REQUIRED)` via the installed `cmake/NukeConfig.cmake` at `NUKE_ROOT` (`/opt/Nuke17.1v1` local, `C:/Program Files/Nuke17.1v2` Kamino-3), giving the `Nuke::NDK` target [W] https://erwanleroy.com/intro-to-writing-nuke-c-plugins-a-k-a-the-ndk-part-1-intro-compiling/ quoting the NDK README; matches the plan §2.3 inventory [E].
- Mandatory registration is **not hidden**: the plug-in must be placed in `~/.nuke` or the NUKE plugin path to load at all [W] Foundry Appendix A pages (linux/windows, latest: https://learn.foundry.com/nuke/developers/latest/NDKDevGuide/appendixa/linux.html — "should either be placed in your ~/.nuke directory, or a location in your NUKE plug-in path"), and the class registration happens through the NDK static op description compiled into the `.so`/`.dll` (T03 contract freezes the exact `Op`/`Iop` description call sequence). The deployment path requirement and the static description are both mandatory parts of the T03 contract, not optional packaging.
- Linux compiler: "Use GCC 11.2.1 or compatible and enable `_GLIBCXX_USE_CXX11_ABI=1` … C++17 … NUKE is built on RockyLinux 8.6 using GCC 11.2.1, we ship and link against a GCC 11.2.1 standard library at runtime" [W] same linux.html page. Local GCC 16.2.1 therefore needs the T06 qualification probe (plan T06, §2.3): compile an unmodified NDK example with C++17 and ABI=1; unresolved `abi:cxx11` symbols are the documented failure signature [W linux.html ABI issues section]. **GCC 16.2.1 compatibility is an unqualified unknown, not an assumption** [U] D1 — owner T06 implementer; FAIL = probe does not link cleanly and the Linux row is recorded blocked pending GCC 11.2.1 provisioning.
- Windows: "plugins will need to be built with Microsoft Visual Studio 2022 … Beware of Windows Updates changing the installed CRT runtime" [W] https://learn.foundry.com/nuke/developers/17.0/NDKDevGuide/appendixa/windows.html (17.0 guide text; the 17.1 equivalent shipped in the installed Documentation is the T03/verify source, not this URL alone).

### 3.4 GCC qualification vs VS2022 — separate platform gates [P]

- **Linux qualification [U] D1** is a *compile/link/unresolved-symbol* question (§3.3 probe). Runtime equivalence across minor releases (v1/v2/v3) is **not** inferred from the shared `Ndk_ABI_17_1_1` tag (plan §2.3); each minor is a separate real-host verification row (T13).
- **Windows** uses the documented VS2022 requirement directly; no GCC question exists there. CRT/dependency behavior is the Windows-specific unknown [U] D3.

### 3.5 Repeatability expectations [P]

- **Same build, same platform:** byte-identical `MA1` records and byte-identical rendered output across repeated runs and separate processes (plan T08/T12 acceptance). This is achievable given strict FP flags, IPP/OpenCL off, single-thread, and stable candidate ordering (contract §2/§6 stable ties).
- **Cross-platform (Linux vs Windows) tolerance:** byte-identical pixels are **not** required and not claimed; GCC and MSVC differ in libm (`GaussianBlur`, `Laplacian` internal math) even under strict FP. Required parity is: identical automatic decisions, donor indices, method flags, blend weights to the persisted precision, and residuals within a tolerance T01/T04 must set explicitly [U] D4 (owner: planner/T01 reviewer fixes the numeric cross-platform residual tolerance before T14 comparison). The plan T14 wording "matches Mustafar v2 decisions/output under the T01 precision contract" is read as decision parity + tolerance-bounded pixel comparison, not byte equality; if the user wants byte equality, it requires a single numerical library (e.g. build OpenCV against one cross-platform math source) and is a new scope decision needing user approval [P].

---

## 4. Named future verification checks (deferred — no run happens now; owners and commands stated separately from any observation)

| # | Check | Exact command/inspection | Owner / gate | DONE | FAIL |
|---|---|---|---|---|---|
| V1 | OpenCV pin reproducibility | Configure per §2.3 against tagged 4.12.0 source; record tarball SHA-256, tag commit, full configure summary (build info) into `plugins/motion_alignment/cmake/` manifest | T06 implementer | Manifest + summary recorded | Any flag default undocumented |
| V2 | GCC 16.2.1 NDK probe | Compile unmodified shipped NDK example, C++17, `_GLIBCXX_USE_CXX11_ABI=1`; `nm -D --undefined-only` inspect unresolved NDK symbols | T06 implementer | Clean link, or Linux row explicitly BLOCKED | `abi:cxx11` unresolved symbols treated as passable |
| V3 | Export surface audit | `nm -D --defined-only <plugin>.so`; `dumpbin /exports <plugin>.dll`; compare against host entry points only | T06/T10 implementer; T11 reviewer | Only host entry points exported | Any `cv::*`/engine symbol exported |
| V4 | Private dependency resolution | `readelf -d <plugin>.so` (RUNPATH `$ORIGIN`), `ldd <plugin>.so` resolves all libs privately; Windows: `dumpbin /dependents`, real Nuke load check deferred to T14 | T06/T10 | All deps resolve from bundle; no env-var dependence | Missing RUNPATH / system-path resolution |
| V5 | Notices shipped | Bundle contains unmodified OpenCV LICENSE + Apache-2.0 notice text + EffectCraft attribution if text copied | T06/T10; T11 reviewer | Present and unmodified | Missing or altered notices |
| V6 | DIS determinism spot evidence | Repeat-run CLI byte-identical `MA1` + output hash, per T12 | T12 verification worker | Byte-identical | Any run-to-run difference |
| V7 | Cross-platform decision parity | Compare Linux/WINDOWS `MA1` records + outputs under D4 tolerance | T14 verification worker; T01/T04 own D4 value | Decisions identical, residuals within D4 | Decision mismatch or undefined D4 |

## 5. Unverified items inventory (each: bounded owner, resolution, pass/fail)

| ID | Item | Status | Owner | Resolution / evidence needed | DONE | FAIL |
|---|---|---|---|---|---|---|
| D1 | GCC 16.2.1 (and distro-patched libstdc++) compatibility with NDK GCC 11.2.1/ABI=1 | [U] — documented requirement is "11.2.1 or compatible" [W linux.html]; compatibility unproven | T06 implementer | V2 probe evidence | Probe links clean or row BLOCKED explicitly | Assuming compatibility without probe |
| D2 | Exact CPU_BASELINE/CPU_DISPATCH pin (x86-64) | [U] — trade-off decision, not research fact | T06 implementer | Recorded pin, identical both platforms | Pin documented in manifest | Asymmetric or default-undocumented dispatch |
| D3 | Windows CRT shipping form (redistributable vs app-local vs assume-host) | [U] — redist terms permit shipping, but exact installed CRT on Kamino-3 unverified | T06 implementer | `dumpbin /dependents` + installed-CRT check record | Named mechanism + evidence | Silently assuming Nuke provides the CRT for private DLLs |
| D4 | Numeric cross-platform residual/parity tolerance | [U] — no threshold exists yet | Planner/T01 reviewer | Numeric tolerance written into T01 revision before T14 | Frozen value + derivation | Comparing platforms without a defined tolerance |
| D5 | Windows private-DLL resolution mechanism (SetDllDirectory vs delay-load vs static) | [U] — chosen against real load behavior | T06/T10 implementer | V4 record naming the mechanism | Mechanism documented and exercised in T14 | Relying on default DLL search order |
| D6 | Exact bundled 3rdparty set of the pinned OpenCV build (carotene/zlib/ittnotify) | [U] — predicted from flags; confirm against actual configure summary | T06 implementer | Configure summary listing 3rdparty | Matches §2.3 prediction or manifest lists delta | Shipping unlisted bundled code without notice check |
| D7 | OpenCV 5.x / newer 4.x upgrade path | Out of scope for M1; pinned 4.12.0 | Planner (future revision) | — | — | Auto-floating the pin |

## 6. PASS/FAIL summary

**PASS (this deliverable):** every selected component has an exact source/version/license and an integration surface (§1, §2); DIS-vs-block-flow non-substitution is stated with source evidence (§1.4); OpenCV is pinned to tagged 4.12.0 with flags, strict-FP/determinism settings, and an explicit T06 re-verification boundary (§2.3); Linux/Windows private isolation designs and export rules are specified (§3); redistribution notices are named with their obligations (§2.2); Nuke NDK discovery and mandatory plugin-path registration are documented without hiding either (§3.3); GCC-vs-vc143 gates and repeatability/cross-platform tolerance expectations are separated (§3.4–3.5); all future binary checks are named with owners and DONE/FAIL (§4–§5). No host SDK files are proposed for redistribution.

**FAIL-guarded explicit unknowns:** D1–D7 above; none is treated as proven. Each blocks only its named package/platform decision and returns for bounded research per the plan T02 FAIL clause; none blocks the offline engine decisions of T01 or the T03 NDK contract work.

**Remaining gates:** T03 (Nuke 17.1 exact API/async/minor contract) → T04 independent review of r1 + T01–T03 → T05 explicit user approval → T06 dependency/toolchain qualification, where V1–V7 observations are actually made.
