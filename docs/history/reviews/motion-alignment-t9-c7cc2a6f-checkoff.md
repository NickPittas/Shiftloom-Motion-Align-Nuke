# T9 independent check-off: Linux Nuke 17.1v1, commit c7cc2a6f

**Verdict: PASS for T9 (cut-on parity and masked two-shot cut check). No blocking objections.**

This applies only to commit `c7cc2a6f9c20cdf3a122f97ce95381d36c1bd894`, Linux module SHA-256 `1465d78aad3bffd510f4fa591a7630913956bac83f3a2569b02e62f93c1a4e11`, in terminal Nuke 17.1v1.

Documentary review. I read retained records and the committed source, recomputed file hashes and re-parsed the saved recipes. I launched no host, decoded no media, built nothing and changed no input. Evidence folder: `build/ma-n171-linux-mask-cancel-c7cc2a6f/t9-native`.

## Version and integrity

- [x] The module on disk and the copy inside the `c7cc2a6f` zip both hash to the expected value.
- [x] All three host logs (`reference`, `masked`, `reference-write`) record that module hash as mapped, Nuke 17.1v1, no GUI. `common.py` also asserts the three adjacent OpenCV hashes.
- [x] All 31 tracked files under `plugins/motion_alignment` in the build snapshot match the commit. Build return codes are 0.
- [x] Manifests verify in full: T9 153/153, prior cut-on 17/17, prior T5 121/121.

## Unmasked 747 Target / 713 Source, Detect cuts on

- [x] Same inputs: recorded Read and root settings equal the prior run's (asserted in `reference.py` before Analyze). Mask disconnected, Detect cuts on, recipe initially empty.
- [x] Exactly one Analyze: one host command, one `T9 analyze` line and one engine completion line. The later Write process has no analysis output.
- [x] **117.089603 s**, under 120 s. `common.py` takes monotonic readings immediately before and after the Analyze call only. File times agree: settings saved 00:11:19.44, log closed 00:13:16.54, 117.10 s apart.
- [x] The 22-frame Write is separate: another process, started after Analyze, 4.697409 s with its own timer.
- [x] All 747 complete decision rows equal the archived v2 rows and the T5 v3 rows. Row-stream SHA-256 `32387141c99eb37e1fca4096b4e287d17c615e14e77c335256204226527bf595`.
- [x] 11 Target spans and 11 Source spans, equal to both archives. Every used donor lies in the paired Source shot.
- [x] 687 Direct, 34 SingleWarp, 26 DoubleWarp, 90 flagged.
- [x] v3 compatibility: the encoded recipe is byte-identical to the T5 v3 recipe, SHA-256 `1558fbecc905f3c934fcfeb1e0f076cadda7919d424946bace59d9068d20ef02`. The source writes v3 when there is no timing data. A fresh process loaded the recipe and rendered 22 frames without error. All 22 have decode receipts.

**Harness stop.** `reference.py` ended with an `AssertionError` because `common.py` wrongly expected a v4 header. Analyze had already finished without error, and the recipe, record, time, status and idle state were already saved. The observer compared that saved v3 output and did not rerun Analyze. The observation discloses this. It is a harness defect, not a plug-in failure.

## Masked 38 Target / 20 Source

- [x] Two spans per input: Target 1–19 / 20–38, Source 1–10 / 11–20.
- [x] Three guided frames per shot: 1, 3, 5 and 20, 22, 24. The saved guide flags match the native Roto alpha samples on all 38 frames.
- [x] Both donor slots checked on all 38 rows. Both native donor-frame fields stay in the matching Source shot. The three blends are T4 → S2/S3, T6 → S3/S4 and T21 → S11/S12. At the cut, T19 uses S10 and T20 uses S11.
- [x] 38 EXRs rendered (1.103561 s, host idle, no node errors) and 38 full-frame RGBA decode receipts.
- [x] 20 Direct frames, each with a full RGBA comparison showing zero differing values in all four channels. The Target/Source pairs match the recipe.

## Notes (not blocking)

1. **Two receipts have no retained generating script or command:** `masked-direct-pixels.json` and `v3-archive-comparison.json`. I corroborated both independently:
   - I compared the two v3 recipes directly. They are identical.
   - I evaluated only the pixel formula from the retained `prepare-two.py` in memory and hashed each channel. All 80 hashes (20 frames × RGBA) equal the retained output hashes in `decoded-writes.json`, and each output matches only its selected Source frame.
2. **Unused second index.** On Direct and SingleWarp rows the zero-based second donor *index* is a default 0. On shot-two rows that number is nominally outside the shot. It is not a donor: the second *native frame* field repeats donor A, the second field digest is absent, and the parser range-checks that index only for blends.
3. **Time margin.** The single run is 2.91 s below the limit. This confirms that run, not a guaranteed time.

## Not covered

Windows, GUI interaction, the corrected-Raw case, AE timing, visual or creative acceptance, and every other gate (including T7, T8 and T10). Nothing here should be read as a result for them.
