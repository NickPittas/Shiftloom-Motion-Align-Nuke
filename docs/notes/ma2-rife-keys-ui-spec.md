# Spec: Motion Align 2 auto RIFE keys, Reset to analysis, grouped Pairs, no twirl (AE + Nuke)

Rebuilt 2026-12-17 after the original file was deleted with the dev repo. Content = the user's words and decisions as recorded in the orchestrator session.

## User's words (2026-12-17)

"the timing key needs to be added in rife. when motion align is added and analysis finish, the same rife keyframes needs to be added, like adding rife, and we should be able to change them, or reset the analysis back to the original. When analysis starts the effect parameters are all set to open in the timeline, we do not want that. The extra pairs in the parameters of the effect, need to be grouped and compacted and only open when the user actually opens them. The mask and generate rife should also be on top of that group, not under that group."

## User decisions

1. After Analyse finishes, a RIFE Retimer is added (or updated) automatically with the analysis timing keys, like adding RIFE by hand.
2. "Reset to analysis" button restores the keys from the saved analysis (analysis is kept).
3. Timing key ID shown only in the dock message, not in Effect Controls. The keys themselves are editable ("the timing key is suppose to be changed right?").
4. Pairs stay in Motion Align 2, in one collapsed group that opens only when the user opens it. Mask and Create RIFE Retimer sit above that group.
5. No automatic twirl-open of the effect in the AE timeline when Analyse starts.
6. Both After Effects and Nuke.
7. Reset available in the AE effect and the AE dock, plus the Nuke dock.
8. Render timing renders the user's edited keys (no refusal when keys differ from the analysis).

Plan: `ma2-rife-keys-ui-plan-r2.md` (USER APPROVED r2, 2026-12-17).
