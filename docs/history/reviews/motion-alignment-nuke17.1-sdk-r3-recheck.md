# Independent SDK recheck of motion alignment r3

**T01 REVISE on one plan-scope statement. T02 REVISE on the writer sequence and the same scope statement. T03 remains BLOCKED.** The four previous T01 hash/publication objections are resolved. Neither prerequisite receives formal check-off on these exact attachments.

| Document | Verified SHA-256 |
| --- | --- |
| Plan r3 | 9c2e1faed4746614d3da8629a0acc1dde83805c00dea2c9f6dd56eb3e64df72c |
| Previous SDK review | 524671f92906d017158792adcb23f7f29affc46190c82292e15db930ede8c763 |
| Time/hash addendum | ffe60403ff84be898561715f35c3766dbdae7217bd38e89886359b969ed96767 |
| Key-interpolation addendum | 5d39bd2e227301d8f01d8f55783ffca955a0c979d788ae301160d46ac9350408 |

## 1. T01 — time, hash and publication

The bounded search found the sole header occurrence of `input_frame` in the comment at `include/DDImage/Execute.h:22` and no occurrence in the bundled NDK guide sources. The split guide and hashing guide support the corrected per-context interpretation. Omitting a custom frame contribution leaves the inherited input and knob terms in place. The addendum distinguishes construction from Analyze execution. See `Documentation/NDKDevGuide/_sources/split-and-execute/split.rst.txt:15–39`, `advanced/hashing.rst.txt:4–28` and `include/DDImage/Op.h:1376–1395` under /opt/Nuke17.1v1.

Sections 3.1–3.3 restore the owner, generated input indices, context, meaningful upstream hash and full ordered identity on both inputs. They specify copying before capture reset, a fresh full-range Execute held through the publication decision, and retention of the previous complete record on mismatch. The API basis is `Execute.h:78–106` and `Op.h:526–534`. The addendum preserves the configuration and payload checks and removes the per-render whole-range acquisition. Section 3.4 correctly requires recorded off-current change rejection and unchanged-control publication at T18/T19. Concurrent edit exclusion and publication order remain open host checks.

**Minimal scope correction.** Section 2 item 3 calls `flagged` a per-frame manual animated knob contributing to the render hash. R3 §3, “Find next flagged” and “Reviewed,” defines flags through the MA1 `needs_review` field and the active exact `reviewed` key. Sections 7.8–9 bind slip/review keys to the epoch. Remove `flagged` from the manual knob list. No change to the hash or publication protocol is required.

## 2. T02 — exact keys and constant interpolation

The corrected references support explicit channel/view selection, exact membership, present-zero, separate removal, and a per-view census. The C++ argument orders are correct in `include/DDImage/ValueStuffI.h:334–339,365–390`. The addendum withdraws boundary keys, duplicate-time insertion assumptions and mutation of a key copy. The T13 implementation assignment and T18/T19 live evidence are appropriate. The specified nonzero → zero → absent sequence, product-visible effect, neighbor cache/pixels and fresh-process restoration are observable checks owned by the independent host reviewers on their respective platforms.

**Three corrections to §2 are required before T13 can use the sequence.** Python references below are installed under `Documentation/PythonDevGuide/Nuke/_autosummary`.

1. Lines 26–31 call `setValueAt` twice on first creation and lines 41–43 classify false as failure. The detailed return entry at `nuke.Array_Knob.html:1530` says the Boolean reports whether the value changed and is safe to ignore. An identical second write can therefore report false. After optional successful `setAnimated(c,v)` (same page, line 1389), call `setValueAt(value,F,c,v)` once. Use same-view exact membership and stored value to distinguish an unchanged valid write from failure. Continue to interpolation even for an unchanged value.
2. Lines 37–40 skip constant interpolation whenever the fallback creates the key. `nuke.AnimationCurve.html:878` documents that `setKey(t,y)` returns a key, with no constant-interpolation guarantee. The simplest correction is to drop the redundant fallback. The animated knob write already creates or updates the key. Require exactly one matching key from the selected curve, then call `curve.changeInterpolation([key], nuke.CONSTANT)` on every successful write. Treat missing or ambiguous membership as a failed postcondition. The mutator returns None (same page, line 708), so omit the misleading assignment to `ok`.
3. Line 21 also offers `node['flagged']` as a writer target. Remove it and retain r3's existing slip/review and current-epoch rules. Flag navigation reads the MA1 flag and active reviewed membership as specified in §3.

These are documentary corrections within r3. No new host interaction, instrumentation or plan revision is required by these findings. Recheck the corrected attachments in T01 → T02 order before dispatching T03. This review used installed 17.1v1 text only. No SDK call, build, application launch or test was performed.
