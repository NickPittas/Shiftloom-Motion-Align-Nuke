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
