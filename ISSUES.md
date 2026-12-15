# Plug-in issues

- [x] AE Motion Align dock read 100 saved frame decisions including 36 interpolated. Whole frames changed through Apply settings without toggling Effect Controls. Dock Analyse ran Follow Face with RIFE CUDA and produced a new generation. See build/storage-live/ae23/dock26-{read,apply,result}.png.
- [x] Motion Align in AE 2026 stayed responsive at 0, 2, 4 and 10 percent. A single dock Cancel click stopped analysis. Saved graph pixels matched before and after, 100 solved. See build/storage-live/ae23/dock28-{before,progress,cancelled}.png.
- [ ] Frame Repair completed Generate with a brief unresponsive period before the queued-input fix. Check cancellation specifically in Frame Repair and check keyboard Escape separately.
- [x] AE Frame Repair dock added a marker at 50, generated one RIFE CUDA repair and displayed the saved decision. RIFE Retimer wrote a 12.5 key and plotted constant 50% speed with zero speed keys. See build/storage-live/ae23/dock27-{repair,rife}.png and dock26-rife-key.png.
- [x] AE Motion Align restored Analysed after reverting Whole frames. Reanalysis produced 64 direct, 36 interpolated and no uncertain frames. See build/storage-live/ae23/dock27-{whole-off,ma-final}.png.
- [ ] Verify RIFE Retimer dock donor span editing and source fps changes separately.
- [ ] AE thumbnail checkout on reopen requested 113x64, resulting in error 516 for the 1920x1088 Target.
- [x] AE exported 100 keys from reopened aligned Source. Timing graph visible. Preview 50–66 stopped cleanly, PID 23880 sampled six times. Active cancellation still needs observation.
- [x] AE Extend Source to Target verified in Kamino-3 AE 2026 with Follow Face RIFE CUDA. Saved manifest confirmed 89 Source frames at 24 fps, 100 Target frames and 100 outputs. Viewer frame 99 displayed at Full. See build/storage-live/ae23/short-31972-counts.txt.
- [ ] Verify a manually time-remapped inner layer separately. The verified precomp preserved native timing.
- [x] New Nuke GUI RIFE Retimer nodes integrate animated Speed from Pivot. Verified the saved expression and a linear 0 to 2 ramp over frames 1–21. Rendered frames 11 and 21 exactly matched Source 6 and 21. Legacy Source curve checks at 30 and 100 were exact. GPU frame 50 mean absolute difference 2.20e-7. See build/storage-live/ramp25.
- [x] Dathomir Nuke 17.1 RIFE Retimer. Standalone half speed and Source 25.5 rendered. Motion Align exported 100 keys including manual 30 to 1 and fractional 50 to 44.66666667. Frame Repair exported donors 49 and 51 at frame 50. Saved script renders compared in build/storage-live/rt-measure.txt. Standalone Read → RIFE → Write rendered all 100 frames in 92 seconds. Compared against shot 46 in build/storage-live/rt23exr/comparison.txt. All 60 direct frames matched exactly. The 40 regenerated frames had mean absolute RGB error 1.55e-7, maximum 0.001685.
- [ ] Kamino AE 2026 RIFE Retimer and Motion Align and Frame Repair exports. Built and installed all three effects and the Shiftloom ScriptUI panel. Observed standalone 49.5, repair 49/51 and undo, Motion Align export at native 24 fps with 1.000, 10.000 and 42.200 at comp frames 0, 10 and 50. Viewer pixels after remote disconnect and full curve count remain unverified. See build/storage-live/ae23/23-analysis-playback.txt.
- [ ] AE preview stop produced five cancellation errors. Installed cancellation handling that returns PF_Interrupt_CANCEL and polls while queued. Recheck in AE after Kamino testing access returns.
- [x] Dathomir RIFE Retimer worker reuse. Shot 46 rendered in 27 seconds (previously 92), one observed worker PID across 40 fractional frames, all 60 direct frames exact, fractional mean absolute RGB error 1.53e-7 versus Motion Align. See build/storage-live/reuse24.
- [ ] Kamino AE RIFE Retimer worker reuse and preview cancellation need native verification.
- [ ] AE dark panel installed with timing graph, manual matches, repair markers and frame key editing. Verify drawing and interaction in AE.
- [x] Dathomir normal Nuke profile installed. RIFE CUDA Analyze and Generate passed on shot 46.
- [ ] AE Follow panel hidden-property error. Rebuilt with scriptable controls kept visible and conditional panel enablement. Verify in AE.
- [ ] Kamino AE 2026 shot 46. Source out-point trimmed from 92 to 91 composition frames. AE reported “no current context” after accessibility-based Target selection. Analyze and playback unverified. Cause unknown.
- [x] AE Motion Align Face RIFE passed the former shot 46 row 71 failure and created the retimer. Total uncertain match count was not measured.
- [ ] AE Motion Align now uses Source framing for new sampled records and retains legacy framing on reopen. Confirm Viewer geometry on a connected desktop.
- [ ] Windows folder persistence and shared After Effects preferences.
- [ ] Safe clearing of disposable files remains open. The Face worker scratch directory was empty after the Linux run. Preserve results, media and active work.
- [ ] Windows builds and native verification for Nuke and After Effects.
- [x] Installed Nuke 17.1 profile on Dathomir and AE 2026 effects and panel on Kamino-3. Windows host verification tracked separately.

## Verified on Linux
- [x] Motion Align dock alignment. Verified one row for Detect cuts, Whole frames and Follow performance, conditional Follow priority and Hold after controls, and aligned dropdowns in Nuke 17.1v1. See build/storage-live/MotionAlign-aligned.png.

- [x] Custom Nuke dock for Motion Align and Frame Repair. Open Shiftloom on either node, then select nodes to switch controls. Shot 46 RIFE CUDA Analyze produced 60 direct and 40 interpolated matches with zero unresolved. Verified manual 30 to 1 removal and restoration, repair frame 50 removal and addition, Generate, Viewer output, timeline seek and reopen. Captures in build/storage-live/MotionAlign.png, FrameRepair.png, dock17complete.png and dock19output.png.

- [x] Nuke Motion Align Engine dropdown defaults to RIFE CUDA. FFmpeg draft and legacy Fast warp / blend remain explicit choices. Verified FFmpeg analysis, all 32 saved frames, both interpolated frames, and Viewer playback on a held Source endpoint. RIFE CUDA Follow without pins generated 41 interpolated frames, 59 direct, zero unresolved. Evidence in build/storage-live/dropdownMenu.png, dropdown11-pixels.txt and save12/cuda12-pixels.txt.
- [x] Linux Nuke failed ordinary save during Motion Align Analyze and Frame Repair Generate. Both RIFE CUDA jobs continued in the same project after permission errors. Disk scripts stayed unchanged until successful save. Reopening the repair twice produced identical float RGB. A separate earlier generation differed by up to 0.00032105. See build/storage-live/save12Failed.png, repair12Failed.png and save12/repair-render.txt.

- [x] Shot 46 full Follow Face with RIFE CUDA on Nuke 17.1v1. Restored Shiftloom’s square-crop detection retry. Unresolved matches fell from 31 to 0 with Hold disabled. All 100 saved frames rendered, all 40 interpolated outputs matched GPU samples exactly, and frame 30 matched Source 1. See build/storage-live/face10-evidence.txt and face10-pixels.txt.

- [x] Nuke Follow mismatch diagnostic reports both ranges and restores playback after format restoration.
- [x] Removed unused publication scratch allocation. Frame Repair publication and reopen verified.
- [x] Linux Nuke 17.1v1 Follow respects selected Read bounds inside wider movie extents. Shot 46 direct Source 1–88, paired Reformat trims 9–50 and 9–45 with Hold and Black, same-frame rejection after range edits, Undo and saved Black-edge playback confirmed.
- [x] Frame Repair cancellation during saved input verification on Linux Nuke 17.1v1. Native cancellation confirmed, staged frame removed without publication, prior repair record, payload and source hashes unchanged. Evidence in build/trim-live/cancel-live.
- [x] Linux Nuke Follow clones at Viewer 30. Reconnecting Source directly and beneath Reformat tracked the new Read, rejected stale trims and recovered on Undo. Disconnected edits beneath Reformat left playback intact. Evidence in build/trim-live/clones.
- [x] Frame Repair output at frame 50 is identical before and after cancellation. Independent Nuke 17.1v1 full-float renders matched across all 6,220,800 RGB values. The difference in Viewer screenshots was absent from rendered output. See build/trim-live/cancel-live/renders/comparison.txt.
- [x] New Nuke Follow results keep the Source format. Shot 46 with 1920×1088 Target and 1912×1084 Source rendered without Reformat. Output 30 matched Source 1 exactly in float RGB. The legacy saved match rendered identically with both builds. Evidence in build/native-framing.
- [x] New Nuke Fast results keep the Source format for direct, single warp and blend. Shot 46 rendered at 1912×1084. All five frames of an older v5 result with a 960×540 Source kept 1920×1080 Target framing and matched the prior build exactly. Evidence in build/fast-framing.
- [x] Linux Nuke Storage on Motion Align and Frame Repair. Shared user default, project override, Undo/Redo, reopen and Inherit verified. Generated repair landed in project/results, saved playback survived reset, and the live Face worker received project/scratch. Evidence in build/storage-live.
- [x] Linux Nuke rejects late Frame Repair and Follow updates after Save As changes a saved script. First save and cancelled Save As followed by ordinary Save both allowed Frame Repair to update. Record hashes in build/storage-live/save-records.txt.
- [x] Motion Align Clear memory cache removed a cached entry in Nuke. Playback at the next frame succeeded without reanalysis. This affects process memory only.
- [x] Frame Repair RIFE CUDA on Dathomir, Linux Nuke 17.1v1. Shot 46 frame 50 generated and played after reopening. Private runtime measured on RTX 3080. See build/storage-live/rife/nuke-gpu.log and gpuReopen.png.
- [x] Motion Align RIFE CUDA on Dathomir, Linux Nuke 17.1v1, RTX 3080. Fast interpolated 40 frames, Follow with Hold after 55 interpolated 17, full Follow initially interpolated 25 before the detection fix. Reopened full Follow rendered all 100 frames. All 25 GPU samples matched float RGB exactly and manual match 30 to 1 was exact. See build/storage-live/ma-full-pixels.txt, final-frames.txt and rife/full9.log. Private build only.
