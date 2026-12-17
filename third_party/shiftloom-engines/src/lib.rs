//! Shared picture processing. Hosts own graph evaluation, session lifetimes and publication.
pub mod align;
pub mod input;
pub mod repair;

pub type Res<T> = Result<T, String>;
