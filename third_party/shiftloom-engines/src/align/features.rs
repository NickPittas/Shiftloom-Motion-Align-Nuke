//! Motion Align (plan 6.88 R1 · T8b): independent subject and speech measurement for the
//! opt-in Follow Performance path.
//!
//! [`extract`] turns one [`Measurement`] of the current frame into a compact [`Sample`]:
//! candidate validity, eye-normalized oval patch grids, scalar geometry, expression and head
//! evidence, with per-cue support and explicit missing reasons. No full images and no
//! 478-point arrays persist per frame. [`select_subject`] runs once per already-split stream
//! shot and tracks the sole observed performer: no rank, no first/largest/nearest choice, no
//! automatic reacquisition of a lost actor. [`normalize`] centers and scales each stream's
//! scalars within its own shot only. [`score`] is a pure pair cost.
//!
//! Whole-picture matching is deliberately absent: it confuses replacement scenery. Identity is
//! never claimed here: single-person association is recorded as unverified, and no person id,
//! visibility score, background scoring or lip support from a head-only comparison is inferred.
//! This leaf is INCOMPLETE until the continuation (Time Remap R-T4) declares `mod features;`
//! in M and builds it; nothing here reads the graph, solves time or performs I/O.

use super::AlignError;
use super::input::{FaceObservation, Key, Measurement, Stream};

/// Matching emphasis for the published runs: whole-face evidence or speech emphasis.
/// Crate-visible for T9b's timing options.
#[derive(Clone, Copy, Debug, PartialEq, Eq, serde::Serialize, serde::Deserialize)]
pub enum Priority {
    Face,
    Lips,
}

impl Priority {
    /// Patch-grid weights in feature order (left eye, right eye, nose, mouth).
    fn patch_weights(self) -> [f32; 4] {
        match self {
            Self::Face => [0.20, 0.20, 0.20, 0.40],
            Self::Lips => [0.10, 0.10, 0.10, 0.70],
        }
    }

    /// Landmark-group weights in group order (lip geometry, lip change, expression, head).
    fn group_weights(self) -> [f32; 4] {
        match self {
            Self::Face => [0.30, 0.10, 0.25, 0.35],
            Self::Lips => [0.40, 0.20, 0.30, 0.10],
        }
    }
}

/// Fixed-size reason bits, shared by samples and pair costs.
pub const FLAG_MISSING: u16 = 1 << 0;
/// Two faces were observed: ambiguous even if one lies in a matte.
pub const FLAG_AMBIGUOUS: u16 = 1 << 1;
/// The sample is not associated with the shot's single subject.
pub const FLAG_UNASSOCIATED: u16 = 1 << 2;
/// The subject track broke on center movement or eye-distance ratio.
pub const FLAG_DISCONTINUITY: u16 = 1 << 3;
/// A supplied mask could not be used as specified.
pub const FLAG_UNSUPPORTED_MASK: u16 = 1 << 4;
/// Evidence lies outside the supported region.
pub const FLAG_OUTSIDE: u16 = 1 << 5;
/// A patch grid lacks detail (weighted population standard deviation below the floor).
pub const FLAG_LOW_DETAIL: u16 = 1 << 6;
/// A required cue is missing for this comparison.
pub const FLAG_MISSING_CUE: u16 = 1 << 7;

/// The oval contour indices from the linked timing.py, in order, closed by 109 -> 10.
const OVAL: [usize; 36] = [
    10, 338, 297, 332, 284, 251, 389, 356, 454, 323, 361, 288, 397, 365, 379, 378, 400, 377, 152,
    148, 176, 149, 150, 136, 172, 58, 132, 93, 234, 127, 162, 21, 54, 103, 67, 109,
];

/// Canonical layout: the 60 px eye separation and the canonical eye midpoint at (64, 52).
const EYE_CANON: f32 = 60.0;
const EYE_CENTER: [f32; 2] = [64.0, 52.0];
/// Minimum finite 2D eye span for an eligible candidate, in format pixels.
const EYE_MIN_2D: f32 = 8.0;
/// Track continuity: the eye-distance ratio must stay inside this band.
const RATIO_MIN: f32 = 0.5;
const RATIO_MAX: f32 = 2.0;
/// The 2-canonical-pixel oval inset.
const OVAL_INSET: f32 = 2.0;

/// The 9x9 patch grid.
const GRID: usize = 9;
const GRID_CELLS: usize = GRID * GRID;
/// The four grid centers in landmark terms and their canonical spacing: eyes and nose at 2,
/// mouth at 3 canonical pixels.
const GRID_SPACING: [f32; 4] = [2.0, 2.0, 2.0, 3.0];
/// The nine Source shifts (dx, dy) in canonical pixels, stored and iterated in the
/// deterministic tie order: cost, then squared offset, then dy, then dx ascending.
const SHIFTS: [(f32, f32); 9] = [
    (0.0, 0.0),
    (0.0, -2.0),
    (-2.0, 0.0),
    (2.0, 0.0),
    (0.0, 2.0),
    (-2.0, -2.0),
    (2.0, -2.0),
    (-2.0, 2.0),
    (2.0, 2.0),
];
/// Per-shift support and detail gates: the weight sum over 81 taps and both weighted
/// population standard deviations in RGB8 luma units.
const WEIGHT_MIN: f32 = 20.25;
const STD_MIN: f32 = 3.0;

/// Per-component normalization floors: lip geometry, lip change, expression, head.
const FLOOR_LIP_GEOM: [f32; 3] = [0.06, 0.05, 0.08];
const FLOOR_CHANGE: f32 = 0.04;
const FLOOR_EXPR: [f32; 2] = [0.10, 0.25];
const FLOOR_HEAD: [f32; 5] = [12.0, 8.0, 6.0, 0.05, 0.04];

/// Raw scalar evidence for one observed subject. Groups stay absent when their landmark
/// support is missing; nothing is filled with zero.
#[derive(Clone, Debug)]
pub struct Raw {
    /// Lip geometry: 3D 13-14, the mean paired gaps of 82-87 against 312-317 and the width
    /// 61-291, each divided by the 3D eye span 33-263.
    pub lip_geom: Option<[f32; 3]>,
    /// Expression: jawOpen and the mean of mouthSmileLeft and mouthSmileRight.
    pub expression: Option<[f32; 2]>,
    /// Head: yaw, pitch and roll in degrees, then the eye midpoint x/W and y/H.
    pub head: Option<[f32; 5]>,
    /// 2D 13-14 distance in format pixels: the input of the lip-change derivative.
    pub mouth2: Option<f32>,
}

/// The same groups after within-shot, per-stream normalization.
#[derive(Clone, Debug)]
pub struct Norm {
    pub lip_geom: Option<[f32; 3]>,
    pub change: Option<f32>,
    pub expression: Option<[f32; 2]>,
    pub head: Option<[f32; 5]>,
}

/// One 9x9 canonical patch grid: luma in RGB8 units and per-tap support.
#[derive(Clone, Debug)]
pub struct Patch {
    /// Luma per tap in 0..255 units; zero outside support.
    pub luma: Vec<f32>,
    /// True where the tap lies inside the inset oval and every bilinear tap is supported.
    pub support: Vec<bool>,
}

/// Compact per-frame evidence for one stream row. No full images or 478-point arrays persist.
#[derive(Clone, Debug)]
pub struct Sample {
    pub key: Key,
    /// Faces observed in this frame: 0 missing, 1 candidate, 2 ambiguous.
    pub candidates: u8,
    /// Fixed-size reason bits.
    pub flags: u16,
    /// A usable single-subject candidate: finite 2D eye span >= 8 px, nonzero 3D eye span and,
    /// with a mask, nonempty supported oval and local feature coverage.
    pub eligible: bool,
    // Diagnostic only. The matcher uses eligibility and the existing reason bits.
    rejection: Option<&'static str>,
    /// Eye midpoint 33/263 in format coordinates.
    pub center: Option<[f32; 2]>,
    /// 2D eye distance 33-263 in format pixels.
    pub eye: Option<f32>,
    /// 3D eye distance 33-263.
    pub eye3: Option<f32>,
    /// True when every mouth landmark tap is supported. A head-only comparison can never
    /// establish lip support.
    pub mouth_supported: bool,
    /// Raw scalar evidence; absent without a usable candidate or where support is missing.
    pub raw: Option<Raw>,
    /// Normalized scalar evidence, filled by [`normalize`] within the shot.
    pub norm: Option<Norm>,
    /// True once a native gap or synthetic slot has broken this row's incoming derivative.
    pub derivative_broken: bool,
    /// Patch grids. Target stores the four base grids in feature order (left eye, right eye,
    /// nose, mouth): 4 entries. Source stores four grids at each of the nine [`SHIFTS`]:
    /// 36 entries indexed feature * 9 + shift.
    pub grids: Vec<Patch>,
    /// Target-only mask weight per grid tap (4 * 81 values), bilinear at the Target tap
    /// positions; None without a mask. Never sampled in Source space.
    pub maskw: Option<Vec<f32>>,
}

/// The pure pair cost for one Target/Source row. Costs, offsets and support stay optional and
/// finite; missing evidence never costs zero.
#[derive(Clone, Debug)]
pub struct PairCost {
    /// Patch cost P; None when no grid is valid.
    pub patch: Option<f32>,
    /// Landmark cost L; None when no group is available.
    pub landmark: Option<f32>,
    /// Best signed (dx, dy) canonical-pixel offset per grid; None for an invalid grid.
    pub offsets: Option<[Option<[f32; 2]>; 4]>,
    /// Weight support fraction per grid (weight sum / 81); zero for an invalid grid.
    pub support: [f32; 4],
    /// Per-group validity and missing reasons.
    pub flags: u16,
}

impl Sample {
    /// A synthetic Target slot with no measurement: no feature cost, no derivative, and it can
    /// neither seed nor resume a track.
    pub fn unavailable(key: Key) -> Self {
        Self {
            key,
            candidates: 0,
            flags: FLAG_MISSING,
            eligible: false,
            rejection: Some("measurement unavailable"),
            center: None,
            eye: None,
            eye3: None,
            mouth_supported: false,
            raw: None,
            norm: None,
            derivative_broken: true,
            grids: Vec::new(),
            maskw: None,
        }
    }

    pub(super) fn rejection_reason(&self) -> &'static str {
        self.rejection.unwrap_or("reason unavailable")
    }

    /// Break this row's incoming derivative: a native gap or synthetic slot precedes it, so it
    /// contributes no lip-change derivative across the gap.
    pub fn break_derivative(&mut self) {
        self.derivative_broken = true;
    }
}

/// The independent similarity transform of one face, built only from its own landmarks:
/// canonical x along 33 -> 263 scaled to the 60 px eye separation, canonical y along its
/// clockwise image perpendicular, canonical eye midpoint at (64, 52).
struct FaceFrame {
    dx: f32,
    dy: f32,
    span2: f32,
    mid: [f32; 2],
    eye3: f32,
}

impl FaceFrame {
    /// The transform, or None when the 2D eye span is not finite and at least [`EYE_MIN_2D`] or
    /// the 3D eye span is not finite and nonzero.
    fn new(face: &FaceObservation) -> Option<Self> {
        let a = face.xyz[33];
        let b = face.xyz[263];
        let dx = b[0] - a[0];
        let dy = b[1] - a[1];
        let span2 = dx * dx + dy * dy;
        let span2d = span2.sqrt();
        if !span2.is_finite() || !span2d.is_finite() || span2d < EYE_MIN_2D {
            return None;
        }
        let d = [b[0] - a[0], b[1] - a[1], b[2] - a[2]];
        let eye3 = (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]).sqrt();
        if !eye3.is_finite() || eye3 <= 0.0 {
            return None;
        }
        Some(Self {
            dx,
            dy,
            span2,
            mid: [(a[0] + b[0]) * 0.5, (a[1] + b[1]) * 0.5],
            eye3,
        })
    }

    /// Canonical coordinates of a format point.
    fn to_canon(&self, p: [f32; 2]) -> [f32; 2] {
        let ox = p[0] - self.mid[0];
        let oy = p[1] - self.mid[1];
        let s = EYE_CANON / self.span2;
        [
            s * (self.dx * ox + self.dy * oy) + EYE_CENTER[0],
            s * (-self.dy * ox + self.dx * oy) + EYE_CENTER[1],
        ]
    }

    /// Format coordinates of a canonical point: the inverse is [[dx, -dy], [dy, dx]] / 60.
    fn to_format(&self, c: [f32; 2]) -> [f32; 2] {
        let ox = c[0] - EYE_CENTER[0];
        let oy = c[1] - EYE_CENTER[1];
        let s = 1.0 / EYE_CANON;
        [self.mid[0] + s * (self.dx * ox - self.dy * oy), self.mid[1] + s * (self.dy * ox + self.dx * oy)]
    }

    /// The inset oval polygon in canonical coordinates: the 36 ordered contour points moved
    /// [`OVAL_INSET`] canonical pixels toward the contour centroid.
    fn oval(&self, face: &FaceObservation) -> Vec<[f32; 2]> {
        let points: Vec<[f32; 2]> =
            OVAL.iter().map(|&i| self.to_canon([face.xyz[i][0], face.xyz[i][1]])).collect();
        let centroid: [f32; 2] = points.iter().fold([0.0; 2], |acc, p| [acc[0] + p[0], acc[1] + p[1]]);
        let n = points.len() as f32;
        let centroid = [centroid[0] / n, centroid[1] / n];
        let mean_radius: f32 =
            points.iter().map(|p| dist2(*p, centroid)).sum::<f32>() / n;
        let factor = (1.0 - OVAL_INSET / mean_radius).max(0.0);
        points
            .iter()
            .map(|p| [centroid[0] + (p[0] - centroid[0]) * factor, centroid[1] + (p[1] - centroid[1]) * factor])
            .collect()
    }
}

fn dist3(a: [f32; 3], b: [f32; 3]) -> f32 {
    let dx = b[0] - a[0];
    let dy = b[1] - a[1];
    let dz = b[2] - a[2];
    (dx * dx + dy * dy + dz * dz).sqrt()
}

fn dist2(a: [f32; 2], b: [f32; 2]) -> f32 {
    let dx = b[0] - a[0];
    let dy = b[1] - a[1];
    (dx * dx + dy * dy).sqrt()
}

/// Ray-casting point-in-polygon test.
fn inside(point: [f32; 2], poly: &[[f32; 2]]) -> bool {
    let mut result = false;
    let n = poly.len();
    for i in 0..n {
        let [x1, y1] = poly[i];
        let [x2, y2] = poly[(i + 1) % n];
        if (y1 > point[1]) != (y2 > point[1]) {
            let x_at = x1 + (point[1] - y1) * (x2 - x1) / (y2 - y1);
            if point[0] < x_at {
                result = !result;
            }
        }
    }
    result
}

/// Bilinear sample of the luma plane at a format position, requiring every tap in bounds and
/// supported. Array centers are at integer + 0.5, hence the 0.5 shift.
fn sample_luma(luma: &[f32], valid: &[u8], w: usize, h: usize, x: f32, y: f32) -> Option<f32> {
    let x = x - 0.5;
    let y = y - 0.5;
    let (x0, y0) = (x.floor(), y.floor());
    let (fx, fy) = (x - x0, y - y0);
    let (xi, yi) = (x0 as i64, y0 as i64);
    let mut acc = 0.0;
    for (dx, wx) in [(0i64, 1.0 - fx), (1i64, fx)] {
        for (dy, wy) in [(0i64, 1.0 - fy), (1i64, fy)] {
            let px = xi + dx;
            let py = yi + dy;
            if px < 0 || px >= w as i64 || py < 0 || py >= h as i64 {
                return None;
            }
            let idx = py as usize * w + px as usize;
            if valid[idx] == 0 {
                return None;
            }
            acc += wx * wy * luma[idx];
        }
    }
    Some(acc)
}

/// Bilinear sample of the Target mask at a format position. Out-of-range taps contribute zero;
/// nonfinite weights contribute zero. Weights are already clamped to [0, 1] upstream.
fn sample_mask(mask: &[f32], w: usize, h: usize, x: f32, y: f32) -> f32 {
    let x = x - 0.5;
    let y = y - 0.5;
    let (x0, y0) = (x.floor(), y.floor());
    let (fx, fy) = (x - x0, y - y0);
    let (xi, yi) = (x0 as i64, y0 as i64);
    let mut acc = 0.0;
    for (dx, wx) in [(0i64, 1.0 - fx), (1i64, fx)] {
        for (dy, wy) in [(0i64, 1.0 - fy), (1i64, fy)] {
            let px = xi + dx;
            let py = yi + dy;
            if px >= 0 && px < w as i64 && py >= 0 && py < h as i64 {
                let v = mask[py as usize * w + px as usize];
                if v.is_finite() {
                    acc += wx * wy * v;
                }
            }
        }
    }
    acc
}

/// Linear-interpolated quantile at `p * (n - 1)` over sorted observations.
fn quantile(sorted: &[f32], p: f32) -> f32 {
    let n = sorted.len();
    if n == 0 {
        return 0.0;
    }
    if n == 1 {
        return sorted[0];
    }
    let h = p * (n as f32 - 1.0);
    let lo = h.floor() as usize;
    let hi = (lo + 1).min(n - 1);
    sorted[lo] + (h - lo as f32) * (sorted[hi] - sorted[lo])
}

/// The four grid centers in canonical coordinates: midpoints of (33, 133), (362, 263), point 1
/// and (13, 14), in feature order (left eye, right eye, nose, mouth).
fn grid_centers(frame: &FaceFrame, face: &FaceObservation) -> Vec<[f32; 2]> {
    let mid = |a: usize, b: usize| {
        let pa = frame.to_canon([face.xyz[a][0], face.xyz[a][1]]);
        let pb = frame.to_canon([face.xyz[b][0], face.xyz[b][1]]);
        [(pa[0] + pb[0]) * 0.5, (pa[1] + pb[1]) * 0.5]
    };
    vec![mid(33, 133), mid(362, 263), frame.to_canon([face.xyz[1][0], face.xyz[1][1]]), mid(13, 14)]
}

/// One 9x9 grid centered at `center` with canonical `spacing`: luma with per-tap oval and
/// bilinear support.
fn sample_grid(
    frame: &FaceFrame,
    oval: &[[f32; 2]],
    luma: &[f32],
    valid: &[u8],
    w: usize,
    h: usize,
    center: [f32; 2],
    spacing: f32,
) -> Patch {
    let mut luma_out = vec![0.0f32; GRID_CELLS];
    let mut support = vec![false; GRID_CELLS];
    for row in 0..GRID {
        for col in 0..GRID {
            let canon = [
                center[0] + (col as f32 - 4.0) * spacing,
                center[1] + (row as f32 - 4.0) * spacing,
            ];
            if !inside(canon, oval) {
                continue;
            }
            let format = frame.to_format(canon);
            if let Some(v) = sample_luma(luma, valid, w, h, format[0], format[1]) {
                let at = row * GRID + col;
                luma_out[at] = v;
                support[at] = true;
            }
        }
    }
    Patch { luma: luma_out, support }
}

/// Extract compact per-frame evidence from one measurement. Only the current frame's
/// information is consumed. The optional mask is Target-space only and is never sampled in
/// Source space; a mask whose length does not match the frame is an explicit input error.
pub fn extract(m: &Measurement, mask: Option<&[f32]>) -> Result<Sample, AlignError> {
    let (w, h) = (m.size.0 as usize, m.size.1 as usize);
    if w == 0 || h == 0 {
        return Err(AlignError::Input("the face measurement has no pixels".into()));
    }
    if m.rgb.len() != w * h * 3 || m.valid.len() != w * h {
        return Err(AlignError::Input("the face measurement is internally inconsistent".into()));
    }
    let mask = match mask {
        Some(mask) if m.key.stream == Stream::Target => {
            if mask.len() != w * h {
                return Err(AlignError::Input("the match mask does not match the frame".into()));
            }
            Some(mask)
        }
        // A Source measurement never samples the Target mask.
        _ => None,
    };

    let mut sample = Sample {
        key: m.key,
        candidates: u8::try_from(m.faces.len()).unwrap_or(2),
        flags: 0,
        eligible: false,
        rejection: None,
        center: None,
        eye: None,
        eye3: None,
        mouth_supported: false,
        raw: None,
        norm: None,
        derivative_broken: false,
        grids: Vec::new(),
        maskw: None,
    };

    match m.faces.len() {
        0 => {
            sample.flags |= FLAG_MISSING;
            sample.rejection = Some("no face detected");
            return Ok(sample);
        }
        1 => {}
        // Two faces are ambiguous even if one lies in a matte; there is no first/largest/
        // nearest choice.
        _ => {
            sample.flags |= FLAG_AMBIGUOUS;
            sample.rejection = Some("multiple faces detected");
            return Ok(sample);
        }
    }

    let face = &m.faces[0];
    if face.xyz.len() != 478 {
        return Err(AlignError::Input("the face observation has the wrong landmark count".into()));
    }
    // The independent similarity transform: finite 2D eye span >= 8 px and nonzero 3D span.
    let frame = match FaceFrame::new(face) {
        Some(frame) => frame,
        None => {
            sample.rejection = Some("insufficient face geometry");
            return Ok(sample);
        }
    };

    // Luma in RGB8 units.
    let mut luma = vec![0.0f32; w * h];
    for i in 0..w * h {
        luma[i] = 0.2126 * m.rgb[i * 3] as f32
            + 0.7152 * m.rgb[i * 3 + 1] as f32
            + 0.0722 * m.rgb[i * 3 + 2] as f32;
    }

    let oval = frame.oval(face);
    let centers = grid_centers(&frame, face);
    let is_target = m.key.stream == Stream::Target;

    // Patch grids: Target keeps the four base grids; Source keeps each of the nine shifts.
    let mut grids = Vec::with_capacity(if is_target { 4 } else { 36 });
    for g in 0..4 {
        if is_target {
            grids.push(sample_grid(&frame, &oval, &luma, &m.valid, w, h, centers[g], GRID_SPACING[g]));
        } else {
            for &(sx, sy) in &SHIFTS {
                grids.push(sample_grid(
                    &frame,
                    &oval,
                    &luma,
                    &m.valid,
                    w,
                    h,
                    [centers[g][0] + sx, centers[g][1] + sy],
                    GRID_SPACING[g],
                ));
            }
        }
    }
    sample.grids = grids;

    // Target-only mask weight per grid tap, bilinear at the Target tap positions.
    if let Some(mask) = mask {
        let mut weights = vec![0.0f32; 4 * GRID_CELLS];
        for g in 0..4 {
            for row in 0..GRID {
                for col in 0..GRID {
                    let canon = [
                        centers[g][0] + (col as f32 - 4.0) * GRID_SPACING[g],
                        centers[g][1] + (row as f32 - 4.0) * GRID_SPACING[g],
                    ];
                    let format = frame.to_format(canon);
                    weights[g * GRID_CELLS + row * GRID + col] = sample_mask(mask, w, h, format[0], format[1]);
                }
            }
        }
        sample.maskw = Some(weights);
    }

    // Landmark support: every bilinear tap in bounds and supported at the landmark position.
    let landmark_supported = |idx: usize| {
        sample_luma(&luma, &m.valid, w, h, face.xyz[idx][0], face.xyz[idx][1]).is_some()
    };
    const MOUTH_POINTS: [usize; 16] =
        [13, 14, 61, 291, 82, 83, 84, 85, 86, 87, 312, 313, 314, 315, 316, 317];
    sample.mouth_supported = MOUTH_POINTS.iter().all(|&i| landmark_supported(i));
    let eyes_nose_supported = [33usize, 133, 362, 263, 1].iter().all(|&i| landmark_supported(i));

    let a = [face.xyz[33][0], face.xyz[33][1]];
    let b = [face.xyz[263][0], face.xyz[263][1]];
    let center = [(a[0] + b[0]) * 0.5, (a[1] + b[1]) * 0.5];
    sample.center = Some(center);
    sample.eye = Some(dist2(a, b));
    sample.eye3 = Some(frame.eye3);
    if center[0] < 0.0 || center[0] >= w as f32 || center[1] < 0.0 || center[1] >= h as f32 {
        sample.flags |= FLAG_OUTSIDE;
    }

    // With a mask require nonempty supported Target oval and local feature coverage.
    let mut oval_supported = true;
    if mask.is_some() {
        let mut coverage = 0.0;
        if let Some(weights) = &sample.maskw {
            for g in 0..4 {
                for i in 0..GRID_CELLS {
                    if sample.grids[g].support[i] {
                        coverage += weights[g * GRID_CELLS + i];
                    }
                }
            }
        }
        oval_supported = coverage > 0.0;
    }
    sample.eligible = oval_supported;
    if !oval_supported {
        sample.rejection = Some("zero Target Match mask support");
    }

    // Lip geometry: mouth support, and with a mask positive mask weight at the mouth
    // landmarks. Unsupported or occluded measurements remain absent, never zero.
    let mut lip_geom = None;
    if sample.mouth_supported {
        let mask_ok = match mask {
            Some(mask) => {
                let at13 = sample_mask(mask, w, h, face.xyz[13][0], face.xyz[13][1]);
                let at14 = sample_mask(mask, w, h, face.xyz[14][0], face.xyz[14][1]);
                at13 + at14 > 0.0
            }
            None => true,
        };
        if mask_ok {
            // The mean paired gaps of 82-87 against 312-317.
            let paired: f32 = (0..6).map(|k| dist3(face.xyz[82 + k], face.xyz[312 + k])).sum::<f32>() / 6.0;
            lip_geom = Some([
                dist3(face.xyz[13], face.xyz[14]) / frame.eye3,
                paired / frame.eye3,
                dist3(face.xyz[61], face.xyz[291]) / frame.eye3,
            ]);
        }
    }

    let expression = match (
        face.scores.get("jawOpen"),
        face.scores.get("mouthSmileLeft"),
        face.scores.get("mouthSmileRight"),
    ) {
        (Some(jaw), Some(left), Some(right)) => Some([*jaw, (*left + *right) * 0.5]),
        _ => None,
    };

    // Head: yaw, pitch and roll in degrees from the facial transformation matrix, then the eye
    // midpoint x/W and y/H. Requires eye/nose support.
    let head = if eyes_nose_supported {
        let m = face.matrix;
        let to_deg = |r: f32| r * 180.0 / std::f32::consts::PI;
        let yaw = to_deg((-m[2][0]).clamp(-1.0, 1.0).asin());
        let pitch = to_deg(m[2][1].atan2(m[2][2]));
        let roll = to_deg(m[1][0].atan2(m[0][0]));
        Some([
            yaw,
            pitch,
            roll,
            center[0] / w as f32,
            center[1] / h as f32,
        ])
    } else {
        None
    };

    let mouth2 = if sample.mouth_supported {
        let d = dist2([face.xyz[13][0], face.xyz[13][1]], [face.xyz[14][0], face.xyz[14][1]]);
        d.is_finite().then_some(d)
    } else {
        None
    };

    sample.raw = Some(Raw { lip_geom, expression, head, mouth2 });
    Ok(sample)
}

/// Track the sole observed performer over one already-split shot of one stream. A disconnected
/// mask permits the sole observed performer; a white mask discriminates nobody and the mask
/// rule in [`extract`] applies. There is no rank, no first/largest/nearest choice and no
/// automatic reacquisition: the track seeds at the first eligible singleton only if no earlier
/// ambiguity, and once it loses support, disappears or becomes ambiguous it stays broken for
/// the whole shot. Single-person identity is recorded as unverified.
pub fn select_subject(samples: &mut [Sample], native: &[i64]) {
    // A missing native ordinal interrupts derivatives before anything else runs.
    for i in 1..samples.len() {
        let adjacent = match (native.get(i), native.get(i - 1)) {
            (Some(a), Some(b)) => a > b && a - b == 1,
            _ => false,
        };
        if !adjacent {
            samples[i].break_derivative();
        }
    }

    let mut tracked = false;
    let mut broken = false;
    let mut ambiguous_seen = false;
    let mut last_center = [0.0f32; 2];
    let mut last_eye = 0.0f32;

    for sample in samples.iter_mut() {
        match sample.candidates {
            0 => {
                // The subject disappeared: the established track breaks.
                if tracked {
                    tracked = false;
                    broken = true;
                }
            }
            1 => {
                if !sample.eligible {
                    // Observed but unusable: the track loses support.
                    if tracked {
                        tracked = false;
                        broken = true;
                    }
                    continue;
                }
                if broken {
                    // Never automatically associate later detections in that shot.
                    sample.flags |= FLAG_UNASSOCIATED;
                    sample.rejection = Some("unassociated after track loss");
                } else if tracked {
                    let movement = dist2(sample.center.unwrap_or([0.0; 2]), last_center);
                    let ratio = sample.eye.unwrap_or(0.0) / last_eye;
                    if movement > last_eye || !ratio.is_finite() || ratio < RATIO_MIN || ratio > RATIO_MAX {
                        sample.flags |= FLAG_DISCONTINUITY | FLAG_UNASSOCIATED;
                        sample.rejection = Some("unassociated at track discontinuity");
                        tracked = false;
                        broken = true;
                    } else {
                        last_center = sample.center.unwrap_or([0.0; 2]);
                        last_eye = sample.eye.unwrap_or(0.0);
                    }
                } else if ambiguous_seen {
                    // An earlier ambiguity blocks the seed for the whole shot.
                    sample.flags |= FLAG_UNASSOCIATED;
                    sample.rejection = Some("unassociated because multiple faces preceded the first usable singleton");
                } else {
                    // The first eligible singleton seeds the track.
                    tracked = true;
                    last_center = sample.center.unwrap_or([0.0; 2]);
                    last_eye = sample.eye.unwrap_or(0.0);
                }
            }
            _ => {
                // Ambiguous even if one face lies in a matte.
                sample.flags |= FLAG_AMBIGUOUS;
                if tracked {
                    tracked = false;
                    broken = true;
                }
                ambiguous_seen = true;
            }
        }
    }
}

/// Normalize one stream's shot slice: per-stream median and quantiles within the shot only,
/// never across cuts, plus the lip-change derivative between adjacent valid native samples.
pub fn normalize(samples: &mut [Sample], native: &[i64], fps: (i64, i64)) {
    let rate = if fps.1 != 0 { fps.0 as f32 / fps.1 as f32 } else { 0.0 };

    // Signed successive difference of 2D 13-14 / 3D eye span, times stream fps / 25, only
    // between adjacent valid native samples.
    let mut change: Vec<Option<f32>> = vec![None; samples.len()];
    for i in 1..samples.len() {
        let adjacent = match (native.get(i), native.get(i - 1)) {
            (Some(a), Some(b)) => a > b && a - b == 1,
            _ => false,
        };
        if !adjacent || samples[i].derivative_broken {
            continue;
        }
        let prev = samples[i - 1].raw.as_ref();
        let cur = samples[i].raw.as_ref();
        let (Some(m0), Some(e0)) = (prev.and_then(|r| r.mouth2), samples[i - 1].eye3) else {
            continue;
        };
        let (Some(m1), Some(e1)) = (cur.and_then(|r| r.mouth2), samples[i].eye3) else {
            continue;
        };
        if e0 <= 0.0 || e1 <= 0.0 || !m0.is_finite() || !m1.is_finite() || !e0.is_finite() || !e1.is_finite() {
            continue;
        }
        let v = (m1 / e1 - m0 / e0) * rate / 25.0;
        if v.is_finite() {
            change[i] = Some(v);
        }
    }

    // Component columns: lip geometry (3), change (1), expression (2), head (5). Only valid
    // (finite) observations enter a column; missing values stay absent.
    let mut columns: Vec<Vec<f32>> = (0..11).map(|_| Vec::new()).collect();
    for (i, sample) in samples.iter().enumerate() {
        let Some(raw) = &sample.raw else { continue };
        if let Some(v) = &raw.lip_geom {
            columns[0].push(v[0]);
            columns[1].push(v[1]);
            columns[2].push(v[2]);
        }
        if let Some(v) = change[i] {
            columns[3].push(v);
        }
        if let Some(v) = &raw.expression {
            columns[4].push(v[0]);
            columns[5].push(v[1]);
        }
        if let Some(v) = &raw.head {
            columns[6].push(v[0]);
            columns[7].push(v[1]);
            columns[8].push(v[2]);
            columns[9].push(v[3]);
            columns[10].push(v[4]);
        }
    }

    // Per-component median and robust scale: divide by max(P95 - P05, floor). Columns without
    // valid observations produce no normalized values.
    let floors: [f32; 11] = [
        FLOOR_LIP_GEOM[0],
        FLOOR_LIP_GEOM[1],
        FLOOR_LIP_GEOM[2],
        FLOOR_CHANGE,
        FLOOR_EXPR[0],
        FLOOR_EXPR[1],
        FLOOR_HEAD[0],
        FLOOR_HEAD[1],
        FLOOR_HEAD[2],
        FLOOR_HEAD[3],
        FLOOR_HEAD[4],
    ];
    let mut stats: Vec<Option<(f32, f32)>> = vec![None; 11];
    for (c, column) in columns.iter().enumerate() {
        if column.is_empty() {
            continue;
        }
        let mut sorted: Vec<f32> = column.iter().copied().filter(|v| v.is_finite()).collect();
        if sorted.is_empty() {
            continue;
        }
        sorted.sort_by(|a, b| a.partial_cmp(b).unwrap_or(std::cmp::Ordering::Equal));
        let median = quantile(&sorted, 0.5);
        let p95 = quantile(&sorted, 0.95);
        let p05 = quantile(&sorted, 0.05);
        let scale = (p95 - p05).max(floors[c]);
        if scale.is_finite() && scale > 0.0 {
            stats[c] = Some((median, scale));
        }
    }
    let nz = |v: f32, c: usize| -> Option<f32> {
        stats[c].map(|(median, scale)| (v - median) / scale).filter(|v| v.is_finite())
    };

    for (i, sample) in samples.iter_mut().enumerate() {
        let Some(raw) = &sample.raw else {
            sample.norm = None;
            continue;
        };
        // A component without statistics stays absent, never zero: a group normalizes only
        // when every one of its components does.
        let mut norm = Norm { lip_geom: None, change: None, expression: None, head: None };
        if let Some(v) = &raw.lip_geom {
            if let (Some(a), Some(b), Some(c)) = (nz(v[0], 0), nz(v[1], 1), nz(v[2], 2)) {
                norm.lip_geom = Some([a, b, c]);
            }
        }
        if let Some(v) = change[i] {
            norm.change = nz(v, 3);
        }
        if let Some(v) = &raw.expression {
            if let (Some(a), Some(b)) = (nz(v[0], 4), nz(v[1], 5)) {
                norm.expression = Some([a, b]);
            }
        }
        if let Some(v) = &raw.head {
            if let (Some(a), Some(b), Some(c), Some(d), Some(e)) =
                (nz(v[0], 6), nz(v[1], 7), nz(v[2], 8), nz(v[3], 9), nz(v[4], 10))
            {
                norm.head = Some([a, b, c, d, e]);
            }
        }
        sample.norm = Some(norm);
    }
}

/// Mean of the per-component clamped absolute differences: `min(1, |a - b|)` averaged over
/// the available components of one group.
fn group_diff(a: &[f32], b: &[f32]) -> f32 {
    a.iter()
        .zip(b)
        .map(|(x, y)| (x - y).abs().min(1.0))
        .sum::<f32>()
        / a.len() as f32
}

/// The pure pair cost for one Target/Source row within its paired shot. Patch cost compares
/// independently centered grids over the nine Source shifts, weighted by the two valid oval
/// supports times the Target mask value at the Target tap (1 without a mask). Landmark cost
/// compares normalized groups with the priority weights, renormalized over available groups.
/// Missing evidence never costs zero: it stays an explicit missing cue.
pub fn score(t: &Sample, s: &Sample, priority: Priority) -> PairCost {
    let mut flags = t.flags | s.flags;
    if !t.eligible || !s.eligible {
        flags |= FLAG_MISSING;
        return PairCost { patch: None, landmark: None, offsets: None, support: [0.0; 4], flags };
    }

    // P: per grid, the lowest-cost shift in the deterministic tie order (cost, then squared
    // offset, then dy, then dx ascending), so the first strictly-lower cost wins.
    let pw = priority.patch_weights();
    let mut costs = [0.0f32; 4];
    let mut valid = [false; 4];
    let mut offsets: [Option<[f32; 2]>; 4] = [None; 4];
    let mut support = [0.0f32; 4];
    let mut low_detail = false;
    for g in 0..4 {
        let Some(tg) = t.grids.get(g) else { continue };
        let mut best: Option<(f32, f32, usize)> = None; // (cost, weight sum, shift index)
        for (si, _shift) in SHIFTS.iter().enumerate() {
            let Some(sg) = s.grids.get(g * SHIFTS.len() + si) else { continue };
            let mut w = 0.0;
            let mut tw = 0.0;
            let mut sw = 0.0;
            for i in 0..GRID_CELLS {
                let wi = if tg.support[i] && sg.support[i] {
                    t.maskw.as_ref().map_or(1.0, |v| v[g * GRID_CELLS + i])
                } else {
                    0.0
                };
                if wi > 0.0 {
                    w += wi;
                    tw += wi * tg.luma[i];
                    sw += wi * sg.luma[i];
                }
            }
            if w < WEIGHT_MIN {
                continue;
            }
            let mt = tw / w;
            let ms = sw / w;
            let mut vt = 0.0;
            let mut vs = 0.0;
            let mut cov = 0.0;
            for i in 0..GRID_CELLS {
                let wi = if tg.support[i] && sg.support[i] {
                    t.maskw.as_ref().map_or(1.0, |v| v[g * GRID_CELLS + i])
                } else {
                    0.0
                };
                if wi > 0.0 {
                    let dt = tg.luma[i] - mt;
                    let ds = sg.luma[i] - ms;
                    vt += wi * dt * dt;
                    vs += wi * ds * ds;
                    cov += wi * dt * ds;
                }
            }
            let std_t = (vt / w).sqrt();
            let std_s = (vs / w).sqrt();
            if !std_t.is_finite() || !std_s.is_finite() || std_t < STD_MIN || std_s < STD_MIN {
                // Weighted detail below the floor: this shift is not evidence, and the grid
                // records the low-detail reason.
                low_detail = true;
                continue;
            }
            let ncc = cov / (vt.sqrt() * vs.sqrt());
            let cost = (1.0 - ncc.clamp(-1.0, 1.0)) * 0.5;
            if !cost.is_finite() {
                continue;
            }
            if best.map_or(true, |(c0, _, _)| cost < c0) {
                best = Some((cost, w, si));
            }
        }
        if let Some((cost, w, si)) = best {
            valid[g] = true;
            costs[g] = cost;
            support[g] = w / GRID_CELLS as f32;
            offsets[g] = Some([SHIFTS[si].0, SHIFTS[si].1]);
        }
    }
    if low_detail {
        flags |= FLAG_LOW_DETAIL;
    }
    let mut p_sum = 0.0;
    let mut p_w = 0.0;
    for g in 0..4 {
        if valid[g] {
            p_sum += pw[g] * costs[g];
            p_w += pw[g];
        }
    }
    let patch = if p_w > 0.0 && (p_sum / p_w).is_finite() { Some(p_sum / p_w) } else { None };
    if patch.is_none() {
        // An unsupported mouth never borrows eye support; an empty grid set gives no P.
        flags |= FLAG_MISSING_CUE;
    }

    // L: normalized groups, compared by min(1, |difference|) per component. No value when
    // either side is missing; no centering or scaling across cuts.
    let (tn, sn) = match (&t.norm, &s.norm) {
        (Some(a), Some(b)) => (a, b),
        _ => {
            flags |= FLAG_MISSING_CUE;
            return PairCost { patch, landmark: None, offsets: Some(offsets), support, flags };
        }
    };
    let gw = priority.group_weights();
    // In Lips mode an unsupported mouth explicitly marks missing speech evidence: a head-only
    // comparison cannot establish lip support.
    let speech_missing = priority == Priority::Lips && !(t.mouth_supported && s.mouth_supported);
    if speech_missing {
        flags |= FLAG_MISSING_CUE;
    }
    let mut acc = [0.0f32; 4];
    let mut avail = [false; 4];
    if !speech_missing {
        if let (Some(a), Some(b)) = (tn.lip_geom, sn.lip_geom) {
            avail[0] = true;
            acc[0] = group_diff(&a, &b);
        }
        if let (Some(a), Some(b)) = (tn.change, sn.change) {
            avail[1] = true;
            acc[1] = (a - b).abs().min(1.0);
        }
        if let (Some(a), Some(b)) = (tn.expression, sn.expression) {
            avail[2] = true;
            acc[2] = group_diff(&a, &b);
        }
    }
    if let (Some(a), Some(b)) = (tn.head, sn.head) {
        avail[3] = true;
        acc[3] = group_diff(&a, &b);
    }
    let mut l_sum = 0.0;
    let mut l_w = 0.0;
    for g in 0..4 {
        if avail[g] {
            l_sum += gw[g] * acc[g];
            l_w += gw[g];
        }
    }
    let landmark = if l_w > 0.0 && (l_sum / l_w).is_finite() { Some(l_sum / l_w) } else { None };
    if landmark.is_none() {
        flags |= FLAG_MISSING_CUE;
    }

    PairCost { patch, landmark, offsets: Some(offsets), support, flags }
}
