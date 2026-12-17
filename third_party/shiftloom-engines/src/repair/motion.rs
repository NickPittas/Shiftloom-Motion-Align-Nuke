//! Motion attribution of the kept copy of a repeated sequence (motion plan r5 §1B, §1C).
//!
//! For a chain of exact copies between anchor `L` and next distinct frame `B = R + 1`, the
//! surrounding motion says at which moment the one original picture was taken. [`Capture`] rides
//! the analysis stream: it keeps only the downscaled "small" pictures of the last three non-exact
//! frames (plus the ones an open group snapshotted), scores a group as soon as the frame after `B`
//! is known and reduces it at once to constant-size [`Evidence`]. No full-resolution picture is
//! retained and no flow outlives its group.

use std::sync::Arc;

use effectcraft_raster::Image;
use effectcraft_raster::flow::{Flow, block_flow_window};

use super::{Attribution, Review};
use crate::Res;
use crate::input::AlphaState;

const FLOW_TILE: u32 = 16;
const FLOW_WINDOW: u32 = 24;
const FLOW_RADIUS: i32 = 8;
/// Forward–backward agreement: `|d + back| <= max(MIN, SHARE · |d|)`.
const CONSISTENT_MIN: f64 = 1.0;
const CONSISTENT_SHARE: f64 = 0.1;
/// Below this total displacement (pixels of the small picture) a tile is static.
const STATIC_MOTION: f64 = 1.0;
/// Largest backwards component of a step along the total motion.
const REVERSAL_LIMIT: f64 = 0.5;
/// Perpendicular residual: `<= max(MIN, SHARE · |D|)`.
const RESIDUAL_MIN: f64 = 1.0;
const RESIDUAL_SHARE: f64 = 0.2;
/// Candidate spacing at or below this many epsilons cannot be told apart.
const SPACING_EPSILONS: f64 = 4.0;
/// Spacing-relative tie tolerance.
const MIDPOINT_SHARE: f64 = 1e-6;
/// A tile farther than this share of the spacing from its nearest candidate is weak evidence.
const WEAK_SHARE: f64 = 0.35;
const MIN_RELIABLE: u32 = 8;
const RELIABLE_DIVISOR: u32 = 20;
const MIN_MOVING: u32 = 4;
const MIN_MARGIN: u32 = 2;
/// The winner must lead by at least `voters / MARGIN_DIVISOR` (rounded up).
const MARGIN_DIVISOR: u32 = 5;
const CANCEL_TILES: usize = 256;

const CANCELLED: &str = "the frame repair analysis was cancelled";

/// What one non-exact transition `o − 1 → o` showed, built while both pictures were held.
#[derive(Clone, Copy, Debug)]
pub(super) struct TransitionEvidence {
    pub finite_prev: bool,
    pub finite_cur: bool,
    pub alpha_prev: AlphaState,
    pub alpha_cur: AlphaState,
    pub rgb_diff: bool,
}

impl TransitionEvidence {
    /// The transition into the anchor is usable entrance evidence.
    fn passes(&self) -> bool {
        self.finite_prev && self.finite_cur && self.alpha_prev == self.alpha_cur && self.rgb_diff
    }
}

/// One non-exact frame of the small ring; used only when its ordinal equals the wanted one.
struct Entry {
    ordinal: usize,
    small: Arc<Image>,
    transition: Option<TransitionEvidence>,
}

/// A group without left adjacency between its opening and its scoring.
struct Group {
    l: usize,
    entrance: bool,
    a2: Option<Arc<Image>>,
    a: Arc<Image>,
    h: Arc<Image>,
}

/// The vote of one motion model over one group's tiles.
#[derive(Clone, Copy, Debug)]
struct Summary {
    tiles: u32,
    reliable: u32,
    moving: u32,
    midpoint: u32,
    weak: u32,
    voters: u32,
    top_k: usize,
    top_votes: u32,
    #[allow(dead_code)] // part of the approved constant-size record; no decision rule reads it
    second_k: Option<usize>,
    second_votes: u32,
}

/// Both summaries of a scored group; the post-cut veto selects one.
struct Chain {
    /// The context frames the acceleration summary used.
    a2: Option<usize>,
    b2: Option<usize>,
    constant: Summary,
    accelerated: Summary,
}

/// The constant-size outcome of a non-adjacent group. `chain` is `None` when the entrance failed.
struct Evidence {
    l: usize,
    r: usize,
    chain: Option<Chain>,
}

#[derive(Default)]
pub(super) struct Capture {
    /// The last three non-exact frames, newest last.
    ring: [Option<Entry>; 3],
    open: Option<Group>,
    /// A closed group (with its `B` small) waiting for the frame after `B`.
    pending: Option<(Group, usize, Arc<Image>)>,
    /// In closing order, so ascending in `(l, r)`.
    done: Vec<Evidence>,
    /// The first `done` entry [`Capture::attribute`] has not passed.
    cursor: usize,
}

impl Capture {
    fn entry(&self, ordinal: usize) -> Option<&Entry> {
        self.ring.iter().flatten().find(|entry| entry.ordinal == ordinal)
    }

    /// The first exact copy of frame `l` was read. A group waiting on the frame after its `B = l`
    /// is now right-adjacent and needs no scoring. `left_adjacent` is a slot at `l − 1`.
    pub(super) fn open(&mut self, l: usize, left_adjacent: bool) {
        self.pending = None;
        self.open = None;
        if left_adjacent || l == 0 {
            return;
        }
        let (Some(a), Some(h)) = (self.entry(l - 1), self.entry(l)) else {
            return;
        };
        let a2 = l.checked_sub(2).and_then(|o| self.entry(o)).map(|entry| entry.small.clone());
        let entrance = h.transition.is_some_and(|t| t.passes());
        self.open = Some(Group { l, entrance, a2, a: a.small.clone(), h: h.small.clone() });
    }

    /// A non-exact frame: it is `B2` of a waiting group, or `B` of the open one, and enters the
    /// ring.
    pub(super) fn frame(
        &mut self,
        ordinal: usize,
        small: Arc<Image>,
        transition: Option<TransitionEvidence>,
        cancel: &dyn Fn() -> bool,
    ) -> Res<()> {
        if let Some((group, r, b)) = self.pending.take() {
            let evidence = score(group, r, &b, Some((ordinal, &small)), cancel)?;
            self.done.push(evidence);
        }
        if let Some(group) = self.open.take() {
            let r = ordinal - 1;
            if group.entrance {
                self.pending = Some((group, r, small.clone()));
            } else {
                self.done.push(Evidence { l: group.l, r, chain: None });
            }
        }
        self.ring.rotate_left(1);
        self.ring[2] = Some(Entry { ordinal, small, transition });
        Ok(())
    }

    /// End of the clip: a group still waiting is scored without `B2`.
    pub(super) fn finish(&mut self, cancel: &dyn Fn() -> bool) -> Res<()> {
        if let Some((group, r, b)) = self.pending.take() {
            let evidence = score(group, r, &b, None, cancel)?;
            self.done.push(evidence);
        }
        self.open = None;
        Ok(())
    }

    /// The kept copy of the admitted run with anchor `l` and last slot `r`, by the ordered
    /// fallback table (§1C). `shot_start` resolves the first frame of an ordinal's shot, for the
    /// post-cut veto of the context frames.
    pub(super) fn attribute(
        &mut self,
        l: usize,
        r: usize,
        adjacent: bool,
        shot_start: impl Fn(usize) -> usize,
    ) -> (usize, Attribution) {
        let keep_first = |review| (l, Attribution { confidence: 0.0, review: Some(review) });
        if adjacent {
            return keep_first(Review::AdjacentHold);
        }
        // Runs ask in ascending `(l, r)`, as the evidence closed: one cursor passes the evidence
        // of unadmitted groups and never rewinds.
        while self.done.get(self.cursor).is_some_and(|e| (e.l, e.r) < (l, r)) {
            self.cursor += 1;
        }
        let Some(evidence) = self.done.get(self.cursor).filter(|e| (e.l, e.r) == (l, r)) else {
            return keep_first(Review::Insufficient);
        };
        let Some(chain) = &evidence.chain else {
            return keep_first(Review::EntranceUnusable);
        };
        // A cut in `(a2, l − 1]` or `(r + 1, b2]` puts the context frame in another shot.
        let before = chain.a2.is_some_and(|a2| shot_start(l - 1) <= a2);
        let after = chain.b2.is_some_and(|b2| shot_start(b2) <= r + 1);
        let s = if before && after { &chain.accelerated } else { &chain.constant };

        if s.reliable < MIN_RELIABLE.max(s.tiles / RELIABLE_DIVISOR) {
            return keep_first(Review::Insufficient);
        }
        if s.moving < MIN_MOVING {
            return keep_first(Review::Stationary);
        }
        if s.voters == 0 {
            return keep_first(Review::Ambiguous);
        }
        let ambiguous = s.top_votes - s.second_votes < MIN_MARGIN.max(s.voters.div_ceil(MARGIN_DIVISOR))
            || 2 * u64::from(s.top_votes) <= u64::from(s.voters)
            || u64::from(s.midpoint) + u64::from(s.weak) > u64::from(s.voters);
        let confidence = s.top_votes as f32 / s.moving as f32;
        (l + s.top_k - 1, Attribution { confidence, review: ambiguous.then_some(Review::Ambiguous) })
    }
}

/// The flows of one group; dropped with it.
struct Flows {
    f1: Flow,
    f1b: Flow,
    f2: Flow,
    f2b: Flow,
    /// `(A→A2, A2→A)`.
    before: Option<(Flow, Flow)>,
    /// `(B→B2, B2→B)`.
    after: Option<(Flow, Flow)>,
}

fn score(
    group: Group,
    r: usize,
    b: &Image,
    b2: Option<(usize, &Image)>,
    cancel: &dyn Fn() -> bool,
) -> Res<Evidence> {
    let flow = |from: &Image, to: &Image| -> Res<Flow> {
        if cancel() {
            return Err(CANCELLED.into());
        }
        Ok(block_flow_window(from, to, FLOW_TILE, FLOW_WINDOW, FLOW_RADIUS))
    };
    let Group { l, a2, a, h, .. } = group;
    let flows = Flows {
        f1: flow(&a, &h)?,
        f1b: flow(&h, &a)?,
        f2: flow(&h, b)?,
        f2b: flow(b, &h)?,
        before: match &a2 {
            Some(a2) => Some((flow(&a, a2)?, flow(a2, &a)?)),
            None => None,
        },
        after: match b2 {
            Some((_, b2)) => Some((flow(b, b2)?, flow(b2, b)?)),
            None => None,
        },
    };
    // Candidates `k` in `1..=n` map to copy `l + k − 1`; `t = n + 1` is the span `A → B` in steps.
    let n = r - l + 1;
    let t = n + 1;
    let tiles = flows.f1.cols * flows.f1.rows;
    let mut votes: Vec<usize> = Vec::with_capacity(tiles);
    let constant = summarise(&flows, n, t, false, &mut votes, cancel)?;
    let accelerated = if flows.before.is_some() && flows.after.is_some() {
        summarise(&flows, n, t, true, &mut votes, cancel)?
    } else {
        constant
    };
    let chain = Chain { a2: a2.map(|_| l - 2), b2: b2.map(|(ordinal, _)| ordinal), constant, accelerated };
    Ok(Evidence { l, r, chain: Some(chain) })
}

fn summarise(
    flows: &Flows,
    n: usize,
    t: usize,
    accelerate: bool,
    votes: &mut Vec<usize>,
    cancel: &dyn Fn() -> bool,
) -> Res<Summary> {
    let (cols, rows) = (flows.f1.cols, flows.f1.rows);
    let tiles = (cols * rows) as u32;
    let (mut reliable, mut moving, mut midpoint, mut weak) = (0u32, 0u32, 0u32, 0u32);
    votes.clear();
    for index in 0..cols * rows {
        if index % CANCEL_TILES == 0 && cancel() {
            return Err(CANCELLED.into());
        }
        let tile = classify(flows, index % cols, index / cols, n, t, accelerate);
        if matches!(tile, Tile::Unreliable) {
            continue;
        }
        reliable += 1;
        if matches!(tile, Tile::Static) {
            continue;
        }
        moving += 1;
        match tile {
            Tile::Midpoint => midpoint += 1,
            Tile::Weak => weak += 1,
            Tile::Vote(k) => votes.push(k),
            Tile::Unreliable | Tile::Static => {}
        }
    }
    // Top two by count; ascending order makes the lower candidate win equal counts.
    votes.sort_unstable();
    let (mut top_k, mut top_votes, mut second_k, mut second_votes) = (1usize, 0u32, None, 0u32);
    for run in votes.chunk_by(|a, b| a == b) {
        let (k, count) = (run[0], run.len() as u32);
        if count > top_votes {
            if top_votes > 0 {
                (second_k, second_votes) = (Some(top_k), top_votes);
            }
            (top_k, top_votes) = (k, count);
        } else if count > second_votes {
            (second_k, second_votes) = (Some(k), count);
        }
    }
    Ok(Summary {
        tiles,
        reliable,
        moving,
        midpoint,
        weak,
        voters: votes.len() as u32,
        top_k,
        top_votes,
        second_k,
        second_votes,
    })
}

enum Tile {
    Unreliable,
    Static,
    /// Tied or indistinguishable candidates.
    Midpoint,
    Weak,
    Vote(usize),
}

/// Classify one tile of `F1`'s grid.
fn classify(flows: &Flows, c: usize, r: usize, n: usize, t: usize, accelerate: bool) -> Tile {
    let f1 = &flows.f1;
    let block = f64::from(f1.block);
    let (w, h) = (f64::from(f1.width), f64::from(f1.height));
    if (c + 1) as f64 * block > w || (r + 1) as f64 * block > h {
        return Tile::Unreliable;
    }
    let inside = |p: [f64; 2]| p[0] >= 0.0 && p[0] < w && p[1] >= 0.0 && p[1] < h;
    let x = [(c as f64 + 0.5) * block, (r as f64 + 0.5) * block];
    // The displacement of `forward` at `p`, if it lands inside and `back` agrees there.
    let step = |forward: &Flow, back: &Flow, p: [f64; 2]| -> Option<[f64; 2]> {
        let d = sample(forward, p);
        let q = add(p, d);
        if !inside(q) {
            return None;
        }
        let e = sample(back, q);
        let limit = CONSISTENT_MIN.max(CONSISTENT_SHARE * length(d));
        (length(add(d, e)) <= limit).then_some(d)
    };
    let Some(d1) = step(&flows.f1, &flows.f1b, x) else {
        return Tile::Unreliable;
    };
    let Some(d2) = step(&flows.f2, &flows.f2b, add(x, d1)) else {
        return Tile::Unreliable;
    };
    let total = add(d1, d2);
    let m = length(total);
    if !m.is_finite() {
        return Tile::Unreliable;
    }
    if m < STATIC_MOTION {
        return Tile::Static;
    }
    let u = [total[0] / m, total[1] / m];
    let dot = |d: [f64; 2]| d[0] * u[0] + d[1] * u[1];
    let residual_ok = |d: [f64; 2]| {
        length([d[0] - dot(d) * u[0], d[1] - dot(d) * u[1]]) <= RESIDUAL_MIN.max(RESIDUAL_SHARE * m)
    };
    if dot(d1) < -REVERSAL_LIMIT || dot(d2) < -REVERSAL_LIMIT || !residual_ok(d1) {
        return Tile::Unreliable;
    }
    let f = (dot(d1) / m).clamp(0.0, 1.0);

    // The speeds just before `A` and just after `B`, along the same direction.
    let speeds = if accelerate {
        let va = flows.before.as_ref().and_then(|(forward, back)| {
            let d = step(forward, back, x)?;
            (-dot(d) >= 0.0 && residual_ok(d)).then_some(-dot(d))
        });
        let vb = flows.after.as_ref().and_then(|(forward, back)| {
            let d = step(forward, back, add(x, total))?;
            (dot(d) >= 0.0 && residual_ok(d)).then_some(dot(d))
        });
        va.zip(vb).filter(|&(va, vb)| va != 0.0 || vb != 0.0)
    } else {
        None
    };
    // Where candidate `k` sits between `A` (0) and `B` (1); monotone non-decreasing in `k`.
    let steps = t as f64;
    let e = |k: usize| -> f64 {
        match speeds {
            None => k as f64 / steps,
            Some((va, vb)) => {
                let path = |k: f64| va * k + (vb - va) * ((k + 0.5) * (k + 0.5) - 0.25) / (2.0 * (steps + 1.0));
                path(k as f64) / path(steps)
            }
        }
    };
    // The first candidate in `1..=n` at or beyond `value` (`n + 1` when none is).
    let first_at_least = |value: f64| {
        let (mut low, mut high) = (1usize, n + 1);
        while low < high {
            let mid = low + (high - low) / 2;
            if e(mid) >= value {
                high = mid;
            } else {
                low = mid + 1;
            }
        }
        low
    };
    // Nearest candidate, the lower one on equality.
    let above = first_at_least(f);
    let k = if above == 1 {
        1
    } else {
        let below = first_at_least(e(above - 1));
        if above > n || (f - e(below)).abs() <= (f - e(above)).abs() { below } else { above }
    };
    let at = e(k);
    let distance = (f - at).abs();
    let mut spacing = f64::INFINITY;
    if k > 1 {
        spacing = spacing.min(at - e(k - 1));
    }
    if k < n {
        spacing = spacing.min(e(k + 1) - at);
    }
    if !spacing.is_finite() || spacing <= SPACING_EPSILONS * f64::EPSILON {
        return Tile::Midpoint;
    }
    let tied = |other: usize| (f - e(other)).abs() - distance <= MIDPOINT_SHARE * spacing;
    if (k > 1 && tied(k - 1)) || (k < n && tied(k + 1)) {
        return Tile::Midpoint;
    }
    if distance > WEAK_SHARE * spacing {
        return Tile::Weak;
    }
    Tile::Vote(k)
}

fn sample(flow: &Flow, p: [f64; 2]) -> [f64; 2] {
    let d = flow.at(p[0], p[1]);
    [f64::from(d[0]), f64::from(d[1])]
}

fn add(a: [f64; 2], b: [f64; 2]) -> [f64; 2] {
    [a[0] + b[0], a[1] + b[1]]
}

fn length(d: [f64; 2]) -> f64 {
    d[0].hypot(d[1])
}
