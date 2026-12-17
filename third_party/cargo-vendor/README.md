# Vendored Rust crates + offline Cargo home

- `cargo-vendor/` = output of `cargo vendor --locked` (34 crates: crates.io plus git deps `effectcraft` rev `1fc85a0ab5a538a7b7cc44fce59fafd235237a05` and `craft-libs` rev `3b09a644a560ca526dfd0c7d8a1d107cdde26324`), generated 2026-12-17 on Dathomir with cargo 1.100.1 from `bridge/Cargo.toml` + `third_party/shiftloom-engines` (the lock files are those committed there).
- `../cargo-home/config.toml` replaces crates.io and both git sources with this directory (`directory = "cargo-vendor"`, resolved against `third_party/`).
- `SHIFTLOOM_CARGO_HOME` defaults to `third_party/cargo-home`; CMake runs cargo with `CARGO_HOME` set to it, `--offline --locked`. Cargo writes runtime files (`.package-cache`, `.global-cache`) there; they are gitignored.
- Needs a Rust toolchain (rustup; the engines crate requires Rust >= 1.95, edition 2024). Targets: `x86_64-unknown-linux-gnu`, `x86_64-pc-windows-msvc`.

Regenerate (only when `bridge/Cargo.lock` or `shiftloom-engines/Cargo.lock` change; needs network and GitHub access to the git deps):

    mkdir /tmp/stage && cp -r bridge/{Cargo.toml,Cargo.lock,src} /tmp/stage/ && mkdir /tmp/stage/engine \
      && cp -r third_party/shiftloom-engines/{Cargo.toml,Cargo.lock,src} /tmp/stage/engine/
    cd /tmp/stage && cargo vendor --locked ../vendor
    rm -rf third_party/cargo-vendor && mv /tmp/vendor third_party/cargo-vendor
