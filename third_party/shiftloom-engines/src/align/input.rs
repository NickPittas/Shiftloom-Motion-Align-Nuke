//! Measured observations and shot boundaries supplied by a host.
use std::collections::BTreeMap;
use std::ops::Range;

use crate::input::Placement;
use super::features::Sample;

/// Which input stream a measurement was taken from.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Stream {
    Target,
    Source,
}

impl Stream {
    /// The wire name used in requests and echoed in replies.
    pub fn wire(self) -> &'static str {
        match self {
            Self::Target => "target",
            Self::Source => "source",
        }
    }
}

/// One measurement request's identity: its order within the session, its stream and its true graph frame.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Key {
    pub seq: u64,
    pub stream: Stream,
    pub graph: i64,
}

/// One face the worker observed. Landmarks are format edge coordinates (uW, vH, zW) from the top left; scores
/// are the named blendshapes; the matrix is the row-major facial transformation. No visibility or person id is
/// inferred from any of it.
#[derive(Clone, Debug)]
pub struct FaceObservation {
    pub xyz: Vec<[f32; 3]>,
    pub scores: BTreeMap<String, f32>,
    pub matrix: [[f32; 4]; 4],
}

/// The result of one measurement: the format picture the worker saw (sRGB bytes, top row first) with one
/// support byte per pixel, and its observations. The caller consumes `rgb` and `valid` immediately; nothing
/// here keeps them.
#[derive(Clone, Debug)]
pub struct Measurement {
    pub key: Key,
    pub size: (u32, u32),
    pub rgb: Vec<u8>,
    pub valid: Vec<u8>,
    pub faces: Vec<FaceObservation>,
}

/// The addressable real Source table of the opt-in Follow Performance path (handoff §3.3): the first graph
/// frame of every distinct native sample, with its native ordinal. Held padding, transparent black and
/// repeated identities are excluded and counted; no synthetic expansion happens, so graph padding never
/// becomes a donor. One genuine donor stays one donor.
pub struct PerformanceCoverage {
    /// Donor graph frames, ascending: the first graph frame of each distinct native sample.
    pub frames: Vec<i64>,
    /// The native ordinal of each `frames` entry, ascending and nondecreasing.
    pub native: Vec<i64>,
    /// The media rate the real frames were read at, as (numerator, denominator): positive and invariant over
    /// the whole chain. Never the comp rate.
    pub rate: (i64, i64),
    /// Excluded graph frames, counted by kind: held repeats, transparent black and repeated identities.
    pub held: u32,
    pub absent: u32,
    pub repeats: u32,
}

/// One paired shot: the Target row range (every output slot, held and repeated included) and the paired
/// Source table range, in order. T9b restarts associations, normalization, rankings and timing at each cut,
/// and no donor, anchor, interpolation, extrapolation or hold crosses a shot.
#[derive(Clone, Debug, serde::Serialize, serde::Deserialize)]
pub struct Shot {
    pub target: Range<usize>,
    pub source: Range<usize>,
}

/// Everything T9b needs for the map: the addressable table, both streams' raw samples, the paired shots and
/// the frozen geometry. The samples are raw here; T9b selects and normalizes them per shot.
pub struct Inputs {
    /// The addressable real Source table: donor graph frames and native ordinals, ascending, plus the media
    /// rate and the excluded counts.
    pub coverage: PerformanceCoverage,
    /// The Target analysis frame: graph start, row count, rate and placement.
    pub target_start: i64,
    pub target_count: usize,
    pub target_fps: (i64, i64),
    pub target_placement: Placement,
    /// The Source pin's format.
    pub source_format: (u32, u32),
    /// Raw evidence, one row per Target output slot (held, absent and repeated slots are
    /// [`Sample::unavailable`]) and one per real Source table row.
    pub target_samples: Vec<Sample>,
    pub source_samples: Vec<Sample>,
    /// Per Target row: true when this row and the previous one are both real with adjacent native ordinals,
    /// so their graph ticks form a valid derivative pair. Row 0 is false; the rest stay invalidated here so
    /// T9b cannot compute statistics across them.
    pub target_adjacent: Vec<bool>,
    /// Per Source table entry: true when the proxy cut vote between the previous and this entry fired
    /// (`plane_sad > CUT_SUM`); entry 0 is always false. Filled whenever proxy work ran (Detect cuts on, or
    /// the sampling veto on) from the same votes, and consumed only by the fractional sampling refinement,
    /// which it can only narrow; it never changes the shots, the pairing or the Whole output.
    pub source_veto: Vec<bool>,
    /// The paired shots in order.
    pub shots: Vec<Shot>,
    /// Whether a Match mask was supplied and read at the Target's matching graph times.
    pub mask: bool,
}
