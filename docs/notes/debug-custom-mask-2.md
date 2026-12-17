# Debug 2: Custom Mask does not work (Kamino-3, installed build dc64983e over bc64ee17)

Role: debug only. Nothing built, edited, installed or committed. AE was NOT touched (see Blocked). Paths: S = `D:\ShiftloomBuild\ma-ae-src-bc64ee17\`.

## Verdict in five lines

1. **Root cause found, and it is not the mask pixels.** The Custom Mask Analyse publishes fine, but the effect can never RENDER afterwards. Every Target frame inside the analysed range refuses with: "Shiftloom Motion Align: Target frame N no longer matches the analysis (mask changed). Press Analyse again." (AE error 516 dialog, viewer goes black). The render path demands a mask picture it cannot read.
2. **Proof it happened:** the existing screenshot `D:\ShiftloomBuild\r4-test\t20-ae\sample-check-2-screens-vKK9vU\53-c3-progress.jpg` (c3 run, 22:01Z, Custom Mask / Alpha / layer 2) shows the AE dialog "Shiftloom Motion Align 2: Shiftloom Motion Align: Target frame 21 no longer matches the analysis (mask changed). Press Analyse again. (516)" with the status text "Analysed: some frames uncertain. 50 Target frames solved" and "Custom Mask: empty on 13 frames; General used there." and a black comp viewer at frame 21. `55-c3-stable.jpg` and `64-c4-outcome.jpg` (c4, Detect cuts on) show the same black viewer. The earlier statement "no failure is visible" (debug-custom-mask.md) was wrong because that debug had no screenshots of the c3/c4 runs.
3. It is independent of when the mask starts: rows 0-7 (mask empty) and rows 8-44 (mask present) go through the same check, so every frame fails. The user's "does not start at frame 1" was a guess at the cause.
4. Q1 (Object Matte's real alpha vs. what the plugin read) is **BLOCKED**: After Effects is no longer running on Kamino-3 and the bridge heartbeat is stale (details below). Q2/Q3 as asked are answered statically; they are not the cause of the failure.
5. Smallest fix: skip the render-time mask verification for AE (4 lines, below). Confidence in the root cause: high (code + screenshot agree on the exact message and frame).

## Why it fails (proof, file:line)

Render, shared engine `engine/perf/Reconstruction.cpp`:
- `:20-26 verified()`: reads the role through `s.reader->read(...)`, then `s.identity->verify(...)`. If either fails it calls `stale()` (`:15-18`), whose text is exactly the dialog text; for `Role::Mask` the reason word is "mask changed" (`:21`).
- `:116  if (a.settings.matchMask) verified(s, Role::Mask, frame, frame);` runs for every row of the analysis, in `renderRow`, before anything is produced.

AE sets matchMask for Custom Mask and saves it in the analysis:
- `after_effects_ma2/MotionAlign2AE.cpp:2421  request.settings.matchMask = customMask;`; the field is archived at `engine/perf/Analysis.cpp:125` and parsed back at render (`MotionAlign2AE.cpp:3568-3571`), so it is true at render time.

The AE render side has no mask at all:
- `MotionAlign2AE.cpp:3407-3432 RenderFrameReader::read`: only `Role::Target` and the Source donor ordinals are handled. A `Role::Mask` request falls into the Source branch; the frame number (the Target frame, 21) does not equal the donor ordinals, so it sets `error = "a Source frame that the saved result does not record was requested"` and returns false. (If the ordinal happened to equal a donor, it would return a SOURCE picture as the mask.)
- `:3583-3585`: `AeIdentity identity(dummyT, dummyS);` constructs the identity with `mask_ = nullptr` and an empty `maskExpected`, and the loop at `:3585` fills only the Target/Source `expected` digests. `AeIdentity::verify` (`:1816-1820`) returns `mask_ && it != maskExpected.end() && ...`, i.e. always false at render.
- PreRender/SmartRender (`:3318-3352`) check out only the Input and Target (and donors); no mask checkout exists. The design comment at `:1721-1724` says the AE mask is "an ANALYSIS input only ... never named in any output's required keys, so a mask edit can never break playback". `Reconstruction.cpp:116` contradicts that: it was written for Nuke (where the mask is wired at render) and is shared.

Result: for any Custom Mask analysis made in AE, every render of the effect throws; General/People/Face/Lips are unaffected (matchMask false), which is why those worked.

## Q1. Object Matte alpha on layer 2 at frames 0, 4, 8, 25, 40: BLOCKED

- `Get-Process` on Kamino-3: no `AfterFX` process (the brief's PID 57768 is gone). Both MCP calls (`layer/get`, `inspect/get capabilities`) returned "After Effects bridge is unavailable (heartbeat is stale)". I did not relaunch AE (rule: no relaunch after an unexpected state, no second AE; the MCP panel also needs a mouse to re-arm, which I do not have). Nothing was changed in AE, nothing to restore.
- Static facts that could be established from the private copy `sample-copy.aep` (read-only parse, scripts `scan_aep.py`..`scan4.py` in `D:\ShiftloomBuild\r4-test\mask-debug\`) and the earlier inventory (`t20-ae\sample-check.md`, C0 table):
  - Layer id 31 (= the bound mask layerId 31) is comp 3 layer 2, in 0 s, out 1.8 s (46080/25600), start 0, effect `ADBE Samurai` (Object Matte). Layer id 32 (layer 1) has the same span. No native masks. So the layer covers comp frames 0-44; rows 45-49 are absent by span (5 rows), and rows 0-7 are NOT absent by span. They are absent because the alpha read there is (near) empty: weight < 0.001 (`Dispatch.cpp:1372`).
  - The .aep holds Object Matte's parameters only (no matte pixels), so the real alpha per frame cannot be recovered from the file.
- What the plugin read: rows 0-7 absent, 8-44 present, row 25 bbox [811 608 909 705] = 98x97 px (`boxOf` is the bbox of mask >= 0.5 on the canvas, `Dispatch.cpp:986-1002`). Not comparable to AE's visible matte without AE running. Q1 stays open until AE is back.

## Q2. Why the checkout might not match Object Matte (static)

Candidates, none is the cause of the reported failure:
- Layer checkout path: `AeFrameReader::read` mask branch (`:1947-1948, 1964-1972`) uses `AEGP_NewFromLayer` on the mask layer (SDK `AE_GeneralPlug.h:5569`: EffectsToRender = all, i.e. effects and masks) + `AEGP_RenderAndCheckoutLayerFrame`, project bit depth, downsample 1x1 (`:1966-1967`). That is the layer's "All Effects" output, which is what a track matte would use. No evidence it differs from Object Matte's displayed alpha.
- Layer time: `AEGP_ConvertCompToLayerTime` (`CompCanvas.inl:323-326`), start 0 for this layer, so comp time = layer time. Fine.
- Premultiplied: AE worlds are premultiplied, alpha read as `px[3]` (`Canvas.cpp:91-93`), no issue for an effect output.
- Object Matte may need its own analysis/propagation state: possible, cannot be tested without AE.

## Q3. If the matte really is empty on frames 0-7 and small on 25

Then the analysis behaviour is correct: "Custom Mask: empty on 13 frames; General used there." is the planned warning. But the user would still see a black/erroring comp after Analyse, because of the render failure above. So the plugin's overall behaviour is NOT correct for this setup regardless of Q1.

## Q4. Smallest fix (for a separate implementer)

Do not verify the mask at render in AE (the mask is analysis-only; the saved analysis already carries the per-row mask digests/boxes).

1. `engine/perf/Reconstruction.h:11-18` (struct `RenderSources`): add `bool verifyMask = true;` (default keeps Nuke behaviour).
2. `engine/perf/Reconstruction.cpp:116`: `if (a.settings.matchMask && s.verifyMask) verified(s, Role::Mask, frame, frame);`
3. `after_effects_ma2/MotionAlign2AE.cpp` near `:3589-3594`: after `sources.sourceFormat=...;` add `sources.verifyMask = false;`
4. Check there is no other `Role::Mask` reader at render: grep showed only `Reconstruction.cpp:116` (done). Nuke's `RenderSources` users keep the default true (not edited).

Acceptance (live, by the owner after build): Custom Mask Analyse on `T20 Run 10 Base` layer 2, then the viewer at frames 0, 21, 44 renders (no 516 dialog), and the status still shows "empty on 13 frames; General used there."

## Separate, lower-priority notes

- Mask rows/pixels are fine as far as the evidence goes: 37 present rows with distinct digests (the digest covers the whole RGBA, so distinct digests alone do not prove the matte changes; `Dispatch.cpp:1379` uses the 8-bit plane sha for present rows).
- The dock path still does not log refusals (`PanelHost.inl:103-106`, from debug 1); not needed for this fix.

## Blocked / not done

- Q1 measurements (alpha area/box at frames 0, 4, 8, 25, 40, PNG captures in `mask-debug\`): BLOCKED, AE not running, bridge stale. No capture or solo was done, so there is nothing to restore.
- Created only: `scan_aep.py`, `scan2.py`, `scan3.py`, `scan4.py` and this file in `D:\ShiftloomBuild\r4-test\mask-debug\` and `D:\ShiftloomBuild\r4-test\`. No other file touched.
