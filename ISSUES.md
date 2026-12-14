# Plug-in issues

- [ ] Nuke Follow trim coverage still open for independently rewired clones and Windows.
- [ ] Kamino After Effects trim check blocked before launch because Agent Desktop was unavailable.
- [ ] Nuke Frame Repair cancellation. Host flag fix f76f89bc compiled. Native acknowledgement and staging cleanup unverified. Viewer baseline differs by one display level.
- [ ] AE Motion Align Face RIFE fails at row 71 on shot 46. Source association at 61/62 unresolved.
- [ ] Motion Align framing under host control for new results in both hosts. Preserve existing matches.
- [ ] Persistent user folder and per-project override shared by Motion Align and Frame Repair.
- [ ] Show actual cache location and safely clear disposable data. Preserve results, media and active work.
- [ ] Windows builds and native verification for Nuke and After Effects.
- [ ] Clean installation in both environments after fixes.

## Verified on Linux

- [x] Nuke Follow mismatch diagnostic reports both ranges and restores playback after format restoration.
- [x] Removed unused publication scratch allocation. Frame Repair publication and reopen verified.
- [x] Linux Nuke 17.1v1 Follow respects selected Read bounds inside wider movie extents. Shot 46 direct Source 1–88, paired Reformat trims 9–50 and 9–45 with Hold and Black, same-frame rejection after range edits, Undo and saved Black-edge playback confirmed.
