# R4 implementation status (orchestrator tracking, 2026-12-16)

Commits: T5 95dc9895 · T8 bb0928f5 · T6 c68d9ede · T9 1d2a599f · T7 9811266d · T7b 4eb964d6 · T10a ad1e559b · T10b 63eb0462 · T11 684d0255 · T12 6587d9ec · T13a 192fb9ce · T13b ff45fc40 · T13c 3f0df96d · T13d 8e8f93b5 · T13e d34285fd · T14a a8a9d74c · T14b c4f7e6f9 · T14c 5801b8b0 · T14e a7b248a9 · T14d 5868256a · AE compile 5868256a PASS (FR 7C7712A6…7820, MA2 3B28A9F8…4F96) · T16 review done (REVISE, 13 MUST/4 SHOULD) · Fix-1 53ed5422 · Fix-3 85d215c1 · Fix-6 fac13a4f · Fix-2 a19ec5c9 · Fix-2b e435037c · Fix-4 920c2992 (AE compile BLOCKED: Kamino C: full) · Fix-5 c2d9c369 · T18b AE compile c2d9c369 PASS on D: (FR 82EC1FBE…A63D, MA2 C4530D85…ECB0) · Kamino cleaned (C: ~216 GB free) · testing: T17-base + T26-Linux running.

## Items to put in front of T16 (single final review)
- T7-4: alpha-less derived masks are now mask-absent (previously luma fallback): changes legacy output.
- T7-5: rows with μ < 1/1000 are now unguided (255), not zeros: changes legacy output.
- T7-6: explicit General mode with a connected mask no longer reads the mask.
- T7-1: "nominal donor" = row t at 100 % stretch from the first Source frame × rate ratio (plan left it undefined).
- T7-3: Source native coverage via project(identity), not analytic (D1).
- T6-1/2: RefineInput/CostProvider defined in Dispatch.cpp; report is a vector per shot. People score not yet in CostProvider (T10).
- T6-3..7: absent-row rule, Δ∈[0,4], 37-candidate case, kept-prior narrowing, GapScored labelling, MeasuredRepeat.
- T9-1: POSE_ATTEMPTS = 3 per run. T9-2: worker pixel cap 2^28.

## INCOMPLETE (must be owned before T16)
- T7-8: C7 missing-frame rule (AE outside span / Nuke outside range) not handled; readFrame failure → Failed.
- T7-9: coverage/μ planes are solveFast locals; T11 must carry them to refineTiming.
- T6: A23 support boxes / fingerprints / mask boxes in RefineReport unfilled (T7/T10b/T11).

## Verification
- T30 AE placement measurement skipped by user decision (see T30-decision.md); covered in T20.

## T7b notes for T16
- T7b-1: D1 animated-Source refusal skipped for Nuke origin (R4 C2 per-row Nuke clips vs D1 identity).
- T7b-4: Follow job Target origin kept native; only format set to canvas.
- T7b-5: collectShots Match mask always Alpha.
- T7b-6: admission canvas term applies whenever placements exist (slightly stricter on all-identity).

## T10a notes for T16
- Face diff not moves-only: call sites pass name params; FaceSession::stop wraps stopWorker and rethrows FaceWorkerExitUnconfirmed; toRgb8 gains optional valid output.
- AE target not compiled yet (links shiftloom_ma_perf).

## T10b notes for T16
- Term set = intersection across candidates; E only if all candidates have evidence.
- Pose model check derives Face receipt path from PoseProvision.root (appFaceProvision layout); Face model digest duplicated from Face.cpp.
- Source scale = shot median native kept-box height x sqrt|det source[t].m|; greedy link < 0.25H; velocity needs >=8 common landmarks.
- People.cpp duplicates reducePlane/buildTaps/bilinear from Dispatch anon namespace.

## T11 notes for T16/T13/T14
- Hooks.notice callback added (Dispatch.h); T13/T14 must wire to host info line.
- decideMaskAbsence(shots, flags) declared for T13c.
- Mask row digest = SHA-256 of 640x360 8-bit post-channel plane; T14c recheck must match.
- v2 only when canvas has one placement per Target row and per donor; else v1.
- Explicit settings vs followPerformance mismatch refuses.
- A23 support/mask boxes, fingerprints still unfilled. timingKeySha256 empty (T12).

## T12 notes for T16/T13d/T14c
- rustTimingGroup field removed from TimingKeyInputs (derived from sampling).
- Host fills Request::timingKeyInputs (targetRowDigests, donorDigests, colourIdentity, view, legacyMaskDigests).
- Hold row phase/reason copied from saved Hold row.

## T13a notes for T16
- Reverting "Use saved settings" when analysis_set=1 restores last explicit mode seen this session, else derived (People may come back as General after reload). Consider persisting the explicit mode.
- analysis_active is a read-only String_knob; visibility refreshed on showPanel/inputChange.
- Batch/Python createNode gets no onUserCreate -> shows Use saved settings.
- Fast path does not yet read mode/mask channel (T13c routing).

## T13b notes for T16
- Placements not produced by reader; T13c fills Request.canvas (Target identity, Source/mask offset Ht-H).
- probe() before each read; rereads must match or refuse.
- Reader throws "no alpha" refusal for Alpha channel; legacy derived (D3b) must stay unguided -> T13c handles.
- Luma written unclamped (engine clamps).

## T13c notes for T16
- FollowNuke exports poseProvision, makeSampleFiles, siblingRifeFactory.
- E per-row clip polygons empty (picture data window carries the clip).
- New N refusal text for differing formats (implementer wording).
- Derived no-alpha Custom Mask runs as General (record says General).
- Keep whole Source frames + Warp/blend now routes to E whole (legacy N behaviour change).
- Explicit Custom Mask on N refuses no-alpha / whole-shot empty.

## T13d notes for T16
- Multi-view E records reuse SLF1/follow-evaluated-v1 envelope; 6 MiB bound summed over views.
- Reuse pre-reads all frames once when a candidate exists (double reading on that Analyse).
- Pins compared separately for reuse (not in Fast key).
- current.canvas = req.canvas assumption: if engine stores modified canvas, reuse never fires.
- Restage cancel/progress polled on calling thread only.

## T13e notes for T16 (MUST FIX in fix round)
- Dock: choosing "Use saved settings" on an unset legacy node sets analysis_set, then C++ reverts to derived mode -> breaks user decision (legacy stays on Use saved settings until a mode is picked). Make sentinel choice a no-op when analysis_set is false.

## T18a (d34285fd)
- Windows AE compile: both .aex built, no C/C++ errors, no engine/perf warnings. Recipe corrected (drop shiftloom_rife_qualify).

## T14a notes for T16
- Use saved settings after explicit choice reverts to derived (People/Custom Mask -> General). Same issue as Nuke T13a: persist last explicit mode in both hosts (fix round).
- Visibility via AEGP stream hidden flags.
- PF_OutFlag_SEND_UPDATE_PARAMS_UI + PiPL change assigned to T14b so the on-load "Analysis (saved: X)" label works.
- Follow/Priority hidden in ECW.

## T14b notes for T16
- MUST CHECK: engine switch on a v1 result saved before this build now finds no tick match and asks for fresh Analyse; C4 says v1 sampled keeps today eligibility (regression).
- 4096-row limit kept (user rule: no size limits) - reviewer to judge.
- Placement assumptions P1-P5 (matrix convention, PAR excluded via kMatrixIncludesPixelAspect=false, masked bounds rect only) -> AE host test.
- Source placement evaluated outside Source in/out.
- Hold frame not on any tick -> refuse "Hold after frame is outside the Target range."
- Canvas/PAR not rechecked at publication beyond project timestamp.
- Windows AE compile c4f7e6f9 (T14a+T14b): exit 0, no errors; MotionAlign2AE.aex SHA-256 E4EAECBE…CBE0. Note: build log listed no engine/perf TU (reviewer: confirm perf lib is part of the AE link).

## T14c notes for T16
- Mask digest own receipt (digestMaskPicture), identity keyed by tick ordinal.
- timingKeySha256 overwritten after solve with run digests; maskBinding layerId/stage filled after solve.
- Mask present at reuse: equal digest or mean>=1/1000.
- Colour identity = depth + working-space ICC digest ("unknown" if unreadable).
- engineOnly also required for v2 (pins not in Fast key).
- Panel wire extension (maskLayer, maskStage, maskChannel, analysis) assigned to T14d per D6 (overrides C1 "wire untouched").

## T14e notes for T16
- a7b248a9: pose worker + provenance + model dir added beside Face in all 7 packaging lists. Pose runs in the Face venv (plan line 194/245), so no new venv entry.
- Not added: Installer model-load `Run` for pose (only file Require); descriptive comments/"Face model loaded" text unchanged. Reviewer decides if needed.

## T14d notes for T16
- 5868256a: wire accepts 5 or 9 numbers (Frame Repair unchanged); dock Analysis select/"Saved: X" label, Custom Mask layer+channel, notice on status line.
- maskStage always -1 (ExtendScript can't read layer-param stage); native skips stage check when negative.
- Legacy display shows derived mode while raw 39==1; Follow/priority mirrored unconditionally on Analysis change; Saved label derived from Follow/priority.
- Unverified: ExtendScript write to hidden param 42 (PF_PUI_INVISIBLE) — check in T20.

## T18c Windows AE compile of 5868256a
- Configure 0, build 0. Warnings: NOMINMAX C4005 (engine/Analysis.cpp, Reconstruction.cpp, pre-existing); PanelAction.inl(139) C4244 int64→double.
- build.log has 0 lines matching engine/perf (MSBuild may print bare filenames) — reviewer confirm perf code links into MA2 AE.

## T16 final review (Neon, round 1) — build/council-nuke/shot28-analysis-modes-r4-final-review.md
- Fix round (once) in waves: A = Fix-1 engine (Sonnet), Fix-3 Nuke dock (Haiku), Fix-6 installer (Haiku); B = Fix-2 Nuke host (Sonnet), Fix-4 AE host (Sonnet) after Fix-1; C = Fix-5 CEP dock (Haiku) after Fix-4.
- Fix-3 85d215c1: Nuke dock index 0 = sync+return (no knob writes).
- Fix-6 fac13a4f: Installer loads PoseLandmarker after Face (C# not built on Linux).
- Fix-1 53ed5422: engine fixes all 7; Nuke build 0. formatRefineReports: `std::vector<std::string> formatRefineReports(const Analysis&)` in shiftloom::ma::perf (hosts add 12-hex key). Archive charge/room caps emptied too (kMaxItems 2^20 remains). Timing keys gain a pins line (one-time recompute). Donor box = mapped bbox ∩ clip bbox.
- Fix-2 a19ec5c9: analysis_last knob + restore; movie Face/Lips mask only legacy, Alpha channel; C7 out-of-range mask frames = zero alpha (ranged inputs only, not inspect); E caps removed; key + RefineReport lines on E route only. Kept: colorIdentity/viewName string caps; movie-record 16.7 MP cap FollowNuke ~392/~544 → removed by Fix-2b.
- Fix-2b e435037c: movie-record 16.7 MP caps removed (FollowNuke 392/544); Nuke build EXIT=0.

## Fix-4 wire contract for Fix-5
Source commit 920c2992 (AE native build NOT yet verified: Kamino-3 C: had 0 MB free, see report). Wire = the comma list returned by `$.global.shiftloomDock.request()`, parsed by ONE sscanf in `after_effects/Panel.cpp` (accepts 5, 9 or 11 numbers; anything else is refused; action must be 1..10; index >= 1):

`action,comp,layer,index,target[,maskLayer,maskStage,maskChannel,analysis[,holdEnabled,holdFrame]]`

- Frame Repair and every non-Motion-Align action keep sending the 5 numbers. Unsupplied fields default to -1 natively.
- `analysis` = the Analysis popup value the dock WANTS (1 Use saved settings, 2 General, 3 People, 4 Face, 5 Lips, 6 Custom Mask), not the live value. `analysis >= 0` switches the native Analysis edit on; `analysis = -1` (or a 5-number message) = no native edit, live streams stand.
- `maskLayer` = layer id (not index) of the mask layer, `maskChannel` = popup value (1 Alpha, 2 Luma); both sent only while analysis = 6 (else -1). `maskStage` = -1 (unused). `holdEnabled` 0/1, `holdFrame` whole frame >= 0 (needed only when holdEnabled = 1); both -1 = not supplied; used only when the effective mode is Face or Lips.
- Action codes: 2 = Analyse, 9 = Retime (timing only), NEW 10 = Apply settings. All three carry the 9- or 11-number form and all three run the same native edit (`applyDockAnalysis`) BEFORE their own work, then `applyAnalysisVisibility()`. Action 10 does only that edit (no analysis, no mapping refresh, no `mapping([...])` call) and ends with `finish("")` like the others. Action 10 may send `target` = 0/-1 (ignored).
- Native writes (AEGP_SetStreamValue, each only when the value differs; undo group "Shiftloom"):
  - Analysis changed (wanted != live 39): 39 Analysis, 42 analysis-set flag = 1, 7 Follow (1 for Face/Lips else 0), 8 Priority (Face=1 / Lips=2, only for those modes). D3: when the Analysis is unchanged, 39/42/7/8 are NOT written.
  - analysis = 1 (Use saved settings): no write; refused with "Choose an Analysis mode." when 42 is already set.
  - analysis = 6: 40 mask layer (id; must exist in the comp and not be the Source) and 41 mask channel, each only when different.
  - Effective mode Face/Lips (after the above, incl. legacy saved mode) and holdEnabled >= 0: 34 Hold enable; 35 Hold Target frame only when holdEnabled = 1 (frame < 0 is refused).
  - Native also remembers the explicit mode (sequence data) for the later "Use saved settings" revert.
- The bridge must STOP writing `.setValue()` on indices 7, 8, 34, 35, 39, 40, 41, 42 (39 is visible, but native owns it so D3 stays exact). It still writes visible streams (1 Target, 9 engine, 5 cuts, 6 whole, etc.). `apply` must queue action 10 with the wanted values (it can no longer rely on writes to hidden streams); `analyse`/`retime` queue 2/9 with the wanted values (not `maskJob(f)` live values; the native side compares live to wanted after writing, so a stale dock cannot pass). Retime's "Timing controls changed" guard must compare wanted analysis/mask/hold with the state read earlier (as today) without stale follow/priority checks.
- Wire order recap (11): `action,comp,layer,index,target,maskLayer,-1,maskChannel,analysis,holdEnabled,holdFrame`.
- Fix-5 c2d9c369: Follow/Priority hidden; hold row from effective mode; bridge stops hidden writes; Apply = action 10 (native job); wanted() refuses missing mask layer. AE test: Apply job completes, hold round-trip, Retime refusal on hold mismatch, FR unchanged.
- T18b c2d9c369: configure 0 / build 0 at D:\ShiftloomBuild\ma-ae-src-c2d9c369; only NOMINMAX warnings. C: 197.8 GB free at read time (cleanup running in parallel).
- Testing start 2026-12-16: local fixtures exist (build/council-nuke/fixtures, SHA256SUMS). Kamino copies were deleted in cleanup. T26-Linux uses a private copy of the user's runtime; T17-base builds 6722092a privately. AE in-app tests (T25b AE, T20) need desktop control on Kamino-3 (Claude agent had none at T30).
- T17-base PASS: build/private-nuke-base-6722092a/native-sdk/ShiftloomMotionAlignNuke17_1.so (90e183cb…0db1cd); Rust engines crate = current working tree (external crate, not in dist repo) — acceptable for legacy saves (record formats are C++). Current build manifest: build/council-nuke/T17-current-build.sha256 (HEAD c2d9c369, .so 46501ab1…1531d).
- T26-Linux PASS: private runtime build/private-t26.hhxhNZ5i/data/ShiftloomPlugins (pose model 4eaa5eb7…c4ad, Face+Pose load ok, payload has pose entries, real runtime untouched). Evidence build/council-nuke/shot28-analysis-modes-r4-T26-linux.md.

## NEW FEATURE REQUEST (user, 2026-12-16) — after R4 testing, needs its own plan + approval
User words: "Yeah we need a cleanup button at least for the current shot, even better a settings page to set the default cache and to delete and cleanup the cache".
Scope: Nuke + AE Motion Align (and Frame Repair results share the same results root). Results root today: Linux ~/.local/share/ShiftloomPlugins/results (motion-align/<uuid>, FR <uuid>); Windows path unverified. No clear/cleanup UI exists.
Before planning: ask user the UX questions (where the per-shot button lives, settings page location, what "cleanup" removes).
- T25b-Nuke BLOCKED: Nuke can't open a window — Xwayland on :0 refuses connections (/tmp/.X11-unix has only 'X0_' since 13 Dec 19:34, no X0 socket); Nuke's Qt has no Wayland plugin. Needs the user's desktop X fixed; no session changes by agents.
- T25b attempt 3 (hyprctl exec_cmd via ghostty, like desktop launcher) BLOCKED: same 'could not connect to display :0'; no wayland plugin. Asked user to confirm launcher works now / restart Xwayland.
- 2026-12-16 19:52 user-approved fix: ln -s X0_ /tmp/.X11-unix/X0 (X server handshake OK on :0). Undo: rm /tmp/.X11-unix/X0. T25b attempt 4 dispatched.
- T25b attempt 4: launch OK (display fixed) but installed ~/.nuke/Shiftloom-17.1 plugin wins over NUKE_PATH. Attempt 5: HOME=private home (empty .nuke) only; all other env normal. Same applies to T19.
- T25b-Nuke DONE (attempt 5, private HOME): 5 legacy .nk in build/private-t25b-nuke (SHA256SUMS); (a) 5 interp/45 direct, (b) 7/43. Stray keystroke risk: a Shiftloom editor window (another agent's) was tiled beside Nuke. T19 split: T19a behaviour/legacy (now), T19b numeric (A2/A3/A5/A17/A19/A23) next.
- T19a CANCELLED by user request (free display for other sessions). Stale Nuke closed via hyprctl window.close; the second Nuke (legacy-a open, Progress window) ended with the cancelled agent. No Nuke/worker processes left, no coredump. Partial scripts/screens in build/private-t19a-nuke (no evidence table). Nuke T19 INCOMPLETE; AE T20 not started.
