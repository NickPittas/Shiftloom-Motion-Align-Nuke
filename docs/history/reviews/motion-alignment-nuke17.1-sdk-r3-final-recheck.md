# Independent SDK final recheck for motion alignment r3

**T01 and T02 pass in order. T03 may proceed to independent plan review.** This signoff covers the two documentary findings carried forward from the prior recheck.

| Reviewed input | Verified SHA-256 |
| --- | --- |
| Prior SDK recheck | `9fd11813d27b80e228d0006a66b7014bf925311598e2870e67445e0a82135ea6` |
| Plan r3, scope reference | `9c2e1faed4746614d3da8629a0acc1dde83805c00dea2c9f6dd56eb3e64df72c` |
| T01 time/hash addendum | `4cf5041117235ea358c7ba5e40b5411cc04cfd55f3417da774642eaff49f48b6` |
| T02 key-interpolation addendum | `4664b477ba4f82feb6215b4155648edfc0600651708b657c03679bdcd84e8493` |

## 1. T01 time and hash

- [x] **T01 (D-T03-7) — DONE, Independent SDK Reviewer.** Line 23 of the time/hash addendum limits manual animated controls to `slip` and `reviewed`. Plan r3 lines 104–110 and 237–238 establish the navigation predicate. A frame qualifies when MA1 records `needs_review` and the frame lacks an active exact `reviewed` key for the current epoch. This removes the invented manual `flagged` hash input. The installed NDK guide supports the remaining per-frame/view knob-value contribution (`Documentation/NDKDevGuide/_sources/advanced/hashing.rst.txt:5–13` under `/opt/Nuke17.1v1`).

The prior acceptance of ordered whole-range capture and fresh prepublication comparison stands. Sections 3.2–3.4 still require both inputs, preservation of the prior complete record on mismatch, and host evidence for off-current edits and the unchanged control.

## 2. T02 exact keys and constant interpolation

- [x] **T02 (D-T03-9) — DONE, Independent SDK Reviewer.** Lines 21–46 of the key-interpolation addendum give first creation and update one shared write. After optional animation enablement, the writer calls `setValueAt(value,F,c,v)` once. The installed Python reference documents enablement and the required initialization (`nuke.Array_Knob.html:1388–1393`). Its detailed return entry at line 1537 reports whether the value changed. An unchanged value therefore takes the same interpolation path as a changed value.

The writer selects the curve for the same channel and view, requires exactly one key at F, and calls `curve.changeInterpolation([matches[0]], nuke.CONSTANT)` on it. A missing curve, missing key or ambiguous match fails. There is no fallback insertion. The documented mutator accepts the key sequence and returns None (`nuke.AnimationCurve.html`, `changeInterpolation` entry beginning at line 708). The stated write postcondition at lines 43–46 uses the read path at lines 49–62 to require exact membership and the requested stored value in that same view. The installed entries are `nuke.Array_Knob.html:1264` and `:1619`. All Python references here are under `/opt/Nuke17.1v1/Documentation/PythonDevGuide/Nuke/_autosummary/`.

The writer targets slip or reviewed. Section 3 applies MA1 flag navigation and epoch applicability consistently with T01. Exact present-zero reads and distinct removal retain their prior acceptance.

**Remaining gates.** T03 belongs to the Independent Plan Reviewer. T18 and T19 remain open for Linux and Windows host evidence on publication races, Python-write/C++-read behavior, neighboring pixels and cache behavior, and fresh-process restoration. This document records source review only.
