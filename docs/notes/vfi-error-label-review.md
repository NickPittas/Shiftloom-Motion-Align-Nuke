# Review: VFI interpolation error label (`64994f9`)

**Verdict: PASS**

Reviewed commit `64994f95f9c635b3383e4560f7f6b1b14d1b3ccd` (`framerepair/Rife.cpp:894,896`), follow-up to `docs/notes/vfi-reserve-skip-review.md`. Source-only review; no code edits, builds, or tests.

## Checks

1. **Session member `model` in `RifeSession::Impl::interpolate` (`framerepair/Rife.cpp:729,814,894,896,1140`):**
   - `RifeSession::Impl` stores `Model model = Model::Rife;` (`Rife.cpp:729`), initialized from `config.model` in `RifeSession::openExclusive` (`Rife.cpp:1136,1140`).
   - `Impl::interpolate` (`Rife.cpp:814-934`) has no parameter or local shadowing `model` and already uses `this->model` at `:840`, `:853`, and `:930`, matching `verifyReady` (`:769-775`).

2. **Label type and call signatures (`framerepair/Rife.h:29`, `framerepair/Rife.cpp:112,519,686-688,894,896`):**
   - `modelLabel(Model)` returns `const char*`, always a non-null string literal (`"GIMM-VFI"`, `"BiM-VFI"`, or `"RIFE"`).
   - At `:894`, `errorText(m.event, modelLabel(model))` binds the implicit temporary `std::string` from `const char*` to `errorText(const Json& event, const std::string& label = "RIFE")` (`Rife.cpp:112`), returning `std::string` into `Worker::withLog(const std::string&)` (`Rife.cpp:519`).
   - At `:896`, `"the " + std::string(modelLabel(model)) + " worker sent an unexpected event while interpolating"` constructs a `std::string` before concatenation and passes `std::string` into `Worker::withLog(const std::string&)`.

3. **RIFE messages unchanged (`framerepair/Rife.cpp:112-119,686-688,894-896`):**
   - For `Model::Rife`, `modelLabel(Model::Rife)` returns `"RIFE"`.
   - At `:894`, `errorText(m.event, "RIFE")` matches the previous default `label = "RIFE"` identically across all codes (`out_of_memory`, `no_cuda`, and generic worker errors).
   - At `:896`, the unexpected-event message evaluates to `"the RIFE worker sent an unexpected event while interpolating"`, identical to the previous literal.
   - For `Model::Gimm` and `Model::Bim`, both messages now name `"GIMM-VFI"` / `"BiM-VFI"`, consistent with `verifyReady` (`Rife.cpp:773,775`).

## Findings

No findings.
