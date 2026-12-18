# After Effects: FPS mode for the Retimer, and Split layers — plan r1 (2026-12-18)

Status: awaiting the one review, then the user's approval. After Effects only (user: "that part only has to be for After Effects. Nuke doesn't need that").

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

**F2 Effect.** Mode gets a fourth choice at the end: `Speed|Source frame|Repair|FPS` (existing numbers keep their meaning). Two parameters are added at the end, existing ids unchanged: id 9 slider `FPS` (valid 0 to 1000, slider 0 to 240, default 0 = the clip's own rate, cannot vary over time, supervised) and id 10 float `Applied FPS` (hidden, default 0, cannot vary over time; the F the layer's length currently stands for, 0 = unscaled). Mode also becomes supervised. `num_params` = 11.

**F3 Picture.** In mode 4, with `fps` from parameter 4 and `now = time*fps`: `at = F > 0 ? now*fps/F : now`, with the same 1e-3 snap to a whole frame as Source frame mode. Everything after that line is unchanged.

**F4 Length.** One ExtendScript function `conformFPS(layer, retimer, F)`, all in one undo step:
1. `N = 1/source.frameDuration`; refuse a still or a layer with stretch other than 100 ("Set the layer's Stretch to 100% first."). F = 0 means N.
2. Old scale `k0 = Applied FPS > 0 ? Applied FPS/N : 1`; new scale `k1 = F/N`. If Time Remap is on and Applied FPS is 0, refuse ("Turn Time Remapping off first."): that remap belongs to the user.
3. `in0`, `out0` = the layer's in and out points, `a = (in0 - startTime)/k0`, `len = (out0 - in0)/k0`.
4. If k1 is not 1: turn Time Remap on if it is off (AE's own two keys 0 to duration stay as they are, so the effect still reads the original frames at their original times; it is on only because AE does not let a layer run past the end of its footage otherwise). If k1 is 1: turn Time Remap off.
5. `startTime = in0 - a*k1`, `inPoint = in0`, `outPoint = in0 + len*k1` rounded to whole comp frames. The first visible picture stays the same and stays at the same place.
6. Set parameter 4 to N, 9 to F, 10 to F (0 when k1 is 1), Mode to 4.
The comp's length and the other layers are not changed. If the clip now ends after the comp, the panel line says so.

**F5 Where it runs.** (a) Panel: the row `Source fps / Apply fps` becomes `FPS / Use FPS`, showing parameter 9, or N when it is 0. The Source fps parameter stays in Effect Controls; Analyse and Create Retimer already set it. (b) Effect Controls: a new `PF_Cmd_USER_CHANGED_PARAM` case in the Retimer for id 9, or for id 1 when the new Mode is FPS, runs the same function through `AEGP_ExecuteScript`, the way `ExportRetime.inl` does. It finds its own layer and effect through the same suites as `FrameRepairAE.cpp:2145`. The script text is duplicated once in C++ with a comment naming its twin, because the panel may be closed.

**F6 With an analysis.** FPS works on the clip itself. While FPS is chosen, the Source frame keys from Analyse are kept but not used.

**S1 Button.** `Split layers` on the Motion Align tab, directly under `Create Retimer` / `Reset to analysis`. Runs when the layer has the plug-in-made Retimer in Source frame mode with at least one key and parameter 4 above 0; otherwise one line: "Analyse first." Refuse Time Remap on or stretch other than 100 with one line.

**S2 Sections.** From the Retimer's current keys (hand edits included), on comp frames inside the layer's in and out points and the comp:
- A frame is *plain* when it carries a key with a whole value (within 1e-3), or lies between two neighbouring keys, both whole, whose value grows by exactly 1 for each comp frame (within 1e-3).
- Neighbouring plain frames are one section while the value grows by exactly 1 per comp frame; a jump starts a new section.
- Every other run of frames is a gap section (including frames before the first or after the last key, which the Retimer holds), so the picture stays the same on every frame.

**S3 Layers.** The original layer stays, with Motion Align 2, its analysis and its Retimer, switched off, at the bottom. Above it, in time order, one layer per section:
- Gap: a copy without Motion Align 2, Retimer and its keys kept, trimmed to the gap's frames.
- Plain: a copy without Motion Align 2 and without the plug-in-made Retimer, trimmed to the section, with Time Remap: value `(v + 0.5)/rate` at each comp frame time of the section's first and last frame, linear (one key for a one-frame section), `rate` = parameter 4. The half frame keeps AE from landing on a neighbouring frame, and the remap shows one AI frame per comp frame for a 24 fps clip in a 25 fps comp. Where the footage allows, the two keys sit further out on the same line, so the layer can be dragged longer.
- In and out points are whole comp frames: the next section starts exactly where the last one ends. `startTime` is never changed, so other animated properties, masks and effects stay in place.
- Names: `<layer> 1-10` for plain, `<layer> 11-12 Retimer` for gaps (comp frame numbers from the layer's first visible frame, counted from 1). Frame Blending off on the plain layers.
- To copy fast: copy the original once, remove Motion Align 2, and make the gap copies from that; make the plain copies from one copy without the Retimer.

**S4** One undo step. On an error, every layer made so far is removed and the original is left as it was. The original stays selected. End line: "Split into 8 clips and 7 Retimer layers."

## 4. Not in this plan
Nuke. Changing the comp's frame rate or length. Scaling the analysis keys with FPS. Joining split layers again (undo does that). Any change to Analyse, Frame Repair, Speed, Source frame or Repair.

## 5. Order of execution and tasks
1. (solution review) one independent review, findings applied here. 2. (approval) the user. 3. (implementation) T1, then T2, then T3. 4. (build) T4. 5. (final review) T5. 6. (verification) T6.

- [ ] **T1 Retimer FPS mode.** Owner: Implementer (hard). Scope: `after_effects_fr/RetimeAE.inl` only (`retimeParams`, `retimePre`, a new user-change handler, `EffectMain` switch), plus moving or reusing the plug-in id / suite helpers of `FrameRepairAE.cpp` if the Retimer cannot reach them. Input: F1-F4, F5b, F6. Actions: [ ] choice and two parameters; [ ] F3; [ ] handler and script. Verification owner: Reviewer. Deliverable: commit. DONE: the code does F2, F3, F4 and F5b, and modes 1-3 are unchanged line for line in `retimePre`. FAIL/stop: AE needs a different `out_flags` value than the PiPL holds; report it, do not change the PiPL silently. Next: T2.
- [ ] **T2 Panel FPS.** Owner: Implementer (small). Scope: `after_effects/cep/index.html`, `panel.js` (the `fps` field and the mode name list), `host/bridge.jsx` (`setFPS` replaced by `conformFPS`, `readTiming` for mode 4, signature list 1..10). Input: T1's parameter numbers, F4, F5a. DONE: Use FPS switches Mode to FPS and changes the length; the graph shows `now*N/F`; the mode name reads FPS; an edit in Effect Controls shows in the panel. FAIL: any other button's behaviour changes. Verification owner: Reviewer. Deliverable: commit. Next: T3.
- [ ] **T3 Split layers.** Owner: Implementer (hard). Scope: `after_effects/cep/index.html`, `panel.js` (button only), `host/bridge.jsx` (new `splitLayers`, one action line). Input: S1-S4. DONE: S1-S4 are in the code and every frame of the original's visible range is covered by exactly one new layer. FAIL: a section rule needs data the keys do not hold; stop and report. Verification owner: Reviewer. Deliverable: commit. Next: T4.
- [ ] **T4 Build and install.** Owner: Implementer. Scope: Kamino-3, the existing source copy and build folder, the repo's `build-ae.ps1` and `install-ae.ps1`. Before: no other build there, AE closed, disk checked. DONE: build passes, installed files match by hash. FAIL: build error: stop, report the exact text, change no flags. Verification owner: Orchestrator (hashes). Deliverable: build output and hashes. Next: T5.
- [ ] **T5 Final review.** Owner: Reviewer (not T1-T3's implementer). Scope: the exact diff of T1-T3 against section 3. DONE: no acceptance-blocking finding open. FAIL: a finding that changes section 3 goes to the user. At most three rounds. Deliverable: review note. Next: T6.
- [ ] **T6 Check in After Effects.** Owner: Verifier, a low-cost model, with the full inline desktop procedures of the project rules in its prompt; never save over a user project. Verification owner: Verifier; evidence: values read back by script plus screenshots. Actions: [ ] a 25 fps and a 24 fps clip at 120 and at 12, from the panel and from Effect Controls: read back in and out points, Mode and keys; compare the picture at the first, middle and last frame; [ ] 120, then 12, then the clip's own rate: the original length is back; [ ] one analysed shot: before the split write down which AI frame each comp frame shows, split, and compare every frame's picture with the one before the split; [ ] read back all in and out points: no hole, no overlap; [ ] one undo restores the single layer. DONE: all pass. FAIL: any frame differs, any hole or overlap, or a length off by more than one comp frame. Deliverable: results note. Next: report to the user; a release only when the user asks.

Feature DONE: T1-T6 done, review passed, nothing open.
