//! Follow Performance over measured faces and explicit source coverage.
pub mod features;
pub mod input;
pub mod timing;

#[derive(Debug)]
pub enum AlignError {
    Cancelled,
    /// The inputs cannot be analysed.
    Input(String),
    /// The program failed.
    Matcher(String),
}

impl std::fmt::Display for AlignError {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        match self {
            Self::Cancelled => f.write_str("Motion Align cancelled"),
            Self::Input(message) | Self::Matcher(message) => f.write_str(message),
        }
    }
}
