# AE Retimer "checking out layer pixels failed (host error S17) (S12) (25 :: 241)" on project open

Status: DIAGNOSIS PARTIAL. Code path and error origin are established. The exact trigger cannot be
determined from the existing evidence; the missing evidence is named at the end. No reproduction was run.

## Evidence used
- Screenshot description from the user session (Kamino-3, ~12:40-12:55): dialog on opening
  `D:\ShiftloomBuild\r4-test\t20-ae\sample-copy.aep`, before any user action.
- Repo at 0c0644e: `after_effects_fr/RetimeAE.inl`, `after_effects_fr/FrameRepairAE.cpp`, `git log` of the Retimer.
- Kamino `C:\Users\Nick\AppData\Local\ShiftloomPlugins\logs\motion-align-ae.log` (627 KB, last write 12:27 local,
  last line 12:27:28 "analyseNow: publish done"). It contains no entry at all for 12:40-12:55 and no "S17" /
  "checking out" / "host error" line. It is the Motion Align 2 log only.

## What the message means
- The text "checking out layer pixels failed (host error N)" is produced in exactly one place that the Retimer uses:
  `after_effects_fr/FrameRepairAE.cpp:1982-1986`, `LayerPix::get()`. It calls
  `PF_SmartRenderCallbacks::checkout_layer_pixels(effect_ref, id, &w)` and, if the return code is not
  `PF_Err_NONE`, throws `refuse("checking out layer pixels failed (host error " + to_string(int(e)) + ")")`.
  So the number is the raw error code returned by After Effects from `checkout_layer_pixels`. The code prints a plain
  integer ("17"). The "S" in "S17" / "S12" is not produced by our code; it is AE's own formatting of the
  numbers in its error wrapper (not verified, AE docs do not describe it).
- 17 is not one of the PF_Err constants the SDK names (PF_Err_OUT_OF_MEMORY 4, PF_Err_INTERNAL_STRUCT_DAMAGED 512,
  INVALID_INDEX 513, ...). It is an AE-internal code. I cannot map it to a name from the repo or the SDK headers
  I am allowed to read; treat it as "host refused to hand out this checked-out layer".
- "(25 :: 241)" is AE's generic wrapper for a plug-in that returned an error plus a message: the Retimer catch block
  (`RetimeAE.inl:212-215`) calls `setMessage(out, "Shiftloom RIFE Retimer: " + what)` (sets
  `PF_OutFlag_DISPLAY_ERROR_MESSAGE`) and falls to `return PF_Err_INTERNAL_STRUCT_DAMAGED` (`RetimeAE.inl:223`).
  The prefix "Shiftloom RIFE Retimer:" in the dialog matches this path exactly. The 25/241 numbers are AE internals
  (not verified).

## Exact code path
1. Project open makes AE render the comp frame at the saved current time (thumbnail / viewer). Retimer layer 1.
2. `PF_Cmd_SMART_PRE_RENDER` -> `retimePre` (`RetimeAE.inl:52-126`). It reads params with `PF_CHECKOUT_PARAM`
   (ids 1-7, plus 8 added by T7, lines 53-61 and 86), computes the source frames `a`/`b` and `t` (lines 62-90) and,
   for each needed frame (1 frame when `t == 0`, 2 when `t > 0`; loop at :97), calls
   `checkout_layer(effect_ref, 0, k+1, &req, time, step, scale, &r)` (:110) with `req.rect = {0,0,in->width,in->height}`.
   Layer ids registered: 1 (frame `a`) and, only if `t > 0`, 2 (frame `b`). The result rects are intersected
   (:115-119) and stored; pre-render returns `PF_Err_NONE` (it did, otherwise the message would differ: a failing
   `checkout_layer` is returned as raw `e` at :112-113 with no "Shiftloom RIFE Retimer" text, and a failing parameter
   checkout would read "After Effects reported an error (n) during: Retime parameter").
3. `PF_Cmd_SMART_RENDER` -> `retimeRender` (`RetimeAE.inl:127-174`). `LayerPix a(in, x->cb, 1)`, `a.get()` at :134,
   and, if `data->t > 0`, `b.get()` at :137. One of these two `checkout_layer_pixels` calls returned 17.
   The dialog does not say which id.

So the failure is in the render phase, after a successful pre-render, on a pixel checkout of an id that
pre-render registered. It is not in parameter handling, so the "Interpolator added" theory has no direct support:
reading param 8 happens in pre-render (`RetimeAE.inl:86`) and would have failed with a "Retime parameter" message.

## Hypotheses (ranked, none confirmed)
1. The pre-render registered a layer checkout whose returned `result_rect` / `max_result_rect` was empty or not
   fully covering the request (a time outside the source layer's range: negative `at`, beyond footage, or the
   time/scale of the saved current time). AE then has no pixel buffer for that id and `checkout_layer_pixels` fails.
   The Retimer never rejects an empty `r.result_rect`: `retimePre` only intersects it (:115-118) and returns success.
   Typical on open because the saved current time can be a time not visited in the previous session (frames 9 and
   27 worked; the opening frame may have been 0, the end, or any frame with Speed != 100 or Repair mode).
   Consistent with the code; needs the actual frame/mode to confirm.
2. The first render at open runs while the layer's footage is not yet ready (the source mp4 is being reconnected
   or conformed), so pixel checkout is refused once. Would also be transient; the user said it happened on every open?
   The evidence only states "immediately on project open", not that a second render of the same frame fails.
3. Parameter-count change without a version bump. The Interpolator was added at 12-17 03:56 (commit 9cabeee)
   going from `num_params = 8` to 9 while `kEffectVersion` stayed 525825 (`FrameRepairAE.h:17`; PiPL unchanged).
   The saved .aep predates this. With an unchanged version AE has no signal to run a conversion for the Retimer,
   so the 9th stream is a default. This explains no pixel error by itself, and the dialog "effect control
   conversion required" in the earlier sessions was for "Shiftloom Motion Align 2" only, not the Retimer. Low
   likelihood as the cause of this dialog; it could, however, make AE misalign saved values in an older
   project (Mode/Speed read from the wrong stream), which would change `a`/`b`/`t` and make hypothesis 1 more likely.

## Is it harmful beyond the dialog?
No evidence of damage. A SmartFX render error only fails that frame render; nothing in this path writes project
data, the project is unchanged until saved, and the earlier session ended with Don't Save. The Retimer holds no
state beyond the frame. The dialog appears each time that frame is rendered, and the frame in the viewer is
missing/previous. Not shown to corrupt the .aep or the media.

## Missing evidence (needed to name the root cause)
The Retimer writes no log: `diag()` is a no-op in the Frame Repair adapter (`FrameRepairAE.cpp:130`) and the
Motion Align 2 log (`motion-align-ae.log`) has nothing between 12:27 and the dialog. Needed: the comp time at
which the dialog fired, the Retimer's Mode / Speed / Source frame values in the saved file, the layer's in-point /
stretch / footage length, and which id (1 or 2) failed. None are recorded anywhere.

## Minimal fix proposal
1. Make the failure diagnosable (first, tiny): `after_effects_fr/RetimeAE.inl`, in `retimePre` after
   `checkout_layer` (:110) and in `retimeRender` around `a.get()`/`b.get()`, write one line to a Retimer log
   (e.g. `%LOCALAPPDATA%\ShiftloomPlugins\logs\retimer-ae.log`): mode, `at`, `a`, `b`, `t`, time/step/scale,
   request rect, `r.result_rect`, `r.max_result_rect`, and the failing layer id. Old: no logging. New: one line per
   pre-render and per failed checkout.
2. Close the empty-rect hole (`RetimeAE.inl:112-119`): after each `checkout_layer`, if `r.result_rect` is empty,
   or does not cover `intersect(request, in size)`, do not proceed to render: set
   `x->output->result_rect = {}` (empty), `max_result_rect = r.max_result_rect`, free `data`, and return
   `PF_Err_NONE`. Old behaviour: success with a rect that may be empty, then render throws on the pixel checkout and
   AE shows a modal error. New behaviour: AE renders nothing (transparent) for a time with no source frame,
   no dialog.
3. In `retimeRender` (`RetimeAE.inl:127-137`) if `data` is null or a pixel checkout fails, `checkout_output`, clear
   the output to transparent and return `PF_Err_NONE` instead of throwing. Old: modal dialog on open. New: a
   transparent frame; failures stay in the new log from step 1.
4. Version safety for the added parameter (`FrameRepairAE.h:17` and the PiPL version of the Retimer): bump the
   Retimer's effect version when a param is added so AE converts older saved Retimers. This is separate from this
   dialog and needs its own check, since the PiPL is frozen and must match `kEffectVersion`; do not do it as part
   of this fix.

Steps 2 and 3 only reduce the dialog; they do not prove which hypothesis was true. Step 1 should ship with them so
a recurrence names the frame and mode.
