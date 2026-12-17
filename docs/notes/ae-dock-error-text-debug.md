# Debug: AE dock shows no error text after a failed Analyse (HEAD 2ec1ec4)

Static debugging only: code and the Kamino-3 plug-in log (read only). Nothing reproduced, built or run.

## Verdict

**The failure text is delivered to the panel status line by an unbroken chain (7 hops below). No code path drops or blanks it on the way. The only code that can replace it afterwards, before the next action, is the panel's own `inspect` refresh (`panel.js:399-408`, every 1.5 s, and any tab click or layer change). That `inspect` writes "Ready" over the red text. Whether it fires in the observed case depends on one runtime value (`app.project.revision` read after `finish` vs. the value stored in `finish`) that code and log cannot give. So: mechanism identified, trigger NOT proven (confidence in "text is lost to an inspect refresh": medium; in "chain itself is broken": low).**

What is missing to prove it: one reading of `$.global.shiftloomDock.stamp()` before and about 2 s after a failed Analyse, or a one-line status-text trace in `panel.js` `message()`. Nothing in the plug-in log records what the dock script did after the native failure (the JSX side logs nothing).

## Data flow of an Analyse failure (engine refusal -> panel text)

1. Engine/host refusal raised: `perf::Error` or `Status != Ok` in `analyseNow` becomes `refuse(msg)` (`after_effects_ma2/MotionAlign2AE.cpp:3025-3027` for the sampling stage, `:3043` for engine failures). `refuse` throws `std::exception` carrying the text. (The earlier "RIFE needs opaque Source frames" and "the GIMM-VFI runtime is not set up ..." both come through here.)
2. Dock action wrapper: `PanelAction.inl:119` `dock::dispatch(...)`; the lambda is not wrapped in its own catch for generic errors (only `Aborted` and `StoreError::Cancelled`, `:237-245`), so the exception leaves it.
3. `after_effects/PanelHost.inl:100-107` catches it, `snprintf(job->error, ...)`, and logs `dock action 2: <text>`. This is the only log line; Kamino log `motion-align-ae.log` shows it at 02:29:41 (GIMM), 02:30:30 (BiM), 02:31:36, 02:51:16, 02:51:56 (RIFE opaque). Nothing is logged after it.
4. `after_effects/Panel.cpp:129-131` (`AEGP_EffectCallGeneric` returns, `job.completed` false) rethrows `job.error`; `idle` (`Panel.cpp:137-145`) catches it into `error`, percent-encodes every byte and calls `$.global.shiftloomDock.finish(decodeURIComponent('...'))` through `script()` (`Panel.cpp:28-50`, `:146-153`). Only if that script call itself throws does it fall back to an AE message box (`:154-158`, not the dock).
5. `after_effects/cep/host/bridge.jsx:244-263` `finish(error)`: `throw Error(error)` (`:248`) is caught at `:254-255`, `state.error = e.toString()` ("Error: Target row 1, ..."); then `job=null; state.busy=false; state.stamp=stamp(); notify(-1)` (`:263`). `state.applied` is still true (set by `call` before queueing, `bridge.jsx` `state.applied=true` in the analyse branch, never reset by `finish`).
6. `panel.js:287-300` `reply` busy loop: every 300 ms `host.evalScript("$.global.shiftloomDock.poll()")` (`bridge.jsx:265` `poll` = `encode(state)`). The first poll without `busy` leaves the loop. `:303-304`: `(!data.error || data.applied)` is true, so `editing=false`; then `render(data, action)`.
7. `panel.js:227` (inside `render`): `message(data.error||data.notice||data.message||"Ready", !!data.error)` -> `#status` text + `.error` class (`panel.js:8-11`; element `index.html:46` `<div id="status" role="status">` in the sticky footer, `panel.css:32` wraps long text). Nothing later in `render` or in `reply` touches the status text for an `analyse` action: `:230-236` runs only for `inspect`/`read`, `measure()` (`:100-104`) only calls `paint()`. Then `reply` re-enables the controls (`:307-309`).

The chain is correct for Frame Repair too: `after_effects_fr/FrameRepairAE.cpp:2546-2548` goes through the same `dock::dispatch` (`PanelHost.inl`), the same `idle`/`finish`/`poll`/`render`. Job id 5 (Analyse) has the same `finish` error branch. The only difference: Frame Repair writes no plug-in log line (`FrameRepairAE.cpp:129` `diag` is a no-op), so its failures are visible nowhere except the dock.

## The one place the text can be lost

After step 7 the controls are enabled, `locked=false`, `editing=false` (forced by `data.applied`, step 6). `panel.js:399-408`:

- `readyToRefresh()` is true (not locked/seeking/pointer, not editing, document visible, `state.stamp` set, no input focused);
- every 1.5 s it asks `$.global.shiftloomDock.stamp()` (`bridge.jsx:200`, `stamp()` at `:194-198` = `compId:layerId:app.project.revision`) and, if it differs from `state.stamp` (the value `finish` stored at `bridge.jsx:263`), runs `invoke("inspect")`.
- `inspect` -> `call()` -> `state={tab,rows:[],stamp}` (read branch) and `state.error=""` (`bridge.jsx:303`) -> `render` -> `message(... || "Ready")` (`panel.js:227`).

So any revision change after `finish` replaces the red failure text with "Ready" within 1.5 s, with no log line. Why `app.project.revision` could change after `finish` is the unprovable part: the failed native action runs between `call`'s own `state.stamp=stamp()` (`bridge.jsx:358`) and `finish`, and `finish` re-reads the stamp, so a normal sequence gives equal values. A later bump would have to come from AE itself (for example the effect's parameter/UI refresh after the failed call, or the user touching the project). The same mechanism would also wipe the success text ("N Target frames solved"), which `finish` also produces through `state.message` (`bridge.jsx:252`), so the user should see the same behaviour on success if this is the cause.

Other ways the text can be missed, all unproven and unlikely: user reads the footer only while a later `inspect` (tab click, selecting another layer, start-up `invoke("inspect")` at `panel.js:395`) has already replaced it; the `finish` script call failed (then an AE message box appears, not the dock).

## Root cause and why "the error path does exist" is still true

The error path exists and works (hops 1-7). The failure text is stored only in the status label and in `state.error`, and both are replaced by the next `inspect`, which the panel triggers by itself (stamp poll) and which is indistinguishable from a user-initiated refresh. Nothing makes a failure text sticky until the next real action.

## Minimal fix proposal (panel.js only; no native/engine/bridge change)

Goal: after an action fails, its text stays in the status line until the user starts the next action (any `invoke` other than `inspect`), or the selected layer changes.

1. `panel.js`, next to the other module state (near `let tab`/`lastLayer`): add `let kept = "";`.
2. `panel.js:227` (in `render`), old: `message(data.error||data.notice||data.message||"Ready",!!data.error);`
   new:
   ```js
   if (data.error && action !== "inspect" && action !== "read") kept = data.error;
   else if (data.layer !== lastLayer) kept = "";
   const shown = data.error || (action === "inspect" && kept) || data.notice || data.message || "Ready";
   message(shown, !!(data.error || (action === "inspect" && kept)));
   ```
   (`lastLayer` is updated later at `:235`, so the comparison sees the previous layer; first call has `lastLayer` undefined and `kept` empty, harmless.)
3. `panel.js` `invoke()` (start, after the `locked` guard at `:250-252`): `if (action !== "inspect") kept = "";` so the next real action (Analyse again, Render, Read settings) clears it. Tab clicks use `invoke("inspect")` and keep it, which is acceptable ("until the next action").
4. The `:230-236` engine-warning block already skips when `data.error`/`data.notice` exist; it does not need `kept` (an effect-menu pick on a red engine may still replace a kept error; acceptable and not part of this bug).

Old behaviour: a revision change after the failure turns the red text into "Ready" within 1.5 s. New behaviour: the red text stays until the next non-inspect action or a different layer. No effect on success text (`kept` is set only for errors), none on busy/progress text, none on how often `inspect` runs.

Optional one-line diagnostic if the maintainer wants to confirm the trigger first (not needed for the fix): in `panel.js:407` before `invoke("inspect")`, `message("refresh: "+state.stamp+" -> "+stamp, false)` for one run, then remove.

## Caveats

- No evidence either way about what the user saw besides "no error text"; if the status showed the stuck line "Analysing... Esc to cancel", the cause would be different (`finish` returning at `bridge.jsx:245` because `job` was null, or `poll` never answered). The log does not rule that out: it has the native failure line only. If so, the fix above would not help; a JSX-side trace in `finish` would be needed.
