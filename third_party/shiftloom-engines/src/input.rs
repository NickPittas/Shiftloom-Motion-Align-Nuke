use std::ops::Range;
use std::sync::Arc;

use effectcraft_raster::Image;

use crate::Res;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum AlphaState {
    None,
    Straight,
    Premultiplied,
}

/// Logical format and data origin in current proxy pixels. The format starts at (0, 0).
/// Local texel (i, j) is at composition pixel (origin.0 + i, origin.1 + j).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Placement {
    pub format: (u32, u32),
    pub origin: (i64, i64),
}

impl Placement {
    pub fn at_origin(format: (u32, u32)) -> Self {
        Self { format, origin: (0, 0) }
    }
}

/// Linear stored pixels with their original association and placement.
pub struct PinFrame {
    pub image: Arc<Image>,
    pub alpha: AlphaState,
    pub placement: Placement,
}

/// The host owns the evaluated input and its revision. Ordinals are trim-relative.
pub trait FrameReader {
    fn len(&self) -> usize;
    fn is_empty(&self) -> bool { self.len() == 0 }
    fn trim(&self) -> Range<i64>;
    fn fps(&self) -> (i64, i64);
    fn stored_signature(&self) -> Res<u64>;
    fn stored_frame(&self, ordinal: usize) -> Res<PinFrame>;
}
