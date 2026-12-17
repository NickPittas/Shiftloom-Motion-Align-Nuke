# AE panel "Frame N" label: debug (code and existing evidence only)

## Cause
The label is the `#sample` output (`after_effects/cep/index.html:34`), written only by `sample(t, commit)` in `after_effects/cep/panel.js:179-201`. Line 181: `"Frame "+Math.round(t/state.fd)`.

`t` is one of two things:
- Comp time. `state.time = c.time` and `state.fd = c.frameDuration` (`host/bridge.jsx:71`), where `c` is the layer's containing comp. It is sent on every inspect/action render (`panel.js:227` `sample(data.time,false)`), after a seek (`panel.js:370`), and on `pointerleave` (`panel.js:391`). It is comp time in seconds divided by the comp frame duration, rounded. It has no layer or source offset and no comp start-frame offset. The frame rate basis is the comp's, the same value the marker code uses (`bridge.jsx:400`, `changeMarker`, uses `containingComp.time`).
- The hover position. `graph.onpointermove` (`panel.js:379-382`) calls `sample(graphTime(e),false)` whenever the pointer is over the strip and no drag is active. `graphTime` (`panel.js:343-346`) maps the pointer X to `start..end`, the layer in/out range. The label then shows the frame under the mouse. It is not snapped to AE's playhead, and nothing marks it as a hover value.

## Why 21 at timeline 20
It is not an off-by-one, an fps mismatch (24 vs 25) or a layer offset. Comp time and the label agree: after Mark, the render path set `sample(data.time)` and read "Frame 20 · Marker", matching AE's 00020 and the marker at 20. The "Frame 21" and "Frame 22" values were hover samples. The mouse was resting over the strip, so `pointermove` fired and replaced the label with the frame under the pointer. The mark action re-rendered and reset the label to comp time (20).

This also explains the earlier "Frame 44 -> 22 without AE moving" report: moving or wheeling over the strip is a hover sample, and AE's playhead is deliberately not moved (only click or drag, `pointerdown`/`pointermove` with capture, or ArrowLeft/ArrowRight call `seek`).

The wheel itself has no handler (no `wheel` listener anywhere in `panel.js`). It changes the label only by causing a `pointermove` (the pointer drifting or Chromium's synthetic move after scroll/layout), so the exact trigger is unverified. I did not view the Kamino screenshots. The mechanism, a hover sample replacing the label, is certain from the code.

## Bug or intended?
The hover sampling is intentional: it previews which mapping row (Target/Source, marker kind) sits under the pointer, and `pointerleave` restores the playhead value. The defect is presentation. The hover value and the playhead value use the same "Frame N" text. A user acting on the AE timeline therefore sees a label that disagrees with the current frame, and cannot tell which one it is. The disagreement is real for the user, and the data is correct. Treat it as a small UX bug. The user decides UX, so this fix needs a decision from the user (see memory "user decides UX"). It is not a data or marker bug.

## Minimal fix (proposal, not applied)
Label hover samples differently so they cannot be mistaken for the current frame:
1. `panel.js:179`: `function sample(t, commit) {` -> `function sample(t, commit, hover) {`
2. `panel.js:181`: `let text="Frame "+Math.round(t/state.fd);` -> `let text=(hover?"Pointer frame ":"Frame ")+Math.round(t/state.fd);`
3. `panel.js:381`: `else if(pointer===null)sample(graphTime(e),false);` -> `else if(pointer===null)sample(graphTime(e),false,true);`

Alternative (needs a UX decision): do not rewrite the label on hover at all, and show the hover frame in a separate element or the canvas tooltip.

## Not the cause (checked)
- `bridge.jsx:271` `seek` rounds `time/c.frameDuration`, with no offset.
- Marker placement (`bridge.jsx:400-408`) uses `c.time` exactly, consistent with the label after the mark.
- Comp frame rate and start frame are not recorded in the evidence. They are irrelevant here, since both label and AE use comp frame numbers (displayed start 0, as 20 = 20).
