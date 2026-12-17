# MA2 whole sections chosen 1–2 source frames off — debug note

Role: Debugger (code + existing evidence only; nothing run, built, edited or reproduced). Date 2026-12-17. Repo `/home/npittas/.t3/projects/shiftloom-motion-align` @ `a2c9070`. Paths are relative to it.

Reported symptom: in every Analysis mode (General, People, Face, Lips) whole runs of consecutive Retimer keys sit 1–2 source frames off the frame a difference blend shows as correct; the user fixes it by sliding whole sections back and forth.

## 1. Verdict

1. **No time/index mapping fault was found.** Target tick ↔ layer time ↔ comp key time ↔ Retimer Source frame are one consistent chain (§3). A uniform ±1 from the mapping is not supported by the code.
2. **The shift comes from the decision stage, and the code shows four concrete mechanisms** (§2). Two are *confirmed by code and by saved logs* (C1, C2). One is *supported by one logged case* (C3). One is *code-confirmed but its size is unmeasured* (C4).
3. In the fractional (RIFE) engines the only stage that scores ±1 neighbours by a pixel measure, `refineTiming`, **keeps the prior timing for 94–96 % of rows by construction** (Shot 28, General: `keptPrior 47–48 of 50`, 1–2 rows changed). The final result is therefore almost exactly what the legacy tile-cosine matcher plus its straight-line fill produced. That is the "keep more frames unadjusted" the user noticed.
4. **Face/Lips are not explained** by C1–C3 (they use the Rust timing engine, not `refineTiming`). Its source (`third_party/shiftloom-engines`) is not in this repo or in the folders I may read. Unknown (§4, task U3).

Confidence: time mapping is not the cause ≈ 85 %. The decision stage is the dominant cause for General/People ≈ 60 %, limited by the missing per-row cost tables. Face/Lips cause: no confidence.

## 2. Confirmed / supported causes

### C1 — `refineTiming` cannot override the prior in fractional engines (confirmed code; effect size supported by logs)

- Candidates per row include the prior, every integer donor within ±4, and quarter phases (.25/.5/.75) between adjacent donors unless `integerOnly` (`engine/perf/Dispatch.cpp:290`, quarter phases `:511–528`, `kQuarterPhases` `:301`).
- A row is **preserved to its prior** when `cost[prior] <= 1.03 × min cost` (`:293`/`:760–762`, only the prior stays allowed).
- Confidence of the chosen candidate is `margin = (cheapest evidenced alternative at least 0.5 phase away − chosen) / chosen` (`:299`, `:848–859`). The alternatives therefore **include the 0.5 and 0.75 blends of the chosen frame with its neighbour**, whose cost is, by construction of the blend (`:705`: `|T' − ((1−m)·S'₀ + m·S'₁)|`), a convex mix of the two integer costs.
- Every maximal run of rows with `margin < 0.02` is **reverted to the prior** when the prior stays monotone (`:865–881`, `keptPrior` `:879`). Rows with `margin ≥ 0.02` only become `locked`.
- Effect: when the generated video differs in appearance from the Target (which is the normal case), the L1 cost level is dominated by that mismatch. An adjacent-frame or half-frame blend then costs within 2 % of the true frame, `margin` is about 0, and the whole shot goes back to the prior. A prior that is 1 frame wrong is never corrected.
- Log evidence (`%LOCALAPPDATA%\ShiftloomPlugins\logs\motion-align-ae.log`, line `shot 1: kT … keptPrior …`, Shot 28, kT 50, General, no mask):

| run (UTC) | phases in `changes` | keptPrior | rows changed |
|---|---|---|---|
| 2026-12-16 21:10, 21:13 | fractional (`8>8.5`) | 48 | 1 |
| 2026-12-16 21:56, 22:38, 12-17 00:19, 00:20 | fractional (`25>24.5`) | 47 | 2 |
| 2026-12-16 21:23 | integers only (`25>26`, `27>28`, `33>32`…), 6 repeats | **13** | 6 |

  Same clip, same shot; the only run with integer-only phases (inferred from the phase values, so almost certainly the `integerOnly` path where alternatives are whole frames) is the only one where the refinement acts. Shot 46 shows the same range (`keptPrior 97/101` … `23/91`).
- Not proven: the actual cost values. They are not stored (only changed rows and their margins are logged). See U1/U2.

### C2 — the monotone, penalised DP lets one confident row drag a whole run (confirmed code + log)

- A transition is admitted only when the donor does not step back and advances at most 4 (`:785–787`, second pass allows any step only if the first found no state). Step cost is `0.02 × |Δphase − 24/25|` (`kStepPenalty` `:293`, `:788`). Own cost is normalised to `[0,1]` (`:710`).
- One row whose cost strongly prefers a donor behind (or ahead of) the diagonal forces every earlier (later) row to the same side: they cannot step back, and moving them costs two penalised transitions.
- Log evidence, Shot 46 (kT 74), 2026-12-17 15:18, `row:prior>new(margin)`: `39:39>38(m-0.093) 40:40>38(m-0.097) 41:41>38(m-0.092) 42:41>38(m-0.093) 43:42>38(m0.321)`. Row 43 alone is confident; rows 39–42 are pulled onto the same donor although their own cheapest candidate is 9 % cheaper than the one chosen (negative margin). Four rows move 1–3 frames, as one block.
- Same file, 15:37 (kT 100): `65:63>66(m0.083) 66:64>67(m-0.149) 67:65>68(m-0.057) 68:66>69(m0.025) 69:67>69 70:68>69`. Six rows move +1…+3 together, ending in a flat plateau; two of them chose a candidate that is not their own cheapest.
- This produces exactly "a section consistently 1–3 frames off, with sharp ends". Whether these particular moves were wrong is not known (no truth for Shot 46).

### C3 — the cost is not the user's difference-blend measure, and one logged case disagrees with the user's own truth (supported, one case)

- The refinement measure: per row, `Σ w·|T' − S'| / (2 Σ w)` on **160×90** planes (4×4 mean of the 640×360 Q planes, i.e. 12× below 1080p) after subtracting a per-shot median background (`:285–287`, `:591–640`, `:690–710`). A 1-frame motion of a limb at 10–20 px/frame (1080p) is 1–2 cells; the 2 % margin test needs it to beat the appearance mismatch.
- The prior measure (FastSolve timing stage) is a tile-wise cosine⁴ of gradient/luma on the 640×360 plane, "No spatial shift is searched" (`engine/FastSolve.cpp:1010–1016`, scores `:1062–1250`). Neither measure is the full-resolution pixel difference of Target against the retimed Source in the comp, which is what the user checks.
- Disagreement on record: the user's verification events for Shot 28 (zero-based Target→Source) are 15→14, 21→19, 36→33 (`docs/notes/shot28-analysis-modes-r4.md:38`). In the 2026-12-16 21:23 run the refinement changed row 36 from **33 to 32 with margin 0.098** (a "confident" change), i.e. it moved a row that matches the user's truth one frame away. Caveats: earlier build than HEAD; the event row/donor indexing is read as zero-based on both sides.

### C4 — the prior itself fills un-evidenced rows by a straight line and tolerates ±1 by design (code-confirmed; size unknown)

- Only "Timed" rows (gradient and luma winners equal, both reverse-rank to this row) and "Accepted" matches are hard evidence. **"Approximate" accepts winners that differ by 1 ordinal and reverse winners within 1 Target row** (`engine/FastSolve.cpp:1288`), and then uses the gradient winner.
- Rows with no accepted evidence are **linearly interpolated between the neighbouring supported rows** (`:1444–1458`; open ends: hold or 1:1 play-on, `:1432–1443`) and, for whole-frame/fractional paths, monotonically clamped (`:1757–1762`). Real AI-video speed is not linear between anchors, so the middle of every unsupported section sits 1–2 frames off while its anchors are right.
- The tier of every row is stored in the saved analysis (`Recipe.tier`, `engine/perf/Dispatch.cpp:1506–1507`, serialised `engine/perf/Analysis.cpp:127`) but is **not logged**, so the share of Interpolated/OpenEnd rows on Shot 28 is not known from the folders I may read.
- Combined with C1 this is the main route to "whole section 1–2 off": a linear-fill section stays as filled because C1 reverts the refinement of it.

### Secondary observations (not causes of the offset by themselves)

- Blend candidates are scored as a **cross-fade** of two foreground planes (`:705`); RIFE does not cross-fade. Cross-fades have lower L1 against any mismatched Target, which biases fractional choices (every logged fractional change is a `.25` phase).
- `limitFastStalls` (`:186–260`) replaces the phases of un-locked stalled spans with an isotonic ramp (`phase = level + ramp[k]`, `:231`, `:250`), and `spreadRepeats` (`:121–184`) redistributes flat runs. Both only touch unlocked rows, i.e. exactly the low-margin rows C1 reverted. They can move a stalled span by a fraction or a whole frame.
- A hand-added Retimer (not named `Retimer (Shiftloom)`) is **not disabled during capture** (`after_effects_ma2/MotionAlign2AE.cpp:2292–2312`, only the plug-in-made one; `:2506`). The Source is read "upstream of the MA2 effect" (`:2010`). If a hand-added Retimer sits above MA2, the analysis would read an already-retimed Source. Whether the user's project has one is unknown (U4).

## 3. Ruled out (with reason)

| Candidate | Result |
|---|---|
| Comp time → Target layer time | `tickRole` converts each comp tick with `AEGP_ConvertCompToLayerTime` (`after_effects_ma2/CompCanvas.inl:236–262`); the Target is read at exactly that layer time (`MotionAlign2AE.cpp:2022`). Row i ↔ tick ordinal `k0+i`, key time = that tick's comp time (`:3089–3092`, `ExportRetime.inl:52`). Consistent. |
| Source donor ordinal ↔ time | `te = max(ordinal × fd, inPt)` (`MotionAlign2AE.cpp:1469–1472`), `k0 = floor(inPt/fd)` (`:1592`). The Retimer reads the same layer time `ordinal × fd` with `fd = 1/Source fps` (`after_effects_fr/RetimeAE.inl:186–192`, exported rate `ExportRetime.inl:73`). Same unit, same origin. |
| 0 vs 1 based | Ordinals are 0-based everywhere; the Retimer's "Source frame" slider is used as 0-based frame × fd (`RetimeAE.inl:145,186`). |
| Rounding | `at` snaps to an integer within 1e-7 (`RetimeAE.inl:146`); `floor`/`ceil` then bound the pair. No half-frame offset. |
| fps mismatch | Comp ticks use comp frame duration; donors use the Source's own `fd`; advance `r = 0.96` is used only as the DP step target. The Retimer's fps parameter is written from the Source frame duration. |
| Fraction/donor order into keys | `value = ord₀(1−f) + ord₁ f` with `f = 1 − weight` for blends and the slot fraction for Between rows (`MotionAlign2AE.cpp:3057`, `:3080`, `ExportRetime.inl:53–55`): equals `blendPhase`. |
| Row count / extra tick | `tickRole` clips to the comp and the layer span (`CompCanvas.inl:236–250`); the log shows `kT 50` for Shot 28 (the older 51-row AE result is gone). |

Not examined: the Nuke Retimer and Nuke row mapping.

## 4. Unknowns and the smallest bounded tasks

| Id | Unknown | Task (owner) | DONE | FAIL |
|---|---|---|---|---|
| U1 | Tier mix of the prior and the stored refine reports for Shot 28 and Shot 46 | **Read-only table** from the stored `analysis.txt` of the newest result in `R:\Shiftloom_PLuginsCache\results` on Kamino-3 (path seen in the log, `analyseNow: job staging ready in R:\Shiftloom_PLuginsCache\results`; outside the folders named in my brief, so needs the user's OK for that exact folder). Owner: Researcher, no reproduction. | Per row: tier, prior phase, final phase, `changes` margin, `refineReports` (kT/kS/keptPrior); tier counts; compared to the user's 15→14, 21→19, 36→33 | file absent/unreadable → U2 |
| U2 | Cost of prior and its ±1/±2 neighbours per row (C1, C3) | **Diagnostic log only**, separate implementation task + one review: write per row cost of integer donors prior−3…prior+3, the half-phase blends, `margin`, and the DP step term for the chosen path into the existing info line / log. Owner: Haiku/Sonnet implementer, reviewer Astra. Then one Analyse of the private Shot 28 copy by an operator (new observation, not a re-run of an evidenced failure). One build at a time (project build rules). | Table showing for each of the 50 rows whether `cost(prior±1)` differs from `cost(prior)` by less or more than 2 % and by less or more than the step term | build fails → stop and report |
| U3 | Face/Lips decision (Rust timing) | Researcher reads, read-only, `crates/shiftloom-engines/src/align/{features,timing}.rs` in `/home/npittas/.t3/projects/shiftloom` (or `D:\ShiftloomBuild\shiftloom-engines`) for: derivative convention (forward vs central, which sample index it is attached to, fps scaling) and tolerance for ±1 winners | A statement per convention with file:line and whether Target and Source use the same one | cannot read → ask user for the crate path |
| U4 | Retimer topology of the user's project (hand-added Retimer above MA2) | User answers one question: "Did you add the Retimer yourself, or press Create Retimer in the panel?" (no agent) | answer recorded | — |
| U5 | The user's truth for the current result | User lists 6–10 rows with the correct source frame from their difference-blend check (`manual28-offsets.csv` was lost with `build/`) | rows recorded | — |

## 5. Fix direction (what to change, not code)

1. **Decide ±1 with a measure that resolves it.** Score the integer neighbours (prior−2…prior+2, then the DP window) at the 640×360 Q resolution, with an appearance-tolerant term (normalised gradient/edge similarity, or zero-mean difference per tile) instead of 160×90 background-subtracted L1. Keep the existing `V`/mask/ROI weights.
2. **Two stages.** First choose the integer donor per row (or per run), then refine to quarter phases only inside ±0.5 of that choice. Do not let the half-phase blends take part in the confidence of the integer choice; measure confidence against the nearest *integer* alternative (≥1.0 away) and against a noise estimate (spread of cost over the row's candidates), not a fixed 2 % of the absolute cost.
3. **Remove "prior wins unless 3 % better" and "low-margin run reverts to prior" as defaults.** Use the prior only as a tie-break, and mark rows whose cost surface is genuinely flat as *uncertain* (visible in the panel/info line) instead of silently keeping them.
4. **Stop one row dragging a run.** Replace the hard no-step-back chain by a run-offset model: state = integer offset from the nominal diagonal, penalty only on a *change* of offset (small), evidence summed over the run; allow short local reversals. A single row's evidence must not move more rows than it has support from.
5. **Replace the straight-line fill of un-evidenced rows** (FastSolve `Interpolated`/`OpenEnd`) by the same per-row cost search inside the interval between anchors, with the anchors as hard constraints.
6. **Self-check against the user's own criterion.** After solving, compute the full-resolution (Q) difference of Target vs chosen donor and vs ±1 on the comp canvas and take the cheaper when it wins by a threshold; report the number of rows this changes.
7. **Make it diagnosable.** Persist per row in the RefineReport: tier, cost of prior±1, margin, and which rule fixed the row (preserved / reverted / DP / locked). Today only changed rows and margins reach the log.
8. Re-check Face/Lips only after U3; do not assume C1–C3 apply to them.

## U1 result (2026-12-17)

Role: Researcher, read-only. Code read at repo `e40ebf5`. **Outcome: NOT READ — the folder is unreadable from the SSH session on Kamino-3.** No row table, no tier counts, no `LastWriteTime`s. Nothing on any machine was changed, created or copied.

### Access record (`ssh nick@kamino-3`, PowerShell, read-only, each command < 60 s)

| # | Query (bounded to the approved folder, or drive metadata only) | Result |
|---|---|---|
| 1 | `Get-ChildItem -LiteralPath 'R:\Shiftloom_PLuginsCache\results' -Depth 1` | `DriveNotFoundException: A drive with the name 'R' does not exist.` |
| 2 | Drive metadata: `Get-PSDrive -PSProvider FileSystem`, `subst`, `Get-ItemProperty HKCU:\Network\*`, `Win32_LogicalDisk`, `Get-Volume`, `query user` | SSH session (same user `kamino-3\nick`) sees only `C:` and `D:`. `HKCU\Network\R` → `\\192.168.100.8\Kessel` (Microsoft Windows Network): **`R:` is a mapped NAS share.** Mapped network drives belong to the logon session that mapped them (nick, console session 1, active since 12/12); the SSH logon session does not inherit them. |
| 3 | The same folder by its UNC target: `Test-Path '\\192.168.100.8\Kessel\Shiftloom_PLuginsCache\results'`, then `Get-ChildItem` | `UnauthorizedAccessException: Access is denied.` (no credential for the share in this session) |
| 4 | `cmdkey /list` filtered to `192.168.100.8` / `Kessel` | no entry: the share's credential exists only inside the console session. |

Not run because they would be changes: `net use`, `New-PSDrive`, `New-SmbMapping`, any scheduled task. No search for copies elsewhere on disk (outside the approved folder). **Source paths and `LastWriteTime`s of the newest Shot 28 / Shot 46 results: none obtained.**

### Per-row table (comp frame · tier · prior phase · final phase · `changes` margin · kT/kS/keptPrior) and tier counts

**Not produced.** The hand-found corrections 15→14, 21→19, 36→33 (`docs/notes/shot28-analysis-modes-r4.md:38`) are **not compared** with stored prior/final rows. Whether the stored prior rows sit 1–3 frames off, and which tier/rule produced it, remains unknown.

### What the stored file can answer — settled from the serialiser (code read, not the file)

`analysis.txt` is the text form of the `Analysis` record (`after_effects_ma2/MotionAlign2AE.cpp:3036`; field lists in `engine/perf/Analysis.cpp`). The U1 columns therefore classify without the file:

| U1 column | Stored? | Field (file:line) |
|---|---|---|
| comp frame / Target row | yes | `Recipe.targetFrame` (`Analysis.cpp:126–128`) |
| tier of the prior row | yes | `Recipe.tier` = `FastTimingTier` {NotRun 0, Accepted 1, Timed 2, Approximate 3, Interpolated 4, OpenEnd 5, Unsupported 6} (`engine/FastSolve.h:208`, `Analysis.h:40`), filled at `Dispatch.cpp:1507`, `:1822`. Tier counts are derivable per shot from the file. |
| prior phase | yes | `Recipe.donorIndex` + `Recipe.weight` (`Analysis.cpp:127`); this is the refiner's `priorPhase[r]` (`Dispatch.cpp:647–649`) |
| final phase | yes | `Decision.phase`, `Decision.donor` per row (`Analysis.cpp:131–134`); plus `samples.rows[]` = `SampledRow{phaseBits, reason, protect, constrained, op, index}` (`:143`; valid when sampled, `Analysis.h:55`) |
| `changes` margin | **changed rows only** | `RefineReport.changes[]` = `RowChange{row, prior, value, margin}` (`Mode.h:54`, `Analysis.cpp:205`), pushed only when final ≠ prior by more than 1e-9 and the row is not fixed (`Dispatch.cpp:941–945`; margin clamped to 1e6). A row kept at the prior has **no** stored margin. |
| kT / kS / keptPrior | yes, per shot | `RefineReport` (`Mode.h:69`, `Analysis.cpp:213–216`): also gaps, repeats, absent, maskAbsent, `reportRow[3]`, support/mask boxes, fingerprints, `termMean[4]`, `motionShare` |
| cost of prior and prior±1/±2 (any candidate cost) | **no** | not in any serialised struct |
| rule that fixed the row (preserved-3 % · reverted-low-margin-run · DP · locked · `limitFastStalls` · `spreadRepeats`) | **no** | only the coarse `SampledRow.reason` (`SampleReason` Manual/Strict/Singleton/ShotEdge/ActiveEnd/Refined/Protected/Unresolved/Held/MeasuredRepeat/GapScored, `Timing.h:58`); every refine path writes `Refined` or `Strict` (`Dispatch.cpp:164, 257, 896, 1618`), so the C1/C2 rules cannot be separated from it |

### Conclusion

1. **U1 is OPEN, not failed on content.** `R:\Shiftloom_PLuginsCache\results` is a per-logon-session NAS mapping (`R:` = `\\192.168.100.8\Kessel`); SSH has neither the letter nor the share's credentials (`Access is denied` by UNC, no `cmdkey` entry). Ways to read it: (a) a desktop agent in console session 1 (low-cost model, per rules); (b) the user copies the two newest Shot 28 / Shot 46 result folders to a local path (e.g. under `D:\ShiftloomBuild\`); (c) NAS credentials via `request_secret` so a session mapping can be made. No choice was made here.
2. **U2 diagnostic logging is needed regardless of U1.** The stored record can give tier counts, per-row prior/final phase, and margins for changed rows only. The 94–96 % of rows kept at the prior (C1) carry no margin, no cost and no deciding rule in the file, so the per-row `cost(prior±k)` table and "which rule fixed this row" can only come from new logging (U2, fix direction §5.7).
3. The hand-found corrections (15→14, 21→19, 36→33) remain unverified against stored rows; the only stored-vs-truth datum on record is still the logged 2026-12-16 21:23 run (row 36: 33>32, m 0.098, C3).

## U3 result (2026-12-17)

Role: Researcher, read-only. Nothing built, run or edited except this section. Read in full: `features.rs` (1039 lines), `timing.rs` (1568), `input.rs`, `mod.rs` of the Rust engine crate, plus a bounded read of the plug-in's caller `bridge/src/align.rs:228-246, 440-492` (outside the folders named in my brief; flagged). Abbreviations: **F** = `features.rs`, **T** = `timing.rs`, **I** = `input.rs` (all in `src/align/` of the crate), **B** = `bridge/src/align.rs` of this repo.

### U3.1 Source the plug-in builds

- Both AE plug-ins and the Linux Nuke plug-in build the Face/Lips engine from `third_party/shiftloom-engines`: default `SHIFTLOOM_ENGINES_DIR` (`CMakeLists.txt:42`), staged as `<build>/bridge/engine` (`cmake/SharedEngines.cmake:26`), dependency `bridge/Cargo.toml:11` (`shiftloom-engines = { path = "engine" }`), `cargo build --offline --locked --release` (`cmake/SharedEngines.cmake:37`). Caller: `bridge/src/align.rs` (`sl_follow_solve_v1` `B:414` → `solve` `B:512`).
- That copy is **byte-identical** to the workspace crate `/home/npittas/.t3/projects/shiftloom/crates/shiftloom-engines`: same sha256 for `src/align/{features,input,mod,timing}.rs` and `Cargo.lock` (`diff -rq`: only the extra README). Workspace: last commit touching the crate `07bb26928` (HEAD `bba71e6be`, crate clean). This repo: added in `0f404d3` (2026-12-17); its README says it was copied 2026-12-17 from Kamino-3 `D:\ShiftloomBuild\deps\shiftloom-engines`, "exact tree working AE build used". Kamino-3 was not read (not needed).
- Not verified: that the binary behind the Shot 28/46 logs (2026-12-16/17) came from exactly this tree; the README sentence is the only evidence.
- The Rust engine has exactly two modes, `Priority::{Face, Lips}` (F:24-29). There is no Person/People mode in it; People runs on the C++ path, so C1-C4 apply to People and not to Face/Lips.

### U3.2 Derivative / motion convention

- The only temporal derivative in the crate is the lip-change term of `features::normalize` (F:750-876): `change[i] = (mouth2[i]/eye3[i] - mouth2[i-1]/eye3[i-1]) * rate / 25` (F:775), stored on the **later** sample `i` (F:777), loop from `i = 1` (F:756; the first sample of every shot slice has none). It is a **backward difference**. `mouth2` = 2D distance of landmarks 13-14 in format px (F:655-657), `eye3` = 3D eye span.
- Computed only when `native[i] - native[i-1] == 1` (F:758) and `derivative_broken` is false (F:761). `select_subject` breaks the derivative on any sample whose native ordinal is not exactly previous + 1 (F:674-681); `Sample::unavailable` rows are born broken (F:213).
- **Target and Source use the same function and the same convention** (T:460-465): Target with `target_ticks = target_start + row` and `target_fps`; Source with the real native ordinals of the donor table and the Source media rate. Target held/repeated slots arrive as `Sample::unavailable` from the bridge (`B:239-241`); the bridge breaks the Target derivative wherever the host's `adjacent` flag is 0 (`B:454-457`). The Source table holds one entry per distinct native sample, padding and repeats excluded (I:56-66).
- fps scaling: each stream multiplies by its **own** rate / 25 (comp rate for Target, media rate for Source), then each component is z-scored within its own stream and shot (median; scale = max(P95 - P05, floor), F:832-835, 857-858; change floor 0.04, F:107). The per-stream scale absorbs the rate factor: it changes neither sign nor index.
- Timing units: positions `x` are integer Source native ordinals (T:427); rows are all Target output slots; the DP step target is the exact rate ratio `rate_v` (T:428) or the exact slope between two pins (T:663-667). No rounding anywhere before the final donor choice; the only snap is the nearest-donor fill of U3.3 item 6.
- **(2) verdict: no forward/backward/central asymmetry and no index shift between the streams. A constant ±1 does not come from the convention.**

### U3.3 How ±1 neighbours are decided

Per shot (T:434-935):

1. **Pair costs** for every active Target row × every donor of the shot (T:500-518): P = patch NCC cost, L = landmark cost (U3.4).
2. **Row ranking per channel** (T:523-546): all donors sorted by cost, exact ties → earlier donor (T:527-534). Winner, runner-up (= the ±1 neighbour for a talking head), `gap = c[runner] - c[winner]`. Shot scale = **median of the row gaps**, floor 0.005 (T:547, `GAP_FLOOR` T:174).
3. **Unary** (T:638-641): per channel `0.5 * (0.25 + 0.75*r*min(1, g/0.005)) * clamp((c - c[row winner]) / scale, 0, 8)`, summed over channels, `+0.5` per missing channel, `8.0` with no channel (`UNSUPPORTED` T:172). `r = 1` requires the cell to be the row's own winner (T:629-633), where the clamp is 0, so the reciprocal-support factor `r*g` **never changes a value**. Effective unary: `0.125 * (c - c_min) / median_gap` per channel for every non-winner, `0` for the winner. It is purely **relative to the row's own best**: no absolute confidence, **no explicit ±1 tolerance**. A neighbour's price is its distance from the row minimum in units of the shot's median winner-runner-up gap.
4. **DP** (T:258-316, 650-713): hard monotone (predecessor `k <= j`, T:275-276), repeats and skips legal, step cost `0.45 * (x[j] - x[k] - v)^2` (`STEP_PENALTY` T:170, T:281-282). Exact ties → earlier predecessor (T:291), earlier terminal donor (T:690-692). Row 0 and the terminal row have no step constraint on their outer side (T:652, 690-703).
5. **Status** (T:716-763): Strict = unique reciprocal minimum in both channels, both forward gaps >= 0.005, positive reverse gaps, no winner conflict; Approximate = usable with any positive gap; **Unresolved = no finite cost, or both gaps exactly 0 or missing**.
6. **Retain / fill** (T:765-891): Strict **and Approximate rows keep the DP donor**. Only Unresolved rows are replaced: linear interpolation in native units between the neighbouring retained rows (T:775-782), open ends extended by exactly `rate_v` per row from the first/last retained row (T:784-793), a shot with no retained row starts at its first eligible donor and plays at `rate_v` (T:795-805); then clamped to the bracket and snapped to the **nearest eligible donor, tie → earlier** (T:862-888).
7. No post-processing for Whole (no stall limiter, no spread): `resolve_samples` maps each decision `Direct` (T:1270-1310). For the RIFE samplers it only refines Approximate rows inside equal-phase runs by at most ±0.5 around the chosen donor (T:1437-1438, 1505) and never changes the integer donor.

Consequences for ±1 and ±2 (arithmetic from T:638-641 and T:682, two channels):

- **v = 1 (same rate).** One row off the diagonal and back costs 2 × 0.45 = 0.9; it needs the diagonal donor to be more than 7.2 median gaps worse than its winner, summed over channels (3.6 each when both agree). A block of K rows shifts by 1 **as a unit** at the same 0.9 (two end transitions), so it moves when the mean per-channel excess of the diagonal donor over the row winner exceeds `3.6/K` of the median gap: 7 % for K = 50, 36 % for K = 10. Weak, one-sided evidence moves whole sections; a section that is wrong is corrected only when the evidence against it reaches the same sum.
- **v ≠ 1 (rate conversion, e.g. 24/25).** The minimum-cost path carries one stall per 25 rows (a 0-step at v = 0.96, a 2-step at 25/24, one per 24-25 rows), and the stall's **position is free**: the step sum does not depend on where it sits. Moving the stall across a stretch of rows shifts that whole stretch by exactly 1 at **zero** penalty. Where it sits is decided only by the sign of the summed weak unary evidence over the stretch (any positive sum), exact ties going to the earlier path. Between two anchors with a 25-row span, up to 24 consecutive rows on either side of the stall therefore sit at +1 or +0 relative to each other on evidence far below any threshold. Two stalls inside one long run give ±2 the same way.
- **Sharp wrong row.** A blink, mouth peak or head turn matched to the wrong event forces the path through its winner; both neighbouring runs are pulled toward it until their own evidence sums to 0.45 per end (minus whatever a free stall absorbs). This is the Face/Lips counterpart of C2.
- **Rows without a face measurement** (no face, two faces, or Target track lost: `select_subject` breaks the track for the **rest of the shot** on one centre jump larger than the eye distance or an eye-ratio outside 0.5-2, F:715-716, and never reacquires, F:670, 709-710) are Unresolved → straight-line fill between the retained anchors, exactly C4. The head and tail of every shot before the first / after the last measured row are a 1:1 `rate_v` ramp (T:784-793).
- **Source track loss** makes every later donor of the shot ineligible (T:469-472, 596-599 leave `∞`); the monotone path then stalls on the last associated donor for the rest of the shot (repeat cost 0.45 or 0.415 per row): a flat run, not a shift.
- **Earlier-direction bias** exists only on exact ties (T:534, 291, 692, 880): equal f32 costs or a phase exactly on .5. Not a general ±1 source.

### U3.4 What is compared

Landmarks plus tiny luma patches. No whole-picture pixels, no optical flow, no frame-difference matching (F:12-13: "Whole-picture matching is deliberately absent").

- **P (patch)** F:891-983: four 9×9 grids (`GRID` F:82) centred on the left-eye midpoint (33/133), right-eye midpoint (362/263), nose (1) and mouth (13/14) (F:402-410), in a canonical face frame (eye separation 60 px, eye midpoint (64, 52), F:71-72), spacing 2 canonical px for eyes and nose, 3 for the mouth (F:86), i.e. 1 canonical px = eye separation / 60 format px. Bilinear Rec.709 luma of the measured frame (F:514-518), inside the inset oval only (F:79, F:413-446). Cost = (1 - NCC)/2 (F:956-957), minimum over nine Source shifts of ±2 canonical px (F:89-101, F:908-962); a shift counts only with weight sum >= 20.25 and both standard deviations >= 3 luma units (F:102-103, 926, 950). Weights Face [0.2, 0.2, 0.2, 0.4], Lips [0.1, 0.1, 0.1, 0.7] (F:31-35).
- **L (landmark)** F:985-1033: four groups of per-shot z-scored scalars: lip geometry (3D 13-14, inner gaps 82-87 against 312-317, width 61-291, each / 3D eye span, F:605-623), the lip-change derivative (U3.2), expression (jawOpen, mean smile, F:627-633), head (yaw, pitch, roll, eye midpoint x/W, y/H, F:638-650). Per component `min(1, |Δ|)` (F:878-884), group mean, weights renormalised over available groups: Face [0.30, 0.10, 0.25, 0.35], Lips [0.40, 0.20, 0.30, 0.10] (F:38-43). In Lips mode an unsupported mouth on either side removes all speech groups (F:1001-1002).
- **Resolution**: whatever the host feeds as Target/Source "format" (`j.tw/th`, `j.sw/sh`, `B:120-123`, size check `B:246`); the crate does not rescale. The ±2 canonical px Source shift search is smaller than one frame of ordinary head motion at 1080p, so adjacent frames differ in P mainly by motion, not by time. Landmarks (478 points, blendshape scores, facial matrix) come from the host's face worker (I:37-43); identity, visibility and person id are not used.

### U3.5 Verdict

- **A constant-sign, all-sections ±1/±2 is not explained by the Rust engine.** The derivative is the same backward difference on the same (later) index in both streams, positions are integer native ordinals with no rounding before the choice, and the only directional bias is on exact ties.
- **Section-wise 1-2-off with sharp ends is consistent with this engine's decision stage**, by three code-confirmed mechanisms: (a) whole blocks move on very weak one-sided evidence, because the unary is only relative to each row's own minimum and a block shift costs just the two end transitions (0.9 at v = 1; **0** for the free stall of every 25-row window at v ≠ 1); (b) one sharp wrong row drags both neighbouring runs; (c) rows with no face measurement are straight-line filled between anchors and the head/tail of each shot is a 1:1 ramp. Which one produced the user's Face/Lips sections is **unmeasured**: no per-row cost, gap or status is logged (same gap as U2).
- Smallest next step (read-only, no logging change): the Rust `Decision` already carries, per row and channel, the forward/reverse winner, runner-up and gaps (T:110-125, T:128ff). If the stored analysis record keeps them, a table like U1's for a Face/Lips result shows per row whether the ±1 neighbour was within the free-stall range. Whether the C++ record (`engine/perf/Analysis.cpp`) serialises these fields was not checked here.
- Fix direction for Face/Lips (adds to §5, does not replace it): decide ±1 with an appearance-tolerant integer-neighbour measure at working resolution; replace the hard monotone + quadratic step by the run-offset model of §5.4; surface the stored channel gaps in the log.
