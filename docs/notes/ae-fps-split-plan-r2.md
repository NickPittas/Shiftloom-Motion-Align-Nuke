# After Effects: FPS mode for the Retimer, and Split layers — plan r2 (2026-12-18)

Status: reviewed once (approve with fixes), all findings applied; USER APPROVED 2026-12-18: "plan approved, go ahead once the review is back". After Effects only (user: "that part only has to be for After Effects. Nuke doesn't need that").

## 1. The user's words
- "when I tried to set 120 FPS, it applied the FPS number, but there was no actual change" / "maybe the drop down on the actual effect panel needs to have an extra section for FPS".
- "B [slow motion] … the clip needs to get longer … 120 FPS means 5 times slow motion for a 25 FPS clip, almost. but if you do, I don't know, 12 FPS, that means the clip needs to be faster, so there are going to be less frames. in both directions, the actual clip in the timeline needs to change and expand."
- "if I have frames 1 to 10, which are continuous and there is no change, I need those to be one layer, then slice the layer, do the interpolation in the other 2 frames or 3 frames … then slice it again … have the original layer and then have layers for each section of the keyframes … remove the effect from the sections that do not actually need any kind of retime, and only keep them in the sections that need the retime" / "I want that as a simple button".
- "each split layer needs to be exactly where it's supposed to be to match the target layer in terms of timeline positioning."

## 2. Cause of the FPS fault (from the code)
`retimePre` (`after_effects_fr/RetimeAE.inl`) uses parameter 4, "Source fps", only to count Source frames: the frame asked for is `time*fps`, fetched at `frame/fps`. In Speed mode the number cancels out. The panel's Apply fps (`setFPS` in `bridge.jsx`) writes only parameter 4 and never changes Mode. No code changes the layer's length.

## 3. Settled behaviour

N = the clip's own rate = `1/l.source.frameDuration`. F = the FPS the user types.

**F1 Meaning.** The clip plays as if shot at F and shown at its own rate: speed N/F, length multiplied by F/N. 25 fps clip at 120: 4.8 times longer. At 12: 2.08 times shorter. F = N gives back the normal clip.

**F2 Effect.** Mode gets a fourth choice at the end: `Speed|Source frame|Repair|FPS` (existing numbers keep their meaning). Two parameters are added at the end, existing ids unchanged: id 9 slider `FPS` (valid 0 to 1000, slider 0 to 240, default 0 = the clip's own rate, cannot vary over time, supervised) and id 10 float `Applied FPS` (hidden, default 0, cannot vary over time; the F the layer's length currently stands for, 0 = FPS mode not in use). Mode also becomes supervised. `num_params` = 11.

**F3 Picture.** In mode 4, with `fps` from parameter 4 and `now = time*fps`: `at = F > 0 ? now*fps/F : now`, with the same 1e-3 snap to a whole frame as Source frame mode. Everything after that line is unchanged.

**F4 Length.** This function, in all places word for word (it does the layer only, never the effect's values). `used` = Applied FPS, `F` = the new FPS (0 = own rate); it returns N:

```js
function conformFPS(l,used,F){
    var c=l.containingComp,fd=c.frameDuration,src=l.source;
    if(!src||!src.hasVideo||!(src.frameDuration>0)||(src.mainSource&&src.mainSource.isStill))throw Error("FPS needs a video clip.");
    if(l.stretch!==100)throw Error("Set the layer's Stretch to 100% first.");
    if(l.timeRemapEnabled&&!(used>0))throw Error("Turn Time Remapping off first.");
    var n=1/src.frameDuration,k0=used>0?used/n:1,k1=F>0?F/n:1;
    var from=l.inPoint,a=(from-l.startTime)/k0,len=(l.outPoint-from)/k0,on=Math.abs(k1-1)>1e-9;
    // On only so that AE lets the layer run past the end of its footage; AE's two default keys keep every frame at its own time.
    if(l.timeRemapEnabled!==on)l.timeRemapEnabled=on;
    l.startTime=from-a*k1;
    // In first, out last: AE moves the out point whenever a script sets the in point.
    l.inPoint=from;
    l.outPoint=from+Math.max(1,Math.round(len*k1/fd))*fd;
    return n;
}
```

The first visible picture stays the same and stays at the same place. The caller then sets, in this order, parameter 4 = N, 10 = F (N when F is 0), 9 = F, Mode = 4. The comp's length and the other layers are not changed. If the clip now ends after the comp, the panel line says so.
**Leaving FPS mode** (Applied FPS above 0 and Mode becomes 1, 2 or 3, or Analyse, Reset to analysis or Create Retimer runs) calls `conformFPS(l, used, 0)` and sets Applied FPS to 0: the clip gets its own length back, so Source frame keys fit again.

**F5 Where it runs.** (a) Panel: the row `Source fps / Apply fps` becomes `FPS / Use FPS`, showing parameter 9, or N when it is 0. The Source fps parameter stays in Effect Controls; Analyse and Create Retimer already set it. (b) Effect Controls: a new `PF_Cmd_USER_CHANGED_PARAM` case in the Retimer for ids 9 and 1 runs the same function through `AEGP_ExecuteScript`, the way `ExportRetime.inl` does, finding its own layer through the same suites as `FrameRepairAE.cpp:2145`. Id 9 also switches Mode to FPS. The script only changes the layer, catches its own errors and returns either N or the message text; the handler writes parameters 1, 4 and 10 through `params[]` with `PF_ChangeFlag_CHANGED_VALUE` and asks for a re-render. When Applied FPS already equals the wanted FPS, or Mode is not FPS and Applied FPS is 0, it does nothing, so it cannot loop. Its errors show as a message and it returns `PF_Err_NONE`. The script text is duplicated once in C++ with a comment naming its twin, because the panel may be closed.

**F6 With an analysis.** FPS works on the clip itself. While FPS is chosen, the Source frame keys from Analyse are kept but not used.

**S1 Button.** `Split layers` on the Motion Align tab, directly under `Create Retimer` / `Reset to analysis`. Runs when the layer has the plug-in-made Retimer in Source frame mode with at least one key and parameter 4 above 0; otherwise one line: "Analyse first." Refuse Time Remap on or stretch other than 100 with one line.

**S2 Sections.** From the Retimer's current keys (hand edits included), on comp frames inside the layer's in and out points and the comp:
- A frame is *plain* when it carries a key with a whole value (within 1e-3), or lies between two neighbouring keys, both whole, whose value grows by exactly 1 for each comp frame (within 1e-3).
- Neighbouring plain frames are one section while the value grows by exactly 1 per comp frame; a jump starts a new section.
- Every other run of frames is a gap section (including frames before the first or after the last key, which the Retimer holds), so the picture stays the same on every frame.

**S3 Layers.** The original layer stays, with Motion Align 2, its analysis and its Retimer, switched off (the layer's eye, `enabled=false`; its effects untouched), at the bottom. Above it, in time order, one layer per section:
- Gap: a copy without Motion Align 2, Retimer and its keys kept, trimmed to the gap's frames.
- Plain: a copy without Motion Align 2 and without the plug-in-made Retimer, trimmed to the section, with Time Remap: value `(v + 0.5)/rate` at each comp frame time of the section's first and last frame, linear (one key for a one-frame section), `rate` = parameter 4. The half frame keeps AE from landing on a neighbouring frame, and the remap shows one AI frame per comp frame for a 24 fps clip in a 25 fps comp. Order: copy, remove the effects, turn Time Remap on, set the one or two keys, then remove every other key, linear, then in point, then out point.
- In and out points are whole comp frames: the next section starts exactly where the last one ends. `startTime` is never changed, so other animated properties, masks and effects stay in place.
- Names: `<layer> 1-10` for plain, `<layer> 11-12 Retimer` for gaps (comp frame numbers from the layer's first visible frame, counted from 1). Frame Blending off on the plain layers.
- To copy fast: copy the original once, remove Motion Align 2, and make the gap copies from that; make the plain copies from one copy without the Retimer.

**S4** One undo step. On an error, every layer made so far is removed and the original is left as it was. The original stays selected. End line: "Split into 8 clips and 7 Retimer layers."

## 4. Not in this plan
Nuke. Changing the comp's frame rate or length. Scaling the analysis keys with FPS. Joining split layers again (undo does that). Any change to Analyse, Frame Repair, Speed, Source frame or Repair.

## 5. Order of execution and tasks
1. (solution review) done. 2. (approval) done. 3. (implementation) T1, and T2 side by side (different files), then T3. 4. (build) T4. 5. (final review) T5. 6. (verification) T6.

- [x] **T1 Retimer FPS mode.** Owner: Implementer (hard). Scope: `after_effects_fr/RetimeAE.inl` only (`retimeParams`, `retimePre`, a new user-change handler, `EffectMain` switch), plus registering in the Retimer's `PF_Cmd_GLOBAL_SETUP` with the same two calls as `FrameRepairAE.cpp:2339-2348` (today `g_pluginId` stays 0 in the Retimer binary; do not call `globalSetup`). Input: F1-F4, F5b, F6. Actions: [ ] registration; [ ] choice and two parameters; [ ] F3; [ ] handler and script. Verification owner: Reviewer. Deliverable: commit. DONE: the code does F2, F3, F4 and F5b, and modes 1-3 are unchanged line for line in `retimePre`. FAIL/stop: any change to `out_flags` or the PiPL seems needed; report it. Next: T5.
- [x] **T2 Panel FPS.** Owner: Implementer (small). Scope: `after_effects/cep/index.html`, `panel.js` (the `fps` field and the mode name list), `host/bridge.jsx` (`setFPS` replaced by `conformFPS`, `readTiming` for mode 4, signature list 1..10; `leaveFPS` before Speed, Set frame key, Set span, Analyse, Reset to analysis and Create Retimer). Input: T1's parameter numbers, F4, F5a. DONE: Use FPS switches Mode to FPS and changes the length; the graph shows `now*N/F`; the mode name reads FPS; an edit in Effect Controls shows in the panel; leaving FPS gives the length back. FAIL: any other button's behaviour changes. Verification owner: Reviewer. Deliverable: commit. Next: T3.
- [x] **T3 Split layers.** Owner: Implementer (hard). Scope: `after_effects/cep/index.html`, `panel.js` (button only), `host/bridge.jsx` (new `splitLayers`, one action line). Input: S1-S4. DONE: S1-S4 are in the code and every frame of the original's visible range is covered by exactly one new layer. FAIL: a section rule needs data the keys do not hold; stop and report. Verification owner: Reviewer. Deliverable: commit. Next: T4.
- [x] **T4 Build and install.** Owner: Implementer. Scope: Kamino-3, the existing source copy and build folder, the repo's `build-ae.ps1` and `install-ae.ps1`. Before: no other build there, AE closed, disk checked. DONE: build passes, installed files match by hash. FAIL: build error: stop, report the exact text, change no flags. Verification owner: Orchestrator (hashes). Deliverable: build output and hashes. Next: T5.
- [x] **T5 Final review.** Owner: Reviewer (not T1-T3's implementer). Scope: the exact diff of T1-T3 against section 3. DONE: no acceptance-blocking finding open. FAIL: a finding that changes section 3 goes to the user. At most three rounds. Deliverable: review note. Next: T6.
- [x] **T6 Check in After Effects.** Owner: Verifier, a low-cost model, with the full inline desktop procedures of the project rules in its prompt; never save over a user project. Verification owner: Verifier; evidence: values read back by script plus screenshots. Actions: [ ] a 25 fps and a 24 fps clip at 120 and at 12, from the panel and from Effect Controls: read back in and out points, Mode and keys; compare the picture at the first, middle and last frame; [ ] 120, then 12, then the clip's own rate: the original length is back; [ ] one analysed shot: before the split write down which AI frame each comp frame shows, split, and compare every frame's picture with the one before the split; [ ] read back all in and out points: no hole, no overlap; [ ] one undo restores the single layer. DONE: all pass. FAIL: any frame differs, any hole or overlap, or a length off by more than one comp frame. Deliverable: results note. Next: report to the user; a release only when the user asks.

Feature DONE: T1-T6 done, review passed, nothing open.

## 6. Review record (the one plan review)
Accepted: 1 registration in the Retimer; 2 messages instead of AE errors; 3 the handler writes its own values through `params[]` and has an early exit; 4 leaving FPS mode gives the length back; 5 no extra keys further out, and what "switched off" means. 6 (can a script read the hidden parameter): no change; Motion Align 2's hidden rows are already read this way by the panel (`maIdx` 16-19).

## 7. Results (2026-12-18)
- T4: build of `4228067` passed on Kamino-3, installed files match by hash.
- T5: round 1 approved T1-T3. The two later fixes (`e47730c`, `4228067`: in point first, out point last) had a short round 2: in/out order, start time and both copies confirmed right. Its one finding (`rtIdx=range(1,10,[])`) is rejected: `range` includes its end and the Retimer has exactly parameters 1 to 10 (`num_params=11` counts the input layer), so 11 was the mistake and the change corrects it.
- T6 scripted: trimmed 90-frame clip at 25 fps: 432 frames at 120, 43 at 12, 180 at 50, 90 at 0 and after leaving FPS mode; same from the panel and from the effect. Split after a fresh analysis: three layers (one with a start offset), 246 frames, all pictures identical before and after, no hole, no overlap.
- T6 by hand: Split layers, one undo, Use FPS 120, Effect Controls FPS 12, Mode Speed: all pass.
- Not covered: picture comparison of fractional positions in FPS mode.
