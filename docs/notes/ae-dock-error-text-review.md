# Review: AE panel error text retention fix (`c078560`)

**Verdict: PASS**

Reviewed commit `c078560d17140dc54b8211dac792c7810ed6f3dd` (`after_effects/cep/panel.js`) against diagnosis `docs/notes/ae-dock-error-text-debug.md` (`7b00b17`). Source-only review; no code edits, builds, or tests.

## Checks

1. **Real code paths (`after_effects/cep/panel.js:8`, `:228-232`, `:258`):**
   - `render(data, action)` is invoked only from `invoke`'s `reply` (`panel.js:311`), receiving the exact `action` string passed to `invoke(action, time)` (`panel.js:256`).
   - When a real action (`action !== "inspect" && action !== "read"`) fails, `bridge.jsx` populates `state.error` (`finish` at `bridge.jsx:255` or `call` catch at `bridge.jsx:357`). `panel.js:229` stores `kept = data.error` and `:232` displays it in red (`!!data.error === true`). Because `:230` is an `else if`, a failing action on a layer different from `lastLayer` (e.g., `connect`) does not clear `kept` on its own render before `lastLayer` updates.
   - When `inspect` (1.5 s stamp refresh at `panel.js:407-415`, tab click at `:324`, startup at `:404`) or `read` (`index.html:10`) runs next, `invoke` (`:258`) leaves `kept` intact while `bridge.jsx:303` resets `state.error`/`state.notice`/`state.message`. In `render`, `data.layer !== lastLayer` (`:230`) runs before `lastLayer = data.layer` (`:240`):
     - Same layer (`data.layer === lastLayer`): `kept` survives, `:231` matches `(action === "inspect" || action === "read") && !data.error && !data.notice && kept`, and `message(kept, true)` restores the red error text.
     - Different layer or cleared selection (`data.layer !== lastLayer`, including `undefined !== lastLayer` on empty selection per `bridge.jsx:286-291`): `:230` resets `kept = ""`, and `:232` displays the new selection's normal status.
   - When the user triggers any next real action (`action !== "inspect" && action !== "read"`), `:258` clears `kept = ""` after the `if (locked || seeking || pointer !== null) return;` guard (`:257`), so blocked clicks while busy/scrubbing do not clear `kept` and genuine actions do.

2. **Existing status messages:**
   - **Success text:** Cleared `kept` leaves `:231` false and `:232` executes the exact prior expression `message(data.error || data.notice || data.message || "Ready", !!data.error)`.
   - **Notices:** `:231` checks `!data.error && !data.notice`, so any notice (or error) from `inspect`/`read` or any real action is not shadowed by `kept`.
   - **Progress:** `reply`'s `data.busy` path (`panel.js:294-307`) and `progress()` (`:251-255`) are unchanged.
   - **Engine-change status line:** Both the effect-menu pick warning (`panel.js:235-239`, running after `:231-233` with `lastEngine` still un-updated until `:240`) and the panel `<select id="engine">` `onchange` handler (`:327-335`) remain intact.

3. **Syntax and runtime:**
   - `let kept = "";` (`:8`) is declared in strict mode at the top of the IIFE before `render` and `invoke`. All expressions, parentheses, and references (`data`, `action`, `lastLayer`, `kept`, `message`) are valid with no syntax or runtime defects.

## Findings

None.
