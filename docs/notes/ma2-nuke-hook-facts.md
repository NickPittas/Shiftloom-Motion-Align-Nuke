# MA2 Nuke hook facts (research only, no edits, no build, no Nuke launch)

Scope searched: `C:\Program Files\Nuke17.1v2\` (include\DDImage, cmake\, Documentation\), `D:\ShiftloomBuild\ma-ae-src-bc64ee17\` (nuke\, cmake\, CMakeLists.txt, out\CMakeCache.txt), `D:\ShiftloomBuild\` (depth <= 2). Nothing else was searched.

---

## Q1. Does `nuke.addKnobChanged(cb, nodeClass="ShiftloomMotionAlign")` fire when C++ calls `set_text()` on `recipe` from `endExecuting`?

**Answer: probably yes, but not stated explicitly in any doc. Mark UNVERIFIED at runtime.**

Evidence:

- Python doc (`C:\Program Files\Nuke17.1v2\Documentation\PythonDevGuide\Nuke\callbacks.html`, section "knobChanged"):
  > "These are executed when the user changes the value of any knob. They are not called recursively. You can find the knob that was changed by using nuke.thisKnob()."
  > "Note: The knobChanged callback is triggered for any knob change, including changes made programmatically and changes that occur even when the Properties panel is closed (such as node position changes in the DAG)."
  - This covers "programmatic" and "panel closed" changes. It does NOT name C++ `Knob::set_text`. The "panel closed" part matches the dock-closed requirement.
- `include\DDImage\Knob.h:1771-1772`:
  > `virtual bool from_script(const char* v);`
  > `bool set_text(const char* v) { return from_script(v); }`
- `include\DDImage\Knob.h` from_script() comment (just above line 1771):
  > "The return value is whether or not the value changed. If it did this must also call changed()."
- `include\DDImage\Knob.h:1394-1400` `virtual void changed();`:
  > "This virtual function is called when the value of the knob changes."
- So `set_text` -> `from_script` -> `changed()` when the text actually changes. Whether `changed()` reaches the Python knobChanged list is the inference the doc does not state.
- Caveat: if the recipe text is byte-identical to the stored value, no change fires. Each complete Analyze produces new base64, so this is normally fine.
- Caveat: `Op::knob_changed` (Op.h:935) is the C++ virtual; the Python callback is a separate list. Do not confuse them.
- Current code: `menu.py` has no addKnobChanged. `native.py` has no hook. Plugin.cpp:732-735 writes the recipe inside `endExecuting()`, guarded by `Thread::OnMainThread()` (Plugin.cpp:676-748).
- The recipe knob flags (Plugin.cpp:447-448): `SetFlags(f, Knob::INVISIBLE | Knob::EARLY_STORE);`. It is NOT OUTPUT_ONLY (Knob.h:486 says OUTPUT_ONLY means data changes don't count as script changes). So writing the recipe will dirty the script, which is expected.

**NDK fallback if the Python callback does not fire from C++:** run Python directly from C++ with `Op::script_command`:

- `include\DDImage\Op.h:975`:
  > `bool script_command(const char* command, bool py = true, bool eval = true) const;`
  > Doc: "Execute the string in Nuke's scripting language. Returns true on success, false if there is an error. The resulting output (either text or an error message) is in script_result(). You must call script_unlock() after you are done looking at the result..."
- Same for a knob: `include\DDImage\Knob.h:959` `bool script_command(const char* command, bool py = true, bool eval = true) const;` (you must call `script_unlock()`).
- `Op.h:1004` `static const char* script_result(bool py = false);`, `Op.h:1011` `static void script_unlock();`
- Pattern in the repo already: Plugin.cpp:361 `PyScript_knob(...)` (a button that runs Python on click, not on event), Storage.h:13 `PyScript_knob(f, "from shiftloom_native import native\nnative.open_panel(nuke.thisNode())", ...)`. Neither is an event hook. No existing `script_command` call in nuke\*.cpp (grep).
- Knobs.h:255 comment on SCRIPT_KNOB: "Presents a Button that either can use knob_changed to execute c++, or can execute tcl directly." (Button, not an event hook.)

Recommendation for the brief (not a plan): (a) register `nuke.addKnobChanged` in menu.py, filter on `nuke.thisKnob().name() == 'recipe'` and `nuke.thisNode().Class() == 'ShiftloomMotionAlign'`; (b) if it does not fire in live testing, use `Op::script_command` from endExecuting after `rk->set_text(...)` (main thread only), with `script_unlock()`.

---

## Q2. Nuke build host and route

**Existing Nuke build: none found.**

- `D:\ShiftloomBuild\` top level (depth 1): `deps\`, `ma-ae-src-bc64ee17\`, `r4-test\`, `vfi-bakeoff\`. Depth 2 contains only `ma-ae-src-bc64ee17\nuke\` and `ma-ae-src-bc64ee17\out\`. No build folder for Nuke. `out\` contains only `AfterEffects\` in staging.
- Existing CMake cache is the AE build: `D:\ShiftloomBuild\ma-ae-src-bc64ee17\out\CMakeCache.txt`:
  - `SHIFTLOOM_MA_BUILD_NUKE:BOOL=OFF` (line 223)
  - no `Nuke_DIR` entry (grep: none)
  - `CMAKE_GENERATOR:INTERNAL=Visual Studio 17 2022` (line 282)
  - `CMAKE_GENERATOR_INSTANCE:INTERNAL=C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools` (line 284)
  - `CMAKE_GENERATOR_PLATFORM:INTERNAL=x64` (line 286)
  - `CMAKE_GENERATOR_TOOLSET:INTERNAL=` (empty, line 288)
  - `CMAKE_HOME_DIRECTORY:INTERNAL=D:/ShiftloomBuild/ma-ae-src-bc64ee17` (line 297)
  - `OpenCV_DIR:UNINITIALIZED=D:/ShiftloomBuild/deps/opencv-install/x64/vc17/staticlib` (line 174)
  - `SHIFTLOOM_BUILD_FR_CORE=ON` (208), `SHIFTLOOM_BUILD_STORE=ON` (211), `SHIFTLOOM_BUILD_ENGINE_PERF=ON` (205), `SHIFTLOOM_MA_BUILD_CLI=OFF` (220), `SHIFTLOOM_BUILD_AE_FRAME_REPAIR=ON` (199), `SHIFTLOOM_BUILD_AE=OFF` (196)
  - `CARGO_BIN:FILEPATH=C:/Users/Nick/.cargo/bin/cargo.exe` (18)
- Existing configure log `D:\ShiftloomBuild\cfg-bc64ee17.log`: "Selecting Windows SDK version 10.0.26100.0"; "CXX compiler identification is MSVC 19.44.35230.0"; cl at `C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Tools/MSVC/14.44.35207/bin/Hostx64/x64/cl.exe`; "Found OpenCV ... (found suitable exact version "4.12.0")"; "Build files have been written to: D:/ShiftloomBuild/ma-ae-src-bc64ee17/out".
- Existing build script `D:\ShiftloomBuild\b.ps1`: uses `C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe --build <out> --config Release --target ... --parallel 24 -- /p:UseMultiToolTask=true /p:CL_MPCount=24 /v:minimal`. Also checks processes `cargo,rustc,cmake,MSBuild,cl,link,zig`. cmake is NOT on PATH; the full path above exists (Test-Path = True).
- Nuke-side CMake (`D:\ShiftloomBuild\ma-ae-src-bc64ee17\cmake\Nuke.cmake`):
  - `find_package(Nuke CONFIG REQUIRED NO_DEFAULT_PATH)` (line ~7); `Nuke_DIR` must be the install's cmake dir.
  - `get_filename_component(SHIFTLOOM_MA_NUKE_ROOT "${Nuke_DIR}" DIRECTORY)` then `find_library(SHIFTLOOM_MA_DDIMAGE DDImage PATHS ... NO_DEFAULT_PATH REQUIRED)`.
  - `add_nuke_plugin(ShiftloomMotionAlignNuke17_1 nuke/Plugin.cpp nuke/MotionAlignNuke.cpp)`.
  - Retime.cpp and RepairResults.cpp are added only `if(TARGET shiftloom_fr_core AND TARGET shiftloom_store)`. Needed for the RIFE Retimer class. The FR_CORE and STORE options must be ON.
  - Node-name symlinks (ShiftloomMotionAlign.so, ShiftloomRetime.so ...) are created only under `if(UNIX AND NOT APPLE)`. How the Windows `.dll` maps to node classes is UNKNOWN (not evidenced in Nuke.cmake).
- Top-level `CMakeLists.txt:96-97`: `if(SHIFTLOOM_MA_BUILD_NUKE) include(cmake/Nuke.cmake) endif()`; line 5 defines the option.
- NDK config: `C:\Program Files\Nuke17.1v2\cmake\NukeConfig.cmake` (exists) and `NukeConfigVersion.cmake` `set(PACKAGE_VERSION 17.1.2)`. Exports `Nuke::NDK`, `add_nuke_plugin()`, and includes `${_IMPORT_PREFIX}/include`.

**Proposed Windows configure command (NOT run; flags from the AE cache, Nuke-specific parts from Nuke.cmake):**

```
"C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe" -S "D:/ShiftloomBuild/ma-ae-src-bc64ee17" -B "D:/ShiftloomBuild/ma-ae-src-bc64ee17/out-nuke" -G "Visual Studio 17 2022" -A x64 -DSHIFTLOOM_MA_BUILD_NUKE=ON -DNuke_DIR="C:/Program Files/Nuke17.1v2/cmake" -DSHIFTLOOM_BUILD_FR_CORE=ON -DSHIFTLOOM_BUILD_STORE=ON -DSHIFTLOOM_BUILD_ENGINE_PERF=ON -DSHIFTLOOM_MA_BUILD_CLI=OFF -DSHIFTLOOM_BUILD_AE=OFF -DSHIFTLOOM_BUILD_AE_FRAME_REPAIR=OFF -DSHIFTLOOM_BUILD_AE_MOTION_ALIGN2=OFF -DOpenCV_DIR="D:/ShiftloomBuild/deps/opencv-install/x64/vc17/staticlib" -DCMAKE_BUILD_TYPE=Release
```

Build (same pattern as b.ps1):

```
"C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe" --build "D:/ShiftloomBuild/ma-ae-src-bc64ee17/out-nuke" --config Release --target ShiftloomMotionAlignNuke17_1 --parallel 24 -- /p:UseMultiToolTask=true /p:CL_MPCount=24 /v:minimal
```

- Expected output file: UNKNOWN (Windows MODULE naming with `PREFIX ""` suggests `ShiftloomMotionAlignNuke17_1.dll`; not evidenced by a build here).
- Generator/toolset: Visual Studio 17 2022, x64, default toolset (cache empty), MSVC 14.44 from cfg log. Windows SDK 10.0.26100.0.
- Unknown: whether the Nuke configure needs `SHIFTLOOM_BUILD_STORE`/`FR_CORE` Rust bridge (cache shows cargo used); not run.
- Process check (run now, PowerShell `Get-Process cargo,rustc,cmake,MSBuild,cl,link,zig,Nuke17.1,AfterFX`): **0 matching processes at the time of this research**. Repeat before any build.

---

## Q3. BeginClosedGroup / EndGroup and knob names

**Quoted declarations** (`C:\Program Files\Nuke17.1v2\include\DDImage\Knobs.h`):

- Lines ~1236-1246 (doc on BeginOpenGroup): "Starts a new hierarchy level. This produces a line with an open/close icon on the left, which causes all knobs between this and the matching EndGroup() to show/hide. The name can be used to look this up so you can call Knob::open() and Knob::close() on it from a knob_changed() method."
- Lines ~1253-1262:
  > `/*! Same as BeginOpenGroup() except the group is closed by default. ... */`
  > `inline Knob* BeginClosedGroup(Knob_Callback f, NAME name, LABEL label = nullptr)`
  > `{ return f(TAB_KNOB, Custom, nullptr, name, label, (void*)(long long)2/*DefaultClosed*/); }`
- Lines ~1273-1277:
  > `/*! Ends a hierarchy level. */`
  > `inline Knob* EndGroup(Knob_Callback f)`
  > `{ return f(TAB_KNOB, Custom, nullptr, nullptr, nullptr, (void*)(long long)-1); }`

**Flat names?** Likely yes, but the flat-name rule is not stated as an explicit sentence in the docs. Evidence:

- The group is a `TAB_KNOB` with `nullptr` value; NDK guide `C:\Program Files\Nuke17.1v2\Documentation\NDKDevGuide\knobs-and-handles\knobtypes.html` (BeginClosedGroup/EndGroup entry): "Stores: No data storage ... Notes: Similar to BeginGroup/EndGroup, but presents wrapped knobs inside a twirly which is closed by default." So the group holds no data and the wrapped knobs are ordinary knobs.
- `Op::knob(const char* name) const` (`include\DDImage\Op.h:842`) takes only a name, no group path. Lookup is flat by name.
- `Knob.h:546`: `CLOSED ... ///< Stores the open/closed state of group knobs (group knobs).` Group state is stored on the group, not the children.
- Existing Shiftloom code uses `knob("pairs")` (Plugin.cpp:621, 1001) and `knob("recipe")` (Plugin.cpp:732); nothing in the repo nests these in a group (`grep ClosedGroup|BeginGroup` in Plugin.cpp: none).
- Python-side `node.knob('pairs')` is not explicitly documented against group nesting here. UNVERIFIED at runtime.
- Caution: do not name the group `pairs` or `recipe` (group names occupy the same knob namespace; Op::knob(name) would return the group).

Plugin.cpp:440 currently sits inside `Tab_knob(f, "Motion Align")` (line 357) with no group. Wrapping it would be `BeginClosedGroup(f, "<new_group_name>", "Manual matches")` ... `String_knob(f, &_pairs, "pairs", "Manual matches")` ... `EndGroup(f)`.

---

## Q4. Nuke verification host

- **Confirmed installed:** `C:\Program Files\Nuke17.1v2\Nuke17.1.exe` (4,312,552 bytes, dated Sep 22). Also `python.exe` in the same folder.
- NDK config version: `C:\Program Files\Nuke17.1v2\cmake\NukeConfigVersion.cmake` -> `PACKAGE_VERSION 17.1.2`.
- Nuke was NOT launched and no Nuke process was running at the process check.
- Launch/terminal mode, GUI and -t flags: not researched here (not in scope). Any live Nuke test is subject to the binding testing rules in AGENTS.md (no close while ComfyUI/tasks run; inline UI procedures).

---

## Unknowns / not evidenced

1. Whether a C++ `set_text` fires the Python `addKnobChanged` callback (inferred from docs; needs live test).
2. Whether `node.knob('pairs')` resolves inside a `BeginClosedGroup` from Python (inferred from Op.h:842; needs live test).
3. Windows output name and node-class registration for ShiftloomMotionAlignNuke17_1 (only UNIX symlinks in Nuke.cmake).
4. Whether a Nuke-only configure needs the Rust bridge (FR_CORE) to be built first; not run.
5. No prior Nuke build exists on this machine; the configure command above is unexecuted.
