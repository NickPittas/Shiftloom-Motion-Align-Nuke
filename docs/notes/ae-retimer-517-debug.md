# AE Retimer "checkout_layer_pixels failed: param id 1 host error 517"

Status: DIAGNOSED from existing evidence (log + code + SDK header). Nothing reproduced, built or changed.

## Evidence
Kamino-3 `%LOCALAPPDATA%\ShiftloomPlugins\logs\retimer-ae.log`: 9 lines in total, all of this one kind. Host time zone is
"GTB Standard Time" (UTC+2 in December); the log stamps are UTC. The 16:42 local install is therefore 14:42Z.

| UTC stamp | prefix | mode / frame | req (host rect) | result |
|---|---|---|---|---|
| 10:43:51, 10:51:02, 14:15:21 | [Shiftloom RIFE Retimer] (old build) | mode 2, frame 0 | (0,0,1920,1080) | (0,0,113,64) |
| 14:16:46 | old | mode 1, frame 19 | (0,0,1920,1080) | (0,0,1920,1080) |
| 14:45:40 | [Shiftloom Retimer] (new) | mode 2, frame 0 | (-11,-6,124,70) | (0,0,113,64) |
| 14:51:38 | new | mode 1, frame 29 | (-192,-108,2112,1188) | (0,0,1920,1080) |
| 14:51:57.047 and 14:51:57.075 | new | mode 1, frames 9 and 32 | same | same |
| 15:56:06 | new | mode 2, frame 0 | (-11,-6,124,70) | (0,0,113,64) |

- 5 lines are from the new build (prefix, and all after 14:42Z). 4 are from the old build, so the T12 build did not remove the line.
- Only failures are logged (no success lines), so the rate against all renders is unknown. In the whole log there are 9 lines
  over about 5 hours of editing, i.e. a rare event, in bursts (two within 28 ms at 14:51:57).
- Pre-render succeeded every time (`layer1 ... result=` is filled in, non-empty, requests are the host's own rect). The failure is
  only in SmartRender, on checkout id 1 (frame `a`). `t=0` in every line, so id 2 is never involved.
- The pre-render rect, time (`frame/25`, step 1) and result are normal in every line, including the old 1920x1080 ones, so the
  request geometry is not the cause. The new rect (T12) changed nothing about the error.

## What 517 is
`third_party/ae-sdk/AfterEffectsSDK/Examples/Headers/AE_Effect.h:361` `PF_FIRST_ERR 512`; enum at :530-538 counts up from it:
512 INTERNAL_STRUCT_DAMAGED, 513 INVALID_INDEX, 514 UNRECOGNIZED_PARAM_TYPE, 515 INVALID_CALLBACK, 516 BAD_CALLBACK_PARAM,
**517 `PF_Interrupt_CANCEL`** ("Returned when user interrupts rendering"). So 517 is not a failure of the checkout arguments:
After Effects tells the effect that this render was cancelled (user edited a parameter, scrubbed, changed time, or closed/changed
the viewer while the frame was still rendering). The bursts match: two renders cancelled 28 ms apart while scrubbing.
Confidence: high (about 90 percent). The code, SDK header, "t=0 / non-empty valid rects" and the rarity all agree. Not
directly observed: AE does not document which callbacks return it, but returning it from checkout is the standard cancel path.

The earlier dialog "S17 / 25 :: 241" (docs/notes/ae-retimer-s17-debug.md) is most likely the same code (517 shown truncated by AE's
error wrapper) thrown through `refuse()` on project open; 80f3643 already changed that to return the host error unchanged.

## Code
`after_effects_fr/RetimeAE.inl`:
- :250 `x->cb->checkout_layer_pixels(in->effect_ref, p.id, &p.w)` with p.id 1 and 2 (the `LayerPix a(...,1), b(...,2)` at :246 are the same
  ids as the pre-render `checkout_layer(..., 0, k + 1, ...)` at :192, so IDs and rect are consistent with pre-render).
- :252-255 logs every non-zero return, including cancel; :256-257 returns it to AE unchanged (correct behavior).
- Pre-render (:128-235) is fine: time via `makeCoTime`, rect from `output_request`, empty path :207-218 only for empty rects.

## Effect on the user
None visible. The error goes back to AE, which discards that cancelled render and renders again. No dialog (none was seen), no black
or wrong frame (the frame is not written: render returned before `checkout_output`). The log line is noise, not a defect.

## Minimal fix (not implemented)
In `RetimeAE.inl` `grab` lambda (:249-258): do not log when `ce == PF_Interrupt_CANCEL`:
change the condition at :252 `if (ce)` to `if (ce && ce != PF_Interrupt_CANCEL)`. Keep `return ce;`. Optionally do the same for the
pre-render log at :201 (`if (e)` ... `retimeLog`, keep `return e`). Behavior is otherwise correct and must not change.
