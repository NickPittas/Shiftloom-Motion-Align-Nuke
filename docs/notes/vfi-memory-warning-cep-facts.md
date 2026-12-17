# CEP 12 process facts for the AE dock memory read (MP1, plan `vfi-memory-warning-plan-r2.md` D1)

Read-only research, 2026-12-17. Sources (only these were read):
- Adobe CEP 12 JavaScript source: `CEP_12.x/CEPEngine_extensions.js` at `Adobe-CEP/CEP-Resources` master, last commit `9000bd3c33ce` (<https://github.com/Adobe-CEP/CEP-Resources/blob/master/CEP_12.x/CEPEngine_extensions.js>). Line numbers below are that file.
- CEP 12 cookbook: `CEP_12.x/Documentation/CEP 12 HTML Extension Cookbook.md`, last commit `9d594714687b` (<https://github.com/Adobe-CEP/CEP-Resources/blob/master/CEP_12.x/Documentation/CEP%2012%20HTML%20Extension%20Cookbook.md>). Line numbers are that file.
- CEP 12 known issues: `CEP_12.x/Documentation/Issues.md` (nothing about `cep.process`).
- Adobe samples: `CEP_7.x/Samples/CEP_HTML_Test_Extension-7.0/html/NativeFunction.html`, `CEP_8.x/Samples/CEP_HTML_Test_Extension-8.0/html/NativeFunction.html`, `Adobe-CEP/Samples/PProPanel/index.html`.
- Kamino-3: one PowerShell read (section 4). Repo: `after_effects/cep/` only.

## 1. `window.cep.process` signatures and returns (quoted from `CEPEngine_extensions.js`)

`window.cep` is built into CEPHtmlEngine; the file is only the JS bridge. Line 15: `// See CEPEngine_extensions.cpp for implementation of native methods.` That `.cpp` is not published in `CEP-Resources` (tree listing has only ExtendScript sample `.cpp` files).

### 1.1 `createProcess` (lines 423-446)

```
/**
 * Creates a process.
 *
 * @param arguments {list} The arguments to create process. The first one is the full path of the executable,
 *                         followed by the arguments of the executable.
 *
 * @return An object with these properties:
 *      <ul><li>"data": The pid of the process, or -1 on error. </li>
 *          <li>"err": The status of the operation, one of
 *          <br>NO_ERROR
 *          <br>ERR_UNKNOWN
 *          <br>ERR_INVALID_PARAMS
 *          <br>ERR_EXCEED_MAX_NUM_PROCESS
 *          <br>ERR_NOT_FOUND
 *          <br>ERR_NOT_FILE</li>
 *      </ul>
 **/
native function CreateProcess();
cep.process.createProcess = function () {
    var args = Array.prototype.slice.call(arguments);
    var pid = CreateProcess(args);
    var result = {data: pid, err: getLastError()};
    return result;
};
```

Call shape: `createProcess(exeFullPath, arg1, arg2, ...)`. Arguments are passed as an array to the native side (no shell, so no quoting of the comma inside `--format=csv,noheader,nounits` is needed; it is one argument). Return: `{data: <pid>, err: 0}` or `{data: -1, err: <code>}`.

### 1.2 `stdout` (lines 448-465)

```
/**
 * Registers a standard-output handler for a process.
 *
 * @param pid {int} The pid of the process.
 * @param callback {function}  The handler function for the standard output callback.
 *
 * @return An object with this property:
 *      <ul><li>"err": The status of the operation, one of:
 *          <br>NO_ERROR
 *          <br>ERR_UNKNOWN
 *          <br>ERR_INVALID_PARAMS
 *          <br>ERR_INVALID_PROCESS_ID </li></ul>
 **/
native function SetupStdOutHandler();
cep.process.stdout = function (pid, callback) {
    SetupStdOutHandler(pid, callback);
    return getErrorResult();
};
```

Callback receives one string argument (`output`): Adobe sample `NativeFunction.html` (CEP 7) line 435 `window.cep.process.stdout(gPID, function(output) {` registered in the same tick right after `createProcess` (lines 432-435).

Cookbook, "Limitation of cep.process.stdout/stderr" (line 2616): line 2619 "There is a known limitation of `cep.process.stdout/stderr` which is targeting to capture one time of `stdout/stderr` output." Workaround 1 re-registers the handler every 100 ms while `isRunning` is true; workaround 2 is "join all stdout output as one". For D1 the program prints one short line and exits, so one capture is enough.

`stderr(pid, callback)` (lines 467-484) has the same shape and the same one-time limitation.

### 1.3 `onquit` (lines 543-560)

```
/**
 * Registers a handler for the onquit callback of a process.
 *
 * @param pid {int}  The pid of the process.
 * @param callback {function}  The handler function.
 *
 * @return An object with this property:
 *      <ul><li>"err": The status of the operation, one of:
 *          <br>NO_ERROR
 *          <br>ERR_UNKNOWN
 *          <br>ERR_INVALID_PARAMS
 *          <br>ERR_INVALID_PROCESS_ID </li></ul>
 **/
native function OnQuit();
cep.process.onquit = function (pid, callback) {
    OnQuit(pid, callback);
    return getErrorResult();
};
```

**The callback gets no arguments and there is no exit code anywhere in this API.** Adobe sample `NativeFunction.html` (CEP 7) lines 545-551:

```
var createProcessResult = window.cep.process.createProcess(progName, arg1, arg2);
if (0 == createProcessResult.err) {
    gPID = createProcessResult.data;
    var OnQuitResult = window.cep.process.onquit(gPID, function() {
            $("#OnQuitProResult").val("Process " + gPID + " does quit successfully.");
            $("#OnQuitProcessSuccessLabel").show();
        });
```

Same in the archived Adobe article "Adobe CEP APIs": `window.cep.process.onquit(result.data,function(){ alert('callback called'); //onquit was called as soon as mkdir quit` (<https://web.archive.org/web/20210730155723/https:/www.adobe.com/devnet/creativesuite/articles/adobe-cep-apis.html>). So the dock can observe only stdout/stderr text and the fact that the process quit.

### 1.4 `terminate` (lines 582-598)

```
/**
 * Terminates a process.
 *
 * @param pid {int} The pid of the process
 *
 * @return An object with this property:
 *      <ul><li>"err": The status of the operation, one of:
 *          <br>NO_ERROR
 *          <br>ERR_UNKNOWN
 *          <br>ERR_INVALID_PARAMS
 *          <br>ERR_INVALID_PROCESS_ID </li></ul>
 **/
native function Terminate();
cep.process.terminate = function (pid) {
    Terminate(pid);
    return getErrorResult();
};
```

Returns `{err}` only. Terminating a pid that already exited is not documented; the error list has `ERR_INVALID_PROCESS_ID` for that case (not run on host).

### 1.5 Other members (same file)

- `cep.process.isRunning(pid)` (lines 562-580): `{data: true|false, err}`.
- `cep.process.waitfor(pid)` (lines 525-541): `{err}`; it blocks, so a panel must not call it.
- `cep.process.getWorkingDirectory(pid)` (lines 505-523): `{data: path, err}`.
- `cep.process.stdin(pid, data)` (lines 486-503): `{err}`.

### 1.6 Error constants (lines 58, 63, 68, 73, 98, 113)

```
cep.fs.NO_ERROR                    = 0;
cep.fs.ERR_UNKNOWN                 = 1;
cep.fs.ERR_INVALID_PARAMS          = 2;
cep.fs.ERR_NOT_FOUND               = 3;
cep.fs.ERR_NOT_FILE                = 8;
cep.process.ERR_EXCEED_MAX_NUM_PROCESS  = 101;
```

All except `ERR_EXCEED_MAX_NUM_PROCESS` live on `cep.fs`, not `cep.process`. `ERR_INVALID_PROCESS_ID` is named in the doc comments but has no JS constant and no documented value. Useful mapping for MT2: a missing `nvidia-smi.exe` path gives `err` 3 (`ERR_NOT_FOUND`) with `data` -1; a path that is not a file gives `err` 8 (`ERR_NOT_FILE`).

## 2. Manifest flag / Node requirement: none

Cookbook "Other JavaScript APIs" (line 1796): line 1805 "These APIs are in JavaScript DOM and can be used as other built-in JavaScript APIs. You do **NOT** need to include any JavaScript files." Line 1811: "`CEPEngine_extensions.js` is actually a CEF extension that is built in CEPHtmlEngine to expand the DOM of CEPHtmlEngine, like create/delete folder, read/write file, create/quit process, and so on. You can invoke these built-in APIs directly in your HTML extension without any JavaScript file reference."

Cookbook example (line 1897): `var result = window.cep.process.createProcess("usr/X11/bin/xterm");` then `if(result.err === 0){ var pid = result.data; ...`.

Repo state: `after_effects/cep/CSXS/manifest.xml` requires `CSXS 12.0`, has no `<CEFCommandLine>` (no `--enable-nodejs`, no `--mixed-context`), and `after_effects/cep/panel.js` lines 191-223 already use the same object (`window.cep.fs.readFile/readFile/writeFile`). `grep` for `cep.process|createProcess|nvidia-smi` in the repo (outside `docs/`) finds nothing, so this is the first `cep.process` use.

Windows path forms in Adobe samples: backslashes absolute path in `Adobe-CEP/Samples/PProPanel/index.html` line 109 `window.cep.process.createProcess('C:\\Windows\\explorer.exe', path);` and forward slashes in the CEP 7 test extension defaults (line 74 `"C:/windows/system32/netstat.exe"` used with the stdout handler). Both reach the native side; the JS does not convert separators.

## 3. Console window on Windows: the documentation says nothing

- Cookbook (3010 lines): no sentence about a console, terminal or cmd window for `createProcess`. The only "console" line is 2475, "Console APIs are not supported on Windows.", which is about Node's `console` object.
- `CEPEngine_extensions.js`: no flag, parameter or comment about window visibility; the native `CreateProcess` call (its creation flags such as `CREATE_NO_WINDOW`, or `STARTF_USESHOWWINDOW`/`SW_HIDE`) is in the unpublished `CEPEngine_extensions.cpp`.
- `CEP_12.x/Documentation/Issues.md` and `CEP_11.x/Documentation/Issues.md`: nothing about `cep.process`.

General Windows fact (not CEP-specific, not observed on host): `nvidia-smi.exe` is a console program; when a process without a console starts a console program without a no-window creation flag, Windows allocates a console window for the child for its lifetime (here about 43 ms, section 4). Whether CEP passes such a flag cannot be read from public sources. **Not decidable by MP1; first on-screen proof is MV2 step 6 (plan, open unknown 1).**

## 4. Kamino-3 facts (one read, 2026-12-17)

Script `D:\ShiftloomBuild\mp1\mp1.ps1` (PowerShell 5.1), run once with `powershell -NoProfile -ExecutionPolicy Bypass -File`. It does `Test-Path` on both candidate paths, `Get-Command nvidia-smi`, the file version, and runs `nvidia-smi --query-gpu=memory.free --format=csv,noheader,nounits` exactly once (the `--format` value is passed as one quoted PowerShell token so PowerShell does not split it at the commas; the argument list received by `nvidia-smi` is the D1 command verbatim). Output:

```
host=KAMINO-3 user=nick psver=5.1.26100.10248 SystemRoot=C:\WINDOWS
TestPath System32   : True  [C:\WINDOWS\System32\nvidia-smi.exe]
TestPath NVSMI      : False  [C:\Program Files\NVIDIA Corporation\NVSMI\nvidia-smi.exe]
Get-Command nvidia-smi: C:\WINDOWS\system32\nvidia-smi.exe (CommandType=Application)
exe=C:\WINDOWS\System32\nvidia-smi.exe
exeFileVersion=8.17.16.2140 exeProductVersion=8.17.16.2140 size=1711848
--- run (once): nvidia-smi --query-gpu=memory.free --format=csv,noheader,nounits
exit=0 elapsed_ms=43 lines=1
line1=[23486] len=5
```

- Existing absolute path: `C:\WINDOWS\System32\nvidia-smi.exe` (also on `PATH`). `SystemRoot` is `C:\WINDOWS`, so `$.getenv("SystemRoot") + "\\System32\\nvidia-smi.exe"` in `bridge.jsx` names this file.
- `C:\Program Files\NVIDIA Corporation\NVSMI\nvidia-smi.exe` does not exist (legacy location).
- Sample output: one line, `23486` (MiB free, no unit, no leading space, no header), exit code 0, 43 ms wall time.
- One line means one GPU on Kamino-3. With two cards `csv,noheader` prints one line per card (not run: each host has one card; reviewer reads that branch, per plan).

## 5. What this means for MT2 (facts for the brief, no design change)

1. `createProcess` with `err === 0` returns the pid; `stdout(pid, cb)` must be registered in the same tick right after it (Adobe samples do), because the capture is one-shot and the program exits in about 43 ms.
2. `cb(output)` gets text; trim it before `parseInt` (PowerShell strips the line end, CEP hands over raw text; this driver prints no leading space, older drivers did).
3. `onquit(pid, cb)` fires with no arguments. **No exit code and no stderr reach the dock unless `stderr(pid, cb)` is registered too.** A failing `nvidia-smi` (no NVIDIA card, driver not running) therefore looks like "no stdout, then onquit", the same as a lost capture. D1 distinguishes `-1` (no card) from `None` (ambiguous/timeout); with `stdout` + `onquit` alone the AE dock cannot tell them apart. Orchestrator to check this against the MT2 text before dispatch (not observed on host: Kamino-3 has one working card).
4. `err !== 0` on `createProcess` means the executable path is wrong (`ERR_NOT_FOUND` 3 / `ERR_NOT_FILE` 8) or the process limit was hit (101); it never means "no card".
5. 5 s guard is far above the 43 ms run time; `terminate(pid)` on an already exited pid only returns an error code.
6. No manifest change and no Node flag are needed; `window.cep.process` is available exactly like the `window.cep.fs` the panel already uses.

## 6. Community statements (not official, not verified here)

- "Monitor cep processes windows", Adobe community, 2025-06-17 (<https://community.adobe.com/questions-729/monitor-cep-processes-windows-1418629>): on Windows (PPro 24) a user reported `onquit`/`isRunning` "never trigger"; the working code was the `NativeFunction.html` pattern (`onquit(pid, callback)` right after `createProcess`). The first post called `onquit(result.data)` without a callback.
- "Execute a system command in windows environment", Adobe community, 2017-07-14 (<https://community.adobe.com/questions-729/execute-a-system-command-in-windows-environment-as-administrator-1426276>): reply shows `createProcess('C:\\Windows\\SysWOW64\\ping.exe','www.adobe.com','-4'); // max. 2 parameters`. The limit is not in the JS (it forwards all arguments) and not in the docs; D1 uses exactly two arguments after the executable, so it is unaffected either way.

## MP1 self-check against the plan

- DONE line: "the note names one existing absolute path and a numeric one-line sample, and quotes the four signatures with `err`/`data` semantics": path `C:\WINDOWS\System32\nvidia-smi.exe` (section 4), sample `23486` (section 4), `createProcess`/`stdout`/`onquit`/`terminate` quoted with return objects (sections 1.1-1.4). **DONE.**
- FAIL lines: "no `nvidia-smi.exe` at either path" (false: System32 exists) and "the docs do not describe `createProcess` returns" (false: described in the JS source and cookbook). Not triggered.
- Console-window question: documentation says nothing (section 3); decided by MV2 step 6, as the plan states.
- Helper files left on Kamino-3 (nothing deleted): `D:\ShiftloomBuild\mp1\mp1.ps1` in the new folder `D:\ShiftloomBuild\mp1\`. No other write on Kamino-3; `D:\ShiftloomBuild\t2` and runtime folders untouched; After Effects not opened or closed; no GPU job started.
