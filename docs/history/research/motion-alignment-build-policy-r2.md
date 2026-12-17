# Motion Alignment M1 dependency contract addendum — build policy r2 (finding 7, pre-T04)

**Status:** RESEARCH DELIVERABLE. Not USER APPROVED. Not implementation. Documentation only; this is the sole changed file of this task. This addendum does not derive tolerances, does not claim empirical parity, and does not approve the plan; T04 alone owns the parity protocol.
**Requested by:** independent plan-r2 review, finding 7 bullet 2 — "Have a bounded research/solution-review gate select the supported flags and private resolution strategy, including exact fallback criteria, before packaging implementation. Verify recorded loader paths for the actual libraries in each host… Record effective compiler flags for engine and dependency, and authoritative CRT/version evidence beyond a DLL name."
**Inputs used:** `docs/design/revision-02-requirements.md`, `docs/research/motion-alignment-reuse-r1.md` (§2–§5, cited below as r1), `docs/implementation/motion-alignment-plugins-plan-r2.md` (T04, T07–T09, D1–D7 table), `docs/reviews/motion-alignment-plugins-plan-r2-review.md` (finding 7). Upstream evidence, cited by URL: OpenCV tag `4.12.0` `cmake/OpenCVCompilerOptimizations.cmake` [W1]; Microsoft `/fp` documentation [W2]; Microsoft "Redistribute Visual C++ Files" [W3]; Microsoft "Dynamic-link library search order" [W4]. No builds, installs, probes, app/GUI/media runs, host launches, package installs, code edits beyond this file, git commits, or nested agents. No system-wide or mounted-drive searches; no symlinks followed. No wait exceeded 15 s.
**Legend:** [E] workspace evidence (file + location). [W] upstream/web evidence (URL cited). [P] documented decision of this addendum, binding for T07–T09 unless a named FAIL triggers its named fallback and review gate. [U] unverified; carries owner, evidence needed, and DONE/FAIL. Nothing here authorizes implementation or runtime claims.

---

## 1. Decision summary

| # | Decision | Where |
|---|---|---|
| DP1 | OpenCV pinned to official tag `4.12.0`, modules `core,imgproc,video`, shared build on Linux, static-linked on Windows (fallbacks named in §7) | §2, §7 |
| DP2 | x86-64 CPU policy: `-DCPU_BASELINE=SSE2 -DCPU_DISPATCH=""`, identical on both OS; no dispatched code paths, no FMA3 generation from dispatch, no runtime CPU-feature-dependent arithmetic paths | §3 |
| DP3 | Compiler/FP policy: GCC/Clang `-fno-fast-math -ffp-contract=off`; MSVC `/fp:strict`; identical flags applied to the OpenCV dependency build and the engine TUs on each platform | §4 |
| DP4 | Threading: `WITH_TBB=OFF`, `WITH_OPENMP=OFF` (plan list), engine calls `cv::setNumThreads(1)`; no other parallel framework flag invented | §5 |
| DP5 | Linux resolution: private `.so` beside plug-in, `RUNPATH=$ORIGIN` on plug-in **and** `-DCMAKE_INSTALL_RPATH` on the OpenCV install; Windows resolution: OpenCV static-linked into the single plug-in DLL; no global search-state mutation anywhere | §7 |
| DP6 | CRT: engine and OpenCV (its static objects) link dynamic CRT `/MD`; CRT obligations resolved per Microsoft REDIST/app-local rules with authoritative registry+module-path evidence, not DLL-name assumptions | §8 |
| DP7 | Manifests record source prefix vs install prefix, hashes, effective flags, generated CPU definitions, and exports; actual loaded absolute module paths (or static-link equivalent) recorded at host-verification time, not inferred | §9, §10 |
| DP8 | What still legitimately varies across platforms is enumerated (§6) so T04 can derive tolerances from a frozen arithmetic graph (§11 handoff) | §6, §11 |

---

## 2. Pinned source, prefixes, and build modes

### 2.1 Pin
- Tag `4.12.0` of `github.com/opencv/opencv` [r1 §2.1, https://github.com/opencv/opencv/releases/tag/4.12.0]. The exact tag commit SHA is a value **recorded at T07** (owner: Implementer D; DONE: SHA-256 of the source tarball and the tag commit hash both present in the dependency manifest; FAIL: either absent or mismatching the user-supplied `OPENCV_4_12_0_SRC`). [U-B1]
- Modules: `-DBUILD_LIST=core,imgproc,video` (plan T07, r1 §2.3). No distro packages, no `master`.

### 2.2 Source prefix vs install prefix [P]
- `OPENCV_4_12_0_SRC` = the **source prefix**: the extracted/tagged source tree; consumed read-only as `-S` input. It is never an include/link target for the engine or the plug-in.
- `OPENCV_PREFIX` = the **install prefix**: `cmake --install … --prefix "$OPENCV_PREFIX"` (plan T07). Headers come from `$OPENCV_PREFIX/include/opencv4`, link libraries and the CMake package from `$OPENCV_PREFIX/lib`. `OPENCV_CMAKE_DIR` = the OpenCV CMake package directory **inside the install tree** (`$OPENCV_PREFIX/lib/cmake/opencv4` on both OS is the upstream layout; its exact existence is confirmed at T07 before recording, DONE: recorded path exists and contains `OpenCVConfig.cmake`; FAIL: engine configured against the source tree instead). [U-B2]
- The r2 review found "the OpenCV source/prefix being both a supplied input and an output" ambiguous: resolved here — source prefix is an input only; the install prefix and the build directory are T07/T09 outputs recorded in the manifest. Nothing is ever installed into the source tree.

### 2.3 Build modes
- Linux: `BUILD_SHARED_LIBS=ON` (plan T07) → private `libopencv_{core,imgproc,video}.so.4.12.0` carried beside the plug-in (DP5).
- Windows: `BUILD_SHARED_LIBS=OFF` (static), chosen as the **primary** Windows strategy for DP5 reasons (§7.2). The static `.lib` set is linked into the single plug-in DLL; no `opencv_*.dll` ships.
- Mode change on either OS (shared↔static) is a named fallback (§7) and returns to the independent reviewer before adoption.

---

## 3. x86-64 CPU baseline/dispatch decision [DP2]

### 3.1 The pin
`-DCPU_BASELINE=SSE2 -DCPU_DISPATCH=""` on both Linux and Windows (plan T07/T09 wording; r1's `REQUIRE_NONE_VARIANCE` placeholder is void per plan §2.3).

### 3.2 What the pinned OpenCV source says these values do [W1]
From `cmake/OpenCVCompilerOptimizations.cmake` at tag `4.12.0`:
- `SSE2` is an x86-64 known optimization; `CPU_SSE2_IMPLIES "SSE"`; on x86-64 SSE is marked "always available on 64-bit CPUs". For GCC/Clang, `CPU_SSE2_FLAGS_ON="-msse2"`; for MSVC x86-64, SSE/SSE2 are already default (`64-bit MSVC compiler uses SSE/SSE2 by default`), so the pin adds no MSVC arch flag beyond defaults.
- The OpenCV x86-64 **default** baseline would be `SSE3` (`if(X86_64) set(CPU_BASELINE "SSE3")` when unset); the explicit `SSE2` pin is one level *below* that default — conservative and explicit.
- `CPU_DISPATCH=""` empties `CPU_DISPATCH_FINAL`: no `CV_CPU_DISPATCH_COMPILE_*` definitions, no per-optimization object files, no `<file>.avx2.cpp`-style dispatch translation units (`ocv_compiler_optimization_process_sources` emits nothing), and the generated dispatch macros in `cv_cpu_helper.h` become no-ops (`CV_CPU_CALL_${OPT}` expands to nothing for non-baseline opts). Consequently there is **no runtime CPU-feature-dependent selection of arithmetic implementations**: `CV_CPU_HAS_SUPPORT_${OPT}` is compiled to `0` for every non-baseline optimization, so `cv::checkHardwareSupport` dispatch branches cannot select different code on different CPUs.
- `FMA3` is reachable only as baseline (`CPU_BASELINE`) or via `CPU_DISPATCH` (`AVX2` implies `FMA3`); with baseline SSE2 and empty dispatch, **no FMA instruction is generated by OpenCV's dispatch machinery** on either platform. AVX2/AVX-512 code paths are not compiled at all.
- `CV_DISABLE_OPTIMIZATION` is **not** set: baseline SSE2 intrinsics in `imgproc` SIMD headers (`resize`, `imgwarp`, etc. `*.simd.hpp`) still compile, but only once, under the baseline flags (`ocv_add_dispatched_file` compiles the `BASELINE` mode only when dispatch is empty).

### 3.3 Consequences [P]
- The dependency is a **single fixed instruction-set build**: same binary behavior on any x86-64 host, no CPU-model-dependent numerical paths. This is the property T04 needs frozen before deriving tolerances.
- Engine TUs are compiled with the same conservative expectation: no `-march` beyond the compiler's x86-64 default, no `/arch:` beyond MSVC x64 defaults, no target attributes. (Plan T08's probe command already uses no arch flags.)
- Policy check recorded at T07 (owner: Implementer D; DONE: generated `cv_cpu_helper.h` / `cvdef.h` from the build recorded in the manifest and shows baseline `SSE2`/`SSE` only, `CV_CPU_DISPATCH_FEATURES` empty; FAIL: any `AVX*`/`FMA3` in `CPU_BASELINE_FINAL` or non-empty `CV_CPU_DISPATCH_COMPILE_*`). [U-B3]

### 3.4 Explicitly not chosen
- `CPU_BASELINE=DETECT`/`NATIVE`/`-march=native`: rejected — host-dependent codegen defeats cross-platform tolerance derivation [W1 native/DETECT branches].
- Any AVX2 baseline/dispatch for speed: out of scope for M1; reopening it would change the frozen arithmetic graph and require r3.

---

## 4. Compiler and FP-arithmetic policy [DP3]

### 4.1 Linux
- Compilers: the qualified GCC per plan T08 (local GCC 16.2.1 under the documented "GCC 11.2.1 or compatible / `_GLIBCXX_USE_CXX11_ABI=1`" requirement, r1 §3.3 [W]). The **same** compiler builds OpenCV and the engine on a given host — mixed-compiler OpenCV/engine builds are prohibited (unqualified libstdc++ intermix). D1 stays gated on T08 exactly as planned.
- Flags (plan-supported only): `CMAKE_BUILD_TYPE=Release`, `CMAKE_CXX_FLAGS="-fno-fast-math -ffp-contract=off"`. `-ffp-contract=off` disables multiply-add contraction/FMA synthesis at the compiler level [GCC semantics; plan T07 wording]; `-fno-fast-math` prevents reassociation/transcendental shortcuts. No other FP flags are added (nothing invented).

### 4.2 Windows
- Toolset: VS2022 `vc143` 14.44.35207, CMake 3.31.6 (plan T09; r1 §3.3). Flags: `/fp:strict` added to the OpenCV build and engine [W2]: under `/fp:strict` "floating-point contractions aren't generated", reassociation is not performed, special values follow IEEE-754, and `fenv_access` is on. MSVC x64 defaults (SSE2 codegen) apply per §3.2 [W1].
- `/MD` dynamic CRT for all C++ objects, engine and OpenCV alike (CMake default `MultiThreadedDLL` runtime library); recorded explicitly in the manifest (§9). `/MT` mixing is prohibited (separate CRT heaps vs host).
- MSVC-specific OpenCV note [W1]: with the Visual Studio generator, OpenCV compiles dispatched optimization groups as separate object targets — with empty dispatch this machinery is inert.

### 4.3 Compile-time vs runtime separation [P]
- Everything in §3–§5 is **compile-time**: the built artifacts are fixed-instruction-set, fixed-flags binaries; nothing in the frozen operation graph is chosen at runtime by CPU probing (§3.2), environment variables, or OpenCV runtime device detection (OpenCL off).
- **Runtime** obligations are limited to: resolving private libraries from the bundle (Linux, §7.1), the CRT resolution question on Windows (§8), and mandatory host registration (§7.4). None of these may change arithmetic.

---

## 5. Threading and library-internal parallelism [DP4]

- `WITH_TBB=OFF`, `WITH_OPENMP=OFF` (plan T07; r1 §2.3), OpenCL off (`WITH_OPENCL=OFF`). No additional parallel-framework flags are invented; on Linux the pthread `parallel_for` backend may exist in the build, which is harmless because:
- the engine calls `cv::setNumThreads(1)` before any OpenCV use and never enables OpenCV parallel loops (r1 §2.3, plan §3.4) — `parallel_for` with one thread is serial and cannot reorder arithmetic.
- Evidence recorded at T07/T09: the full configure summary (which lists the parallel framework) is captured verbatim in the manifest (§9). DONE: summary present; FAIL: an unlisted parallel framework enabled.

---

## 6. What still legitimately varies between Linux and Windows [P — the T04 boundary]

Even with §3–§5 pinned, these remain platform-variable and are the *only* sanctioned sources of cross-platform numeric difference for T04's derivation:

1. **libm / math library**: GCC/glibc vs MSVC/UCRT implementations of exp, log, sqrt-family, erf, etc. inside `GaussianBlur`, `Laplacian`, and DIS internal math. Byte-identical cross-platform pixels are not required (r1 §3.5).
2. **Compiler codegen differences within the pinned policy**: identical source, identical FP semantics, but different instruction scheduling/vectorization shapes under `-O3` (GCC) vs `/O2` (MSVC default for Release) — register allocation and instruction order can change rounding accumulation order in fused-free but reordered-free ways is *limited* by `-ffp-contract=off`/`/fp:strict`, yet minor accumulation-order differences (e.g., different SIMD lane widths chosen legally under SSE2) remain possible.
3. **CRT/stdlib version updates on Windows**: "Beware of Windows Updates changing the installed CRT runtime" (r1 §3.3, Foundry guidance); a newer redist may change CRT math behavior.
4. **Allocator / alignment**: heap layout has no numeric effect but means byte-comparison of memory, not of persisted/output values, is meaningless.
5. **`std::to_chars`/locale-free formatting**: fixed by the C++ standard contract, not platform, but short-form shortest-round-trip formatting is identical for equal `float` values — differences here indicate *value* differences, which T04's residual comparison covers.

Nothing else may vary: automatic decisions, donor indices, method flags, and persisted blend weights must be exact cross-platform (r1 §3.5); pixel/residual differences are tolerance-bounded by T04.

---

## 7. Private-dependency resolution strategy [DP5]

### 7.1 Linux — primary: shared private libraries with `$ORIGIN` RUNPATH [P]
- Plug-in links with `-Wl,-rpath,'$ORIGIN'`; the OpenCV **install** additionally passes `-DCMAKE_INSTALL_RPATH="\$ORIGIN"` so each `libopencv_*.so` carries `RUNPATH=$ORIGIN` for its own intra-OpenCV dependencies (`libopencv_video.so.4.12` finding `libopencv_core.so.4.12` in the same bundle dir without `ldconfig`, `/usr/local`, `LD_LIBRARY_PATH`, or system OpenCV). `CMAKE_INSTALL_RPATH` is a standard CMake install property; no invented flag.
- Name-collision / already-loaded-host-library handling: the ELF loader resolves `DT_NEEDED` by SONAME; if a same-SONAME OpenCV library were already loaded into the Nuke process by the host or another plug-in, this plug-in could bind to it. That risk is not eliminated by shared libraries — it is **verified, not assumed**: T16 records the actually bound absolute paths (§10.4). The plug-in's own export surface is limited to host entry points (export map, r1 §3.1–3.2), so the plug-in cannot inject symbols into others.
- Verification recorded at T07: `readelf -d` on each installed OpenCV `.so` shows `RUNPATH=$ORIGIN`; `readelf -d` on the plug-in shows `RUNPATH=$ORIGIN` (§10.3).

### 7.2 Windows — primary: static-link OpenCV into the single plug-in DLL [P]
- Rationale, grounded in the documented loader behavior [W4]: for a DLL loaded from a plug-in path, dependent-DLL search does **not** reliably include the plug-in's own directory — the standard search starts at the *executable's* folder; the alternate search (`LOAD_WITH_ALTERED_SEARCH_PATH`) searches the folder of the module being loaded, but only if the host (Nuke) loads the plug-in that way, which is a host behavior outside our control and not document-guaranteed. `SetDllDirectory`/`AddDllDirectory` change **process-global** search state [W4] and are prohibited by plan D5 ("Global PATH/`SetDllDirectory` host mutation prohibited").
- Static linking removes the OpenCV DLL search problem entirely: there are no `opencv_*.dll`, no loader search, and — since the "Loaded-module list" step of the search matches by module name [W4] — no possibility of binding to an OpenCV already loaded by the host under the same name. Static-link evidence substitutes for loaded-path evidence (§10.4, "static-link equivalent").
- Static OpenCV on Windows is a supported upstream configuration (`BUILD_SHARED_LIBS=OFF`), built here with the same §3–§5 flags; arithmetic is unaffected by linkage mode.
- Plug-in exports remain limited to host entry points via `.def` (r1 §3.1); no `cv::` symbol is exported, so nothing collides with host or other plug-in symbol namespaces.

### 7.3 Named fallbacks, triggers, and review gates [P]
- **Linux fallback** — static-link OpenCV into the plug-in (same Windows-style evidence): trigger = T16 load evidence shows the plug-in bound to a *non-private* OpenCV path, or an unresolvable SONAME collision with a host-loaded OpenCV. Gate: adoption returns to the independent reviewer as a packaging-scope change (plan D5 FAIL wording: "different packaging scope returns review") before T17.
- **Windows fallback** — private shared OpenCV DLLs in a subfolder beside the plug-in, delay-loaded (`/DELAYLOAD`) and resolved by the plug-in itself via `LoadLibraryEx` with an **absolute path** computed from the plug-in's own module path (full-path load is the documented way to control which DLL loads [W4]; no global search state touched): trigger = static linking is blocked by a documented build/link defect attributable to OpenCV static mode, or T17 evidence shows a required static-mode behavior absent. Gate: reviewer approval of the mechanism change before adoption; runtime proof remains T17.
- Both fallbacks keep: no `PATH` mutation, no `SetDllDirectory`, exports limited to host entry points.

### 7.4 Mandatory registration and exports (compile-time contract, unchanged) [P]
- Registration is mandatory and is not optional packaging: the plug-in must be placed in a Nuke plug-in path (`~/.nuke` or `NUKE_PATH`), and class registration happens through the static op description compiled into the binary (r1 §3.3; frozen by T03). `find_package(Nuke)` via the installed NDK CMake config gives `Nuke::NDK`.
- Exports: Linux export map / Windows `.def` — only the host entry points; verified by V3 (r1 §4).

---

## 8. CRT and redistributable obligations, Windows [DP6, D3]

- Both the engine and the (static) OpenCV objects link **dynamic** CRT (`/MD`): the plug-in DLL depends on `vcruntime140.dll`, `vcruntime140_1.dll` (if present in the toolset), and `msvcp140.dll`. Static CRT in the plug-in (`/MT`) is prohibited (heaps split from host; MSVC guidance).
- Redistribution is permitted per Microsoft terms [W3]: distribution of the VC++ Redistributable package, merge modules, and individual binaries is limited to licensed Visual Studio users under the VS license terms, with the VS 2022 "REDIST list" naming the distributable files. Microsoft permits installing individual redistributable DLLs **in the application local folder** (folder containing the binary), explicitly noting it is not their recommended servicing location [W3]. Merge modules are deprecated for new deployment; central deployment via `vc_redist` is Microsoft's recommendation [W3].
- **Decision:** primary = rely on an already-installed VC++ 2015–2022 redist on Kamino-3 (the 14.0 redist family is binary compatible back to VS 2015 [W3]), verified by authoritative evidence before any reliance; bounded fallback = app-local copy of exactly the REDIST-listed CRT DLLs beside the plug-in DLL, gated on the T17 evidence that the plug-in's CRT did not resolve from the system redist, and on the named user handling for redistribution terms (plan D3/D5: new redist terms require user handling; r3 if global installer changes).
- **Authoritative evidence, not DLL-name inference** (recorded at T09/T17; owners in §10):
  - Installed redist version on the host: registry value `Version` under `HKLM\SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64` (documented location [W3]).
  - Plug-in dependency surface: `dumpbin /dependents` on the plug-in DLL and on any shipped DLL.
  - **Actual loaded CRT path at runtime**: the absolute path of the `vcruntime140.dll`/`msvcp140.dll` modules loaded inside the real Nuke 17.1v2 process, read from the process module list at T17 (standard PowerShell process-module enumeration). A DLL name in the import table is never accepted as evidence of which CRT was bound. [U-B4]
  - Toolset identity beyond a name: the VS 2022 installation record for the `14.44.35207` toolset on Kamino-3, captured with the documented `vswhere` query (Visual Studio Locator) at T09. [U-B5]
- Nuke's own CRT usage is **not** evidence for the plug-in's CRT binding (different module, possibly private Nuke runtimes) — this is why §8 requires process-module evidence.

---

## 9. Manifests — payload, layout, dependencies, notices [DP7]

Each platform's dependency manifest (T07/T09 deliverable, hashed into the artifact manifest linking T14 to T16/T17 per finding 7) contains, verbatim or copied:

1. **Provenance**: source tarball SHA-256; OpenCV tag commit hash; git describe of the checkout; this file's hash as the policy source.
2. **Prefixes**: `OPENCV_4_12_0_SRC` path, build dir path, `OPENCV_PREFIX` path, `OPENCV_CMAKE_DIR` path — all four, all distinct, none inferred.
3. **Effective compile flags**: full `CMakeCache.txt` copy; on Linux additionally the generated per-target flags file(s) under `build/CMakeFiles/opencv_*.dir/flags.make` (actual per-file compile commands); on Windows additionally the generated `.vcxproj` for `opencv_core`/`opencv_imgproc`/`opencv_video` (actual per-configuration flags, including `/fp:strict`, `/MD`). Engine side: the engine build's equivalent flag records from the CLI/plug-in build dirs.
4. **CPU policy artifacts**: generated `cv_cpu_helper.h` (or the configure summary's CPU baseline/dispatch lines) showing baseline-only SSE2 and empty dispatch (§3.3); full configure summary text including the parallel-framework line (§5).
5. **Binary layout & dependencies**: Linux — `readelf -d` outputs for plug-in and each OpenCV `.so` (RUNPATH evidence, §7.1), `nm -D --defined-only` export list (§7.4), file list of the bundle with sizes; Windows — `dumpbin /dependents` and `/exports` for the plug-in DLL, static-lib list linked (from the plug-in link command / `.vcxproj` link inputs), bundle file list.
6. **Notices**: unmodified upstream OpenCV `LICENSE` (Apache-2.0 + per-file BSD/Intel blocks), Apache-2.0 notice text, EffectCraft attribution if any text copied (r1 §2.2); plus, for Windows CRT app-local fallback if ever adopted, the Microsoft-redist notice obligation recorded at that time.
7. **Loaded-path evidence slot**: empty at T07/T09 (compile/package time); filled at T16/T17 with actual loaded absolute module paths (§10.4) — the manifest is amended, not replaced.

---

## 10. Later commands and checks — owners stated now, no observations made now

Distinct from r1 V1–V7, which remain in force. All run later in their named tasks; nothing runs during this research task.

| # | Check | Exact command / inspection | Owner / gate | DONE | FAIL |
|---|---|---|---|---|---|
| V-B1 | Pin reproducibility | Verify tarball SHA-256 + tag commit; full configure with §2–§5 flags; capture configure summary into manifest | T07 Implementer D | Manifest §9.1–9.2 complete | Hash mismatch; unrecorded default |
| V-B2 | Install-tree CMake package | Confirm `$OPENCV_PREFIX/lib/cmake/opencv4` exists with `OpenCVConfig.cmake`; record `OPENCV_CMAKE_DIR` | T07/T09 Implementer D | Recorded path exists | Engine configured from source tree |
| V-B3 | CPU policy artifacts | Record generated `cv_cpu_helper.h`/CPU lines per §3.3; grep baseline list for non-SSE/SSE2 entries | T07/T09 Implementer D; T14 reviewer | Baseline-only SSE2, empty dispatch shown | Any AVX/FMA3/dispatch entry |
| V-B4 | Effective flags | Copy `flags.make` / `.vcxproj` per §9.3; compare against §4 policy (`-ffp-contract=off`,`-fno-fast-math` / `/fp:strict`,`/MD`) | T07/T09 Implementer D; T14 reviewer | Flags match policy on every target | Fast-math, contraction, `/MT`, missing `/fp:strict` |
| V-B5 | Linux RUNPATH | `readelf -d build/*/*.so` (OpenCV libs) and plug-in `.so`: RUNPATH `$ORIGIN` present on all | T07/T10 Implementer D/A; T14 reviewer | All RUNPATHs present | Missing RUNPATH on any artifact |
| V-B6 | Linux actual binding | During T16 real load, read `/proc/<nuke_pid>/maps` filtered for `opencv` and record absolute paths into manifest §9.7 | T16 verification worker | Recorded paths all inside the bundle | Path outside bundle → Linux fallback gate (§7.3) |
| V-B7 | Windows static evidence | `dumpbin /dependents` shows no `opencv_*` DLL dependency; export list = host entry points only; CRT deps listed | T09 Implementer D; T14/T17 reviewer | Static binding evidenced | Any `opencv_*.dll` dependency |
| V-B8 | Windows CRT authority | Registry `HKLM\...\VC\Runtimes\x64` `Version`; `vswhere` toolset record; T17 process-module enumeration of actual loaded `vcruntime140.dll`/`msvcp140.dll` absolute paths | T09/T17 Implementer D / verification worker | All three recorded | DLL-name-only inference; missing module-path record |
| V-B9 | Notices and layout | Bundle file list vs manifest §9.6; LICENSE files byte-identical to upstream pinned tag | T07/T09 Implementer D; T14 reviewer | Present, unmodified | Missing/modified notice |

[U-B1..B5] map to §2, §3.3, §8 respectively; D1 (GCC probe), D4 (T04 tolerances), D6 (bundled third-party set), D7 (no version float) remain owned exactly as in plan §2.3/D-table — unchanged by this addendum.

---

## 11. Stand-alone arithmetic policy handoff for T04

> T04 may quote this block verbatim as the frozen configuration it derives tolerances from.
>
> **Frozen arithmetic configuration (M1, both Linux and Windows):**
> OpenCV 4.12.0, tag-built, modules core+imgproc+video only. x86-64 baseline **SSE2**, dispatch **disabled** (`CPU_DISPATCH=""`): single fixed instruction-set build, no dispatched or FMA3 code paths, no runtime CPU-feature-dependent arithmetic. IPP, OpenCL, ITT, TBB, OpenMP off; OpenCV internal parallelism forced serial by `cv::setNumThreads(1)`. Linux: GCC (T08-qualified), `Release`, `-fno-fast-math -ffp-contract=off` (no contraction, no fast-math reassociation). Windows: MSVC vc143 14.44.35207, `Release`, `/fp:strict` (no contraction, IEEE special values, fenv_access on), `/MD` CRT. Engine TUs carry the same per-platform FP flags; all working arithmetic is f32 unless the T01 precision contract says otherwise.
> **Permitted cross-platform variability (exhaustive):** libm implementations inside OpenCV math (exp/log/erf/sqrt families), legal codegen accumulation-order differences within the pinned FP policy, and Windows CRT version updates. Everything else — automatic decisions, donor indices, method flags, persisted blend weights, `MA1` field content at persisted precision — must match exactly cross-platform; only pixel/residual values are tolerance-bounded.
> **Same-platform determinism claim (repeat runs, fresh processes):** byte-identical `MA1` and output are expected and are verified separately (r1 V6 / plan T12); this addendum supplies the configuration that claim rests on.

---

## 12. Unknowns inventory (bounded)

| ID | Item | Owner / resolution | DONE | FAIL |
|---|---|---|---|---|
| U-B1 | OpenCV 4.12.0 tag commit hash and tarball SHA-256 values | T07 records both | Manifest complete | Missing/mismatch |
| U-B2 | `lib/cmake/opencv4` exact layout in the install tree | T07 confirms and records | Path exists | — |
| U-B3 | Generated CPU definitions from the actual pinned build | T07 records `cv_cpu_helper.h`/summary | Baseline-only shown | Dispatch present |
| U-B4 | Which CRT actually binds in the Nuke process (Kamino-3) | T17 process-module enumeration | Absolute module paths recorded | Name-only inference |
| U-B5 | Kamino-3 VS2022 toolset installation record (14.44.35207) | T09 `vswhere` capture | Record in manifest | Absent toolset = Windows BLOCKED |
| — | Nuke's own `LoadLibraryEx` flags (host behavior) | Out of scope; irrelevant under §7.2 static primary; relevant only if Windows fallback adopted, then verified at T17 | — | Assumed, not verified |

## 13. PASS/FAIL summary

**PASS:** actionable, source-backed decisions for pin/prefixes (§2), CPU baseline/dispatch (§3, grounded in the pinned OpenCV CMake source [W1]), compiler/FP policy with no invented flags (§4, [W1][W2]), threading (§5), the sanctioned platform-variability boundary (§6), private resolution strategies with named fallbacks, triggers and review gates and no global search-state mutation (§7, [W4]), CRT authority and redistributable obligations (§8, [W3]), manifest payload/layout/notices (§9), and later-check commands with owners (§10). The §11 handoff is quotable by the T04 parity researcher. No acceptance agreements are recorded; nothing here is review-approved or user-approved, claims no empirical parity, and approves no plan.

**Remaining gates:** T04 (protocol, using §11) → T05 fresh review binding this file's hash → T06 explicit user approval → T07–T09 produce the V-B evidence; V-B6/V-B8 runtime evidence lands at T16/T17. A named FAIL in §7.3/§10 returns to its named gate, never silently adopted.
