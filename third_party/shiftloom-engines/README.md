# shiftloom-engines (Rust crate, align + repair)

- Source copied 2026-12-17 from Kamino-3 `D:\ShiftloomBuild\deps\shiftloom-engines` (12 files, the exact tree the working AE build used).
- Needed by `cmake/SharedEngines.cmake` (`SHIFTLOOM_BUILD_FR_CORE` / `SHIFTLOOM_BUILD_ENGINE_PERF`, both the AE plug-ins and the Linux Nuke plug-in). CMake stages it with `bridge/` into `<build>/bridge` and runs `cargo build --offline --locked --release`.
- `SHIFTLOOM_ENGINES_DIR` defaults to this folder. Crates it depends on are in [cargo-vendor](../cargo-vendor/README.md).
