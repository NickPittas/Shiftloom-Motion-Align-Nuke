# Nuke 17.1 key-interpolation addendum — r3 (T02, documentation-only research; corrected revision)

**Status:** RESEARCH DELIVERABLE, corrected against `docs/reviews/motion-alignment-nuke17.1-sdk-r3-review.md` (SHA `524671f9…`, T02 REVISE) and the minimal corrections of `docs/reviews/motion-alignment-nuke17.1-sdk-r3-recheck.md` (SHA `9fd11813…`: unified writer, one `setValueAt` call, false/unchanged return not a failure, `changeInterpolation` on every successful write, no `setKey` fallback, no `flagged` write target; read/remove paths unchanged). Applied in the body; no appended-only note. Closes plan r3 gate-A task T02 / gate **D-T03-9**. Documentation-only; no build, host launch, GUI, media, test, or crash reproduction; no commit. Sole changed file. **No self-check-off** — the Independent SDK Reviewer checks off T01 then T02; T03 belongs to the Independent Plan Reviewer.
**Claim classes:** **[E]** line-cited fact from installed official documentation/headers; **[P]** proposed product behavior grounded on [E]; **[U]** runtime/interop boundary with named owner.
**Sources (bounded, official Nuke 17.1v1):** `Documentation/PythonDevGuide/Nuke/_autosummary/nuke.AnimationKey.html`, `nuke.AnimationCurve.html`, `nuke.Array_Knob.html` (Int_Knob and Boolean_Knob both list Array_Knob as their base — cited anchors below), `nuke.Knob.html`; NDK `include/DDImage/{ValueStuffI,Knob}.h`; plan r3 §7; SDK addendum (r3) §3. No global/home/mount/system searches; waits ≤ 15 s.

---

## 1. D-T03-9 resolution: documented constant interpolation, with stated limits (review item 1)

- **[E]** `nuke.AnimationKey.html` (class synopsis and attribute docs): `class nuke.AnimationKey(x, y, interpolation = nuke.SMOOTH, extrapolation = nuke.CONSTANT)`, with legal interpolation values including **"CONSTANT: value of curve equal to y of point to left."** Passing `nuke.CONSTANT` as the third constructor argument is supported at the reference level. **Endpoint extrapolation has separate rules** (the `extrapolation` attribute doc governs behavior left of the first / right of the last key); constant *interpolation* between keys says nothing about endpoint extrapolation, and the writer below does not rely on extrapolated segments.
- **[E — stated limits]** `AnimationCurve.addKey(keys)` documents **insertion** ("Insert sequence keys") and gives **no duplicate-time replacement guarantee**. The property listing documents `AnimationKey.interpolation` as a property but does **not establish** that assigning to a key object returned from `keys()` updates the owning curve. This addendum therefore uses only the documented **mutator** `AnimationCurve.changeInterpolation(keys, type)` ("Change interpolation (and extrapolation) type of keys") for in-place interpolation changes, and never modifies a fetched key copy expecting curve effect (see §2).
- **[P — withdrawn claim]** The prior revision asserted unconditionally that evaluated values on frames before F are unaffected. **Withdrawn.** With `CONSTANT`, the evaluated value between keys equals the left key's y, but endpoint/extrapolation and single-key curves are governed by the separately documented extrapolation rules (§1 first bullet); no unconditional F±1 evaluated-value claim is made. F±1 behavior is instead stated as the exact-membership result of §3 plus the live unchanged-control gate of §4.

## 2. One view-consistent writer; create / update / read / remove / unchanged / failed paths (review item 2)

All Python calls cited to `nuke.Array_Knob.html` anchors (`isAnimated`, `setAnimated`, `setValueAt`, `animation`, `isKeyAt`, `valueAt`, `removeKeyAt`) and `nuke.AnimationCurve.html` anchors (`keys`, `size`, `setKey` — cited as documented but **not used as a creation fallback**, see §2 — and `changeInterpolation`). One **view-consistent** channel/view pair `(c, v)` is carried through every operation, including the C++ read (§3).

**Create / update (single unified authoring path):**
```python
k = node['slip']                                   # or 'reviewed'; there is no 'flagged' write
                                                   # target (flag navigation reads MA1 needs_review
                                                   # plus the active reviewed key, plan r3 §3)
if not k.isAnimated(c, v):                         # [E] isAnimated anchor
    if not k.setAnimated(c, v):                    # [E] setAnimated anchor ("requires the knob's
        raise ...                                  #      value be initialized") — enablement failure
                                                   #      handled, not ignored
k.setValueAt(value, F, c, v)                       # [E] setValueAt anchor, called ONCE for new or
                                                   #      existing state; the Boolean return reports
                                                   #      whether the value CHANGED (nuke.Array_Knob.html
                                                   #      return entry) and is NOT treated as failure —
                                                   #      an identical second write can report false
curve = k.animation(c, v)                          # [E] animation anchor -> AnimationCurve or None
if curve is None: raise ...                        # handle None before use
matches = [kk for kk in curve.keys() if kk.x == F] # [E] keys anchor
if len(matches) != 1: raise ...                    # exactly ONE matching key required; missing or
                                                   # ambiguous membership = FAILED postcondition
curve.changeInterpolation([matches[0]], nuke.CONSTANT)  # [E] documented MUTATOR on the owning curve,
                                                        # applied on EVERY successful write including
                                                        # an unchanged value; the mutator returns None
                                                        # (nuke.AnimationCurve.html return entry), so no
                                                        # return value is checked
# postcondition (same channel/view): exact membership + stored value distinguish an UNCHANGED
# valid write from a FAILED write — see the Read path below; setKey is NOT used as a creation
# fallback (setKey(t,y) -> Key documents no constant-interpolation guarantee), so no creation
# path exists that could leave non-constant interpolation
```

**Read (exact membership):**
```python
if not k.isAnimated(c, v):                         # [E] — nonanimated view: return ABSENT before
    return absent                                  #      accessing or creating any curve
curve = k.animation(c, v)
if curve is None: return absent                    # [E] handle None
present = k.isKeyAt(F, c, v)                       # [E] exact-frame membership in the SAME view
value_at = k.valueAt(F, c, v) if present else None # [E] valueAt anchor
census = curve.size()                              # [E] per-view census via the selected curve's
                                                   #      size() — getNumKeys() is NOT used: the
                                                   #      cited entry does not document a two-argument
                                                   #      (channel, view) call (prior-revision error
                                                   #      removed)
```

**Remove (distinct clear operation only):**
```python
if not k.isAnimated(c, v): return already_clear    # [E] nonanimated view: already clear
removed = k.removeKeyAt(F, c, v)                   # [E] removes the key at F only; other keys preserved
```
`removeKeyAt` is used **only** in the clear operation; it is never part of create/update. There are **no sentinel keys**: an override is represented exclusively by a real key at F, so no extra key exists to bleed membership to other frames (§3).

## 3. Exact membership for each consumer (review item 3)

- **[P]** A **present key at F with value zero is a manual override** (explicit zero). **Absence at F selects automatic behavior**, irrespective of the evaluated curve value at F. The same membership rule applies to: reviewed membership and MA1-flag navigation (there is no `flagged` knob — navigation reads the MA1 `needs_review` flag plus active reviewed membership, plan r3 §3), and plan r3 §7's epoch applicability checks — consumers never read evaluated values as authority.
- **[P — corrected]** The prior revision's proposed **boundary keys are deleted**: an extra key at F+1 would itself create membership at F+1 and corrupt the exact-membership logic. One real key at F, no others.
- **[P]** **F±1 preservation** means: existing key *presence*, *effective value*, rendered *pixels* and *cache behavior* at F−1 and F+1 are unchanged by an edit at F. Exact membership addresses the **logical read**; it does **not** show how the host hashes the evaluated knob at neighboring frames — that remains the live neighbor-cache gate (SDK addendum D-T03-4 / §4 below), never claimed from this documentation.
- **[E — view consistency on the C++ side]** `ValueStuffI.h:334–339` `is_key_at(time, channel, view)`; `ValueStuffI.h:365–390` distinguish `get_value_at(time, channel)` (no view argument) from `get_value_at_view(time, view, channel)`. The plugin's reader therefore uses `is_key_at(F, c, v)` and `get_value_at_view(F, v, c)` so the read view equals the written view; `get_value_at` without a view argument is not used as the authority.

## 4. Interop and verification ownership, bound to existing checks (review item 4)

- **Ownership corrected:** T16 reviews the diff/packages and T17 is offline; **neither owns a live Python-write/C++-read result**. **T13 owns the writer/reader implementation.** **T18 (Mustafar worker) and T19 (Kamino worker)** own the live control checks on their respective platforms, with the **independent Linux / Windows host reviewers** owning check-off, as in T01 §3.4.
- **[U] D-T02-1 (bound to those existing checks):** recorded live evidence, per platform, that after the §2 write path the C++ surface of the plugin knob observes: (i) **write nonzero** at F → `is_key_at(F,c,v)` true with that value; (ii) **replace with zero** at F → still `is_key_at` true with value zero (present-zero ≠ absent); (iii) **remove** at F → `is_key_at` false — **zero distinguished from absence** (zero-to-absent roundtrip); (iv) effective behavior through the product UI — Before/After, flag navigation or donor provenance showing the override active at F only; (v) **unchanged control**: F±1 cache/pixels and presence unchanged; (vi) **fresh-process restore** of all keys (save, quit, relaunch, reopen — census via `size()`, times/values via `keys()`). **A Python-only readback or a list of SDK symbols cannot pass this gate.** `Knob.h`'s script interface (`Knob.h:120–122`, `to_script/from_script`) documents serialization *facilities*, not successful cross-language observation or exact save/reopen behavior — both are asserted only by this recorded evidence.
- **FAIL:** any discrepancy in (i)–(vi) remains **FAIL pending separate disposition**; the disposition (helper fully C++-side, or protocol change) returns to the planner — it is not resolved silently here, and no undocumented C++ interpolation encoding is proposed as a fix.

## 5. Documentary boundary and verdict (for Independent SDK Reviewer check-off)

- Review items 1–4 applied in §§1–4. No per-render rescan, altered lock policy, new instrumentation, or undocumented encoding is introduced; the writer/reader work is already T13's scope and the live checks are already T18/T19's scope — therefore **no plan change is required by this correction**; plan r3 hash and the review record are untouched.
- **DONE (plan T02):** met as corrected — documented constant-interpolation mechanism with stated limits (§1), one view-consistent writer with separated create/update/read/remove/unchanged/failed paths using the documented mutator (§2), exact-membership rule per consumer with boundary keys removed (§3), interop gate bound to T13/T18/T19 with independent host reviewers (§4).
- **FAIL/stop:** not triggered. Formal check-off order T01 → T02 → T03 per the review.

**Document SHA-256:** recorded by the orchestrator at bind time (supersedes `4f2afe00…`).
