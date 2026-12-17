//! Motion Align (plan 6.88 R1 · T9b): the whole-Source timing of the opt-in Follow Performance path.
//!
//! [`solve`] turns T9a's raw samples and paired shots into exactly one bounded [`Decision`] per Target row:
//! a monotone donor map with hard pins and explicit uncertainty. Per shot it selects and normalizes the active
//! slices through T8b, scores every active Target × real Source pair before any anchor restriction, ranks each
//! channel independently along both axes, and runs a monotone divide-and-conquer DP over the associated donors
//! inside the inclusive neighbouring pin bounds with the squared step penalty. Unresolved intervals are filled
//! by interpolation and open-end extension, explicit [`PerformanceOptions::hold_after`] holds are copied
//! exactly, and every uncertainty class — manual, strict, approximate, unresolved, conflict, cadence repeat,
//! clamp and intentional hold — stays visible in its own record field. Nothing here changes S1's legacy
//! matcher, reads the graph or performs I/O.
//!
//! Graph frames, native ordinals and table indices stay distinct throughout: the donor table is the addressable
//! table itself, Target rows are local slots over the whole trim, and no donor, anchor, interpolation,
//! extrapolation or hold crosses a shot.

use super::features::{self, Priority, Sample, FLAG_AMBIGUOUS, FLAG_DISCONTINUITY, FLAG_UNASSOCIATED};
use super::input::Inputs;
use super::AlignError;

/// One manual matching anchor: a Target graph frame directed onto a Source graph frame. Both are actual
/// graph frames; the Source frame must be an addressable table entry. Crate-visible for T10a's record and
/// T11's controls.
#[derive(Clone, Copy, Debug, PartialEq, Eq, serde::Serialize, serde::Deserialize)]
pub struct Anchor {
    /// The Target graph frame this row is directed onto the pinned Source frame.
    pub target: i64,
    /// The Source graph frame the row is directed onto; an addressable table entry.
    pub source: i64,
}

/// The opt-in Follow Performance controls. Static and serde round-trippable; `hold_after` is the last active
/// Target graph frame inclusive, and every field defaults to the disabled, Face, empty, none state.
/// Crate-visible for T10a's record and T11's controls.
#[derive(Clone, Debug, PartialEq, serde::Serialize, serde::Deserialize)]
pub struct PerformanceOptions {
    /// Whether the opt-in Follow Performance path runs at all; off keeps S1's default matcher.
    #[serde(default)]
    pub enabled: bool,
    /// Matching emphasis: whole-face evidence or speech emphasis.
    #[serde(default = "default_priority")]
    pub priority: Priority,
    /// Manual matching anchors, sorted and non-conflicting; empty by default. No implicit anchors.
    #[serde(default)]
    pub anchors: Vec<Anchor>,
    /// The intentional end hold: the last active Target graph frame inclusive; None by default.
    #[serde(default)]
    pub hold_after: Option<i64>,
    /// The sampling method of the opt-in path. Whole is the default: it omits itself from storage, so the v1
    /// recipe bytes and digest are unchanged. The RIFE variants select a backend only and are not a
    /// qualification; synthesis refuses without a qualified profile.
    #[serde(default, skip_serializing_if = "Sampling::is_whole")]
    pub sampling: Sampling,
}

/// The sampling method selector of the opt-in path (shared RIFE review C1). The variant names select a
/// backend only; they are not a device qualification. Whole is the default, omits itself from storage
/// and keeps the v1 bytes identical; unknown variants fail deserialization.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, serde::Serialize, serde::Deserialize)]
pub enum Sampling {
    /// Today's whole pictures: the exact Source frame per row, the only method connected in this build.
    #[default]
    Whole,
    /// RIFE interpolation on the CPU, once a qualified profile exists (T14.3b).
    RifeCpu,
    /// RIFE interpolation on CUDA, once a qualified profile exists (T14.3b).
    RifeCuda,
}

impl Sampling {
    fn is_whole(&self) -> bool {
        *self == Sampling::Whole
    }
}

/// The serde default of the priority field: Face, without needing a Default impl on T8b's enum.
fn default_priority() -> Priority {
    Priority::Face
}

impl Default for PerformanceOptions {
    fn default() -> Self {
        Self {
            enabled: false,
            priority: Priority::Face,
            anchors: Vec::new(),
            hold_after: None,
            sampling: Sampling::Whole,
        }
    }
}

/// The confidence class of one row, kept distinct from every other flag.
#[derive(Clone, Copy, Debug, PartialEq, Eq, serde::Serialize, serde::Deserialize)]
pub enum Status {
    /// A manual pin directs this row; a pin never counts as measured support.
    Manual,
    /// The chosen pair passes the strict reciprocal screen in both channels.
    Strict,
    /// The chosen pair has usable evidence with a positive gap but fails the strict screen.
    Approximate,
    /// No usable evidence or no positive gap; the row is filled or extended.
    Unresolved,
}

/// One channel's unrestricted ranking evidence for one row: the forward winner and runner-up over the
/// donor axis and the reverse winner and runner-up over the Target axis for the chosen column, with the
/// corresponding cost gaps. Missing runner-ups and gaps serialize as None, never NaN.
#[derive(Clone, Copy, Debug, serde::Serialize, serde::Deserialize)]
pub struct Channel {
    /// Forward winner: the donor table index of this row's best valid cost, before anchor restriction.
    pub fwd_winner: Option<usize>,
    /// Forward runner-up: the donor table index of this row's second valid cost, adjacent competitors included.
    pub fwd_runner: Option<usize>,
    /// Reverse winner: the Target row index of the chosen column's best valid cost.
    pub rev_winner: Option<usize>,
    /// Reverse runner-up: the Target row index of the chosen column's second valid cost.
    pub rev_runner: Option<usize>,
    /// Forward gap: the row's cost gap between winner and runner-up; None without a runner-up.
    pub gap_fwd: Option<f32>,
    /// Reverse gap: the chosen column's cost gap between winner and runner-up; None without a runner-up.
    pub gap_rev: Option<f32>,
}

/// The bounded decision for one Target row: exactly one per row or a named error. Costs, gaps and offsets
/// are optional and finite; every uncertainty class is stored independently.
#[derive(Clone, Debug, serde::Serialize, serde::Deserialize)]
pub struct Decision {
    /// The Target graph frame of this row.
    pub graph: i64,
    /// The shot index of this row.
    pub shot: usize,
    /// The native phase x of this row, in native ordinal units.
    pub phase: f64,
    /// The whole donor table index chosen for this row.
    pub donor: usize,
    /// The donor's native ordinal.
    pub native: i64,
    /// The donor's graph frame, `coverage.frames[donor]`.
    pub frame: i64,
    /// The chosen patch cost P; None when no grid is valid.
    pub patch: Option<f32>,
    /// The chosen landmark cost L; None when no group is available.
    pub landmark: Option<f32>,
    /// The measured offsets of the chosen pair, one per grid; None entries are invalid grids.
    pub offsets: Option<[Option<[f32; 2]>; 4]>,
    /// The weight support fraction per grid of the chosen pair (weight sum / 81).
    pub support: [f32; 4],
    /// The fixed-size reason bits of the chosen pair.
    pub flags: u16,
    /// The patch channel's unrestricted ranking evidence.
    pub patch_channel: Channel,
    /// The landmark channel's unrestricted ranking evidence.
    pub landmark_channel: Channel,
    /// The confidence class of this row.
    pub status: Status,
    /// True when a manual anchor pins this row.
    pub anchor: bool,
    /// True when both channels' forward winners exist and differ.
    pub conflict: bool,
    /// True when this active row repeats the previous active row's donor (an ordinary equal adjacent index).
    pub cadence: bool,
    /// True when this row's phase was clamped to the shot and pin bounds while filling.
    pub clamped: bool,
    /// True when this row copies the explicit hold tail exactly.
    pub hold: bool,
}

/// The squared step penalty of the DP recurrence (handoff §3.4 rule 4).
const STEP_PENALTY: f64 = 0.45;
/// The unary cost of an unsupported transit cell.
const UNSUPPORTED: f64 = 8.0;
/// The gap scale floor of the support formula.
const GAP_FLOOR: f64 = 0.005;
/// The strict screen's forward gap threshold.
const STRICT_GAP: f64 = 0.005;
/// Cancellation is checked at most every this many score or candidate operations, plus every row,
/// traceback step and fill step.
const CHECK_EVERY: u32 = 256;

/// Whether one Source sample is an associated performer of its shot: an eligible candidate that the
/// track neither lost nor never acquired. Unassociated donors never enter the automatic pool.
fn associated(sample: &Sample) -> bool {
    sample.eligible && sample.flags & (FLAG_AMBIGUOUS | FLAG_UNASSOCIATED | FLAG_DISCONTINUITY) == 0
}

/// Count the reasons recorded by extraction and association for rows rejected by the caller.
fn rejection_counts<'a>(rejected: impl Iterator<Item = &'a Sample>) -> String {
    let mut counts = std::collections::BTreeMap::new();
    for sample in rejected {
        *counts.entry(sample.rejection_reason()).or_insert(0usize) += 1;
    }
    if counts.is_empty() {
        return String::new();
    }
    let reasons: Vec<_> = counts
        .into_iter()
        .map(|(reason, count)| format!("{count} {reason}"))
        .collect();
    format!(" ({})", reasons.join(", "))
}

/// The linear-interpolated quantile at `p * (n - 1)` over sorted observations, matching T8b's convention.
fn quantile(sorted: &[f64], p: f64) -> f64 {
    let n = sorted.len();
    if n == 0 {
        return 0.0;
    }
    if n == 1 {
        return sorted[0];
    }
    let h = p * (n as f64 - 1.0);
    let lo = h.floor() as usize;
    let hi = (lo + 1).min(n - 1);
    sorted[lo] + (h - lo as f64) * (sorted[hi] - sorted[lo])
}

/// The median of the finite row gaps of one shot, or 0 when there are none.
fn gap_median(gaps: &[f64]) -> f64 {
    let mut finite: Vec<f64> = gaps.iter().copied().filter(|g| g.is_finite()).collect();
    if finite.is_empty() {
        return 0.0;
    }
    finite.sort_by(|a, b| a.partial_cmp(b).unwrap_or(std::cmp::Ordering::Equal));
    quantile(&finite, 0.5)
}

/// One channel's row ranking over the donor axis for one shot: the winner, the runner-up (adjacent
/// competitors included) and the row gap, ordered by cost then earlier original donor ordinal. Missing
/// runner-ups give no gap evidence.
struct RowRank {
    winner: Option<usize>,
    runner: Option<usize>,
    gap: Option<f64>,
}

/// One channel's column ranking over the Target axis for one shot, for one column: the winner, the
/// runner-up and the column gap, ordered by cost then earlier original Target row.
struct ColRank {
    winner: Option<usize>,
    runner: Option<usize>,
    gap: Option<f64>,
}

/// One shot's per-channel ranking results: row ranks over the active rows, column ranks over the shot's
/// donors, and the gap scale of each channel.
struct ChannelRanks {
    rows: Vec<RowRank>,
    cols: Vec<ColRank>,
    scale: f64,
}

/// The monotone divide-and-conquer minimum of `previous[k] + STEP_PENALTY * (x[j] - x[k] - v)^2` over
/// the finite predecessors `k <= j`, narrowing the predecessor window at the midpoint. The cost satisfies
/// the quadrangle inequality for sorted x, so the optimal predecessor is nondecreasing in j. Exact ties
/// prefer the earlier predecessor. Unreachable prefixes are skipped: a column with no finite predecessor
/// stays None, and only the right half can recover through a missing midpoint.
fn dc_minimize(
    previous: &[f64],
    x: &[f64],
    v: f64,
    lo: usize,
    hi: usize,
    pl: usize,
    pr: usize,
    out: &mut [Option<usize>],
    cancelled: &dyn Fn() -> bool,
) {
    if lo > hi || pl > pr {
        return;
    }
    let mid = (lo + hi) / 2;
    let mut best: Option<(f64, usize)> = None;
    let mut ops = 0u32;
    let stop = mid.min(pr);
    for k in pl..=stop {
        let p = previous[k];
        if !p.is_finite() {
            continue;
        }
        let d = x[mid] - x[k] - v;
        let value = p + STEP_PENALTY * d * d;
        ops += 1;
        if ops >= CHECK_EVERY {
            ops = 0;
            if cancelled() {
                return;
            }
        }
        // Exact ties prefer the earlier predecessor: `<=` keeps the first (smallest) k.
        if best.map_or(true, |(bv, _)| value <= bv) {
            best = Some((value, k));
        }
    }
    match best {
        Some((_, k)) => {
            out[mid] = Some(k);
            if lo < mid {
                dc_minimize(previous, x, v, lo, mid - 1, pl, k, out, cancelled);
            }
            if mid < hi {
                dc_minimize(previous, x, v, mid + 1, hi, k, pr, out, cancelled);
            }
        }
        // No finite predecessor in the window: columns up to mid stay unreachable; the right half may
        // still recover through a finite k > mid.
        None => {
            out[mid] = None;
            if mid < hi {
                dc_minimize(previous, x, v, mid + 1, hi, pl.max(mid + 1), pr, out, cancelled);
            }
        }
    }
}

/// Solve the opt-in timing map: exactly one bounded [`Decision`] per Target row, or a named error.
/// The mutable [`Inputs`] receives T8b's per-shot selection and normalization on the active slices.
/// `cancelled` is checked at most every 256 score or candidate operations plus every row, traceback
/// step and fill step; `progress` receives the completed active-row fraction.
pub fn solve(
    inputs: &mut Inputs,
    options: &PerformanceOptions,
    cancelled: &dyn Fn() -> bool,
    progress: &dyn Fn(f32),
) -> Result<Vec<Decision>, AlignError> {
    if cancelled() {
        return Err(AlignError::Cancelled);
    }
    let frames = &inputs.coverage.frames;
    let native = &inputs.coverage.native;
    let src_rate = inputs.coverage.rate;
    let target_start = inputs.target_start;
    let n = inputs.target_count;
    let target_fps = inputs.target_fps;
    let shots = &inputs.shots;

    // ── Rule 1: pins and the active end. Sort by Target, collapse identical duplicates, reject
    // conflicting duplicates, decreasing Source, missing table entries, unpaired shots and pins after
    // the active end. Equal Source pins are allowed.
    let mut pins: Vec<Anchor> = options.anchors.clone();
    pins.sort_by_key(|a| a.target);
    let mut sorted: Vec<Anchor> = Vec::with_capacity(pins.len());
    for pin in pins {
        if let Some(last) = sorted.last()
            && last.target == pin.target
        {
            if last.source != pin.source {
                return Err(AlignError::Input(format!(
                    "conflicting anchors on Target frame {}: {} and {}",
                    pin.target, last.source, pin.source
                )));
            }
            continue; // Identical duplicates collapse.
        }
        if let Some(last) = sorted.last()
            && pin.source < last.source
        {
            return Err(AlignError::Input(format!(
                "anchors decrease on Source: frame {} follows frame {}",
                pin.target, last.target
            )));
        }
        sorted.push(pin);
    }
    let last_graph = target_start.checked_add((n.saturating_sub(1)) as i64).ok_or_else(|| {
        AlignError::Input("the Target range is out of frame numbers".to_string())
    })?;
    let hold = match options.hold_after {
        None => None,
        Some(h) => {
            if h < target_start || h > last_graph {
                return Err(AlignError::Input(format!("hold_after frame {h} is outside the Target trim")));
            }
            let row = (h - target_start) as usize;
            let last_shot = shots.len() - 1;
            if row < shots[last_shot].target.start {
                return Err(AlignError::Input(format!("hold_after frame {h} is before the final Target shot")));
            }
            Some(h)
        }
    };
    // Resolve every pin to a table column, paired inside one shot and inside the active range.
    let mut pin_of: Vec<(usize, usize)> = Vec::with_capacity(sorted.len());
    for anchor in &sorted {
        if anchor.target < target_start {
            return Err(AlignError::Input(format!("anchor Target frame {} is before the analysed range", anchor.target)));
        }
        let row = (anchor.target - target_start) as usize;
        if row >= n {
            return Err(AlignError::Input(format!("anchor Target frame {} is outside the analysed range", anchor.target)));
        }
        if let Some(h) = hold
            && anchor.target > h
        {
            return Err(AlignError::Input(format!(
                "anchor Target frame {} is after the active end {h}",
                anchor.target
            )));
        }
        let j = frames
            .iter()
            .position(|&g| g == anchor.source)
            .ok_or_else(|| AlignError::Input(format!("anchor Source frame {} is not an addressable table entry", anchor.source)))?;
        let shot = shots
            .iter()
            .position(|s| s.target.contains(&row))
            .ok_or_else(|| AlignError::Input(format!("anchor Target frame {} is outside every shot", anchor.target)))?;
        if !shots[shot].source.contains(&j) {
            return Err(AlignError::Input(format!(
                "anchor Target frame {} and Source frame {} are not paired in one shot",
                anchor.target, anchor.source
            )));
        }
        pin_of.push((row, j));
    }

    // Active rows run from the first Target row through hold_after inclusive, or through the whole trim.
    let active_end = match hold {
        Some(h) => (h - target_start) as usize + 1,
        None => n,
    };
    if active_end == 0 {
        return Err(AlignError::Input("the Target range has no active rows".into()));
    }
    // Native positions x[j] from coverage; the rate ratio v = Source rate / Target rate from the
    // checked rational products.
    let x: Vec<f64> = native.iter().map(|&o| o as f64).collect();
    let rate_v = (src_rate.0 as f64 * target_fps.1 as f64) / (src_rate.1 as f64 * target_fps.0 as f64);
    let mut decisions: Vec<Option<Decision>> = vec![None; n];
    let mut active_rows_total = 0usize;

    // ── Per-shot association, normalization, ranking and timing restart at every cut. Rows beyond
    // hold_after are excluded from selection, normalization, ranking and the DP.
    for (shot, span) in shots.iter().enumerate() {
        if cancelled() {
            return Err(AlignError::Cancelled);
        }
        let s_lo = span.target.start;
        let s_hi = span.target.end.min(active_end);
        let cols = span.source.end - span.source.start;
        if s_lo >= s_hi || cols == 0 {
            // A shot beyond the active end, or a degenerate shot T9a cannot produce, contributes no
            // active rows; its rows would fail the final one-decision-per-row check if any existed.
            continue;
        }
        let d_lo = span.source.start;
        let d_hi = span.source.end;
        let rows = s_hi - s_lo;
        let shot_pins: Vec<(usize, usize)> = pin_of
            .iter()
            .copied()
            .filter(|&(row, _)| row >= s_lo && row < s_hi)
            .collect();
        // The pins inside this shot, as local rows and columns.
        let shot_pins_local: Vec<(usize, usize)> =
            shot_pins.iter().map(|&(row, j)| (row - s_lo, j - d_lo)).collect();

        // ── T8b selection and normalization on the active slices: the Target clock is the graph ticks
        // (derivatives already invalidated by T9a), the Source clock is its real native ordinals.
        let target_ticks: Vec<i64> = (s_lo..s_hi).map(|row| target_start + row as i64).collect();
        features::select_subject(&mut inputs.target_samples[s_lo..s_hi], &target_ticks);
        features::normalize(&mut inputs.target_samples[s_lo..s_hi], &target_ticks, target_fps);
        let source_native: Vec<i64> = native[d_lo..d_hi].to_vec();
        features::select_subject(&mut inputs.source_samples[d_lo..d_hi], &source_native);
        features::normalize(&mut inputs.source_samples[d_lo..d_hi], &source_native, src_rate);

        // Eligibility after selection: associated performers only. A pinned donor that is unassociated
        // stays excluded from the automatic pool; pins themselves direct their rows regardless.
        let mut eligible = vec![false; cols];
        for idx in 0..cols {
            eligible[idx] = associated(&inputs.source_samples[d_lo + idx]);
        }
        // No shot without any eligible paired subject evidence is silently accepted.
        let target_evidence = (0..rows).any(|r| inputs.target_samples[s_lo + r].eligible);
        let source_evidence = eligible.iter().any(|&e| e);
        if !target_evidence || !source_evidence {
            let failed = match (target_evidence, source_evidence) {
                (false, false) => "Target and Source",
                (false, true) => "Target",
                (true, _) => "Source",
            };
            let target = &inputs.target_samples[s_lo..s_hi];
            let source = &inputs.source_samples[d_lo..d_hi];
            let target_count = target.iter().filter(|sample| sample.eligible).count();
            let source_count = eligible.iter().filter(|&&e| e).count();
            let target_rejections = rejection_counts(target.iter().filter(|sample| !sample.eligible));
            let source_rejections =
                rejection_counts(source.iter().zip(&eligible).filter_map(|(sample, &e)| (!e).then_some(sample)));
            return Err(AlignError::Input(format!(
                "Shot {shot} has no eligible paired subject evidence on {failed}. \
                 Active Target graph frames {}..={} have {target_count}/{rows} eligible{target_rejections}. \
                 Paired Source graph frames {}..={} have {source_count}/{cols} associated{source_rejections}.",
                target_ticks[0],
                target_ticks[rows - 1],
                frames[d_lo],
                frames[d_hi - 1],
            )));
        }

        // ── Rule 2: score every active Target × real Source pair before anchor restrictions.
        let mut costs_p = vec![f32::NAN; rows * cols];
        let mut costs_l = vec![f32::NAN; rows * cols];
        let mut ops = 0u32;
        for row in 0..rows {
            let t = &inputs.target_samples[s_lo + row];
            for idx in 0..cols {
                ops += 1;
                if ops >= CHECK_EVERY {
                    ops = 0;
                    if cancelled() {
                        return Err(AlignError::Cancelled);
                    }
                }
                let cost = features::score(t, &inputs.source_samples[d_lo + idx], options.priority);
                costs_p[row * cols + idx] = cost.patch.unwrap_or(f32::NAN);
                costs_l[row * cols + idx] = cost.landmark.unwrap_or(f32::NAN);
            }
        }

        // ── Independent rankings per channel along both axes, ordered by cost then earlier original
        // ordinal. Preserve both best and second, adjacent competitors included; a missing runner-up
        // gives no gap evidence.
        let rank_channel = |costs: &Vec<f32>| -> ChannelRanks {
            let mut rows_out = Vec::with_capacity(rows);
            let mut gaps = Vec::with_capacity(rows);
            for row in 0..rows {
                let mut order: Vec<usize> = (0..cols)
                    .filter(|&idx| costs[row * cols + idx].is_finite())
                    .collect();
                order.sort_by(|&a, &b| {
                    costs[row * cols + a]
                        .partial_cmp(&costs[row * cols + b])
                        .unwrap_or(std::cmp::Ordering::Equal)
                        .then(a.cmp(&b))
                });
                let rank = match order.len() {
                    0 => RowRank { winner: None, runner: None, gap: None },
                    1 => RowRank { winner: Some(order[0]), runner: None, gap: None },
                    _ => {
                        let gap = (costs[row * cols + order[1]] - costs[row * cols + order[0]]) as f64;
                        RowRank { winner: Some(order[0]), runner: Some(order[1]), gap: Some(gap.max(0.0)) }
                    }
                };
                gaps.push(rank.gap.unwrap_or(0.0));
                rows_out.push(rank);
            }
            let scale = gap_median(&gaps).max(GAP_FLOOR);
            let mut cols_out = Vec::with_capacity(cols);
            for idx in 0..cols {
                let mut order: Vec<usize> = (0..rows)
                    .filter(|&row| costs[row * cols + idx].is_finite())
                    .collect();
                order.sort_by(|&a, &b| {
                    costs[a * cols + idx]
                        .partial_cmp(&costs[b * cols + idx])
                        .unwrap_or(std::cmp::Ordering::Equal)
                        .then(a.cmp(&b))
                });
                let rank = match order.len() {
                    0 => ColRank { winner: None, runner: None, gap: None },
                    1 => ColRank { winner: Some(order[0]), runner: None, gap: None },
                    _ => {
                        let gap = (costs[order[1] * cols + idx] - costs[order[0] * cols + idx]) as f64;
                        ColRank { winner: Some(order[0]), runner: Some(order[1]), gap: Some(gap.max(0.0)) }
                    }
                };
                cols_out.push(rank);
            }
            ChannelRanks { rows: rows_out, cols: cols_out, scale }
        };
        let ranks_p = rank_channel(&costs_p);
        let ranks_l = rank_channel(&costs_l);

        // ── Rule 3: unary costs. Pinned rows admit only their exact requested index at unary zero;
        // automatic rows admit associated donors inside the inclusive neighbouring pin bounds, at the
        // support sum when supported or unary 8 for unsupported transit cells. An unassociated transit
        // donor is never allowed, and a row without any eligible automatic donor fails explicitly.
        let mut unary = vec![vec![f64::INFINITY; cols]; rows];
        for row in 0..rows {
            let trow = s_lo + row;
            let graph = target_start + trow as i64;
            let pin_col = shot_pins_local.iter().position(|&(r, _)| r == row).map(|p| shot_pins_local[p].1);
            let before = shot_pins_local.iter().rev().find(|&&(r, _)| r < row);
            let after = shot_pins_local.iter().find(|&&(r, _)| r > row);
            let (lo_col, hi_col) = match (before, after) {
                (Some(b), Some(a)) => (b.1, a.1),
                (Some(b), None) => (b.1, cols - 1),
                (None, Some(a)) => (0, a.1),
                (None, None) => (0, cols - 1),
            };
            if let Some(pin_col) = pin_col {
                unary[row][pin_col] = 0.0;
                continue;
            }
            let mut any = false;
            for idx in lo_col..=hi_col {
                if !eligible[idx] {
                    continue;
                }
                any = true;
                let mut total = 0.0;
                let mut channels = 0usize;
                for (ranks, costs) in [(&ranks_p, &costs_p), (&ranks_l, &costs_l)] {
                    let cost = costs[row * cols + idx];
                    let cost = match cost {
                        c if c.is_finite() => c as f64,
                        _ => continue, // A missing channel adds its 0.5 below.
                    };
                    channels += 1;
                    let rank = &ranks.rows[row];
                    let g = rank.gap.unwrap_or(0.0);
                    let row_min = match rank.winner {
                        Some(w) => costs[row * cols + w] as f64,
                        None => continue,
                    };
                    let col = &ranks.cols[idx];
                    // A unique reciprocal minimum: the cell is the row and column winner and beats
                    // its runner-up strictly in both directions; a missing runner-up is trivially unique.
                    let row_unique = match (rank.winner, rank.runner) {
                        (Some(w), Some(run)) => costs[row * cols + w] < costs[row * cols + run],
                        (Some(_), None) => true,
                        _ => false,
                    };
                    let col_unique = match (col.winner, col.runner) {
                        (Some(w), Some(run)) => costs[w * cols + idx] < costs[run * cols + idx],
                        (Some(_), None) => true,
                        _ => false,
                    };
                    let r = if rank.winner == Some(idx)
                        && col.winner == Some(row)
                        && row_unique
                        && col_unique
                    {
                        1.0
                    } else {
                        0.0
                    };
                    let ratio = ((cost - row_min) / ranks.scale).clamp(0.0, 8.0);
                    total += 0.5 * (0.25 + 0.75 * r * (g / GAP_FLOOR).min(1.0)) * ratio;
                }
                unary[row][idx] = if channels == 0 { UNSUPPORTED } else { total + 0.5 * (2 - channels) as f64 };
            }
            if !any {
                return Err(AlignError::Input(format!(
                    "Target frame {graph} has no eligible automatic donor inside its pin bounds"
                )));
            }
        }

        // ── Rule 4: the monotone divide-and-conquer DP over sorted finite predecessors, with u32
        // backpointers. Repeats and skips are legal; no forced all-donor path.
        let mut previous = unary[0].clone();
        let mut back: Vec<Vec<Option<u32>>> = vec![Vec::new(); rows];
        back[0].resize(cols, None);
        for row in 1..rows {
            if cancelled() {
                return Err(AlignError::Cancelled);
            }
            // The step slope: the exact native slope between the enclosing hard pins, else the rate ratio.
            let trow = s_lo + row;
            let before = shot_pins.iter().rev().find(|&&(r, _)| r <= trow);
            let after = shot_pins.iter().find(|&&(r, _)| r >= trow);
            let v = match (before, after) {
                (Some(b), Some(a)) if a.0 > b.0 => (x[a.1] - x[b.1]) / (a.0 as f64 - b.0 as f64),
                _ => rate_v,
            };
            let mut current = vec![f64::INFINITY; cols];
            let mut bp = vec![None; cols];
            // The DP works on this shot's own slice of native positions: its columns index this
            // shot's donors, not the head of the global array.
            dc_minimize(&previous, &x[d_lo..d_hi], v, 0, cols - 1, 0, cols - 1, &mut bp, cancelled);
            if cancelled() {
                return Err(AlignError::Cancelled);
            }
            for idx in 0..cols {
                if !unary[row][idx].is_finite() {
                    continue;
                }
                // Skip unreachable prefixes with no finite k ≤ j.
                let Some(k) = bp[idx] else { continue };
                let d = x[d_lo + idx] - x[d_lo + k] - v;
                current[idx] = unary[row][idx] + previous[k] + STEP_PENALTY * d * d;
            }
            back[row] = bp.into_iter().map(|o| o.map(|k| k as u32)).collect();
            previous = current;
        }

        // ── Traceback from the best finite terminal state; exact ties prefer the earlier terminal donor.
        let mut best_col: Option<usize> = None;
        let mut best_val = f64::INFINITY;
        for idx in 0..cols {
            if previous[idx] < best_val {
                best_val = previous[idx];
                best_col = Some(idx);
            }
        }
        let best_col = match best_col {
            Some(c) => c,
            None => {
                return Err(AlignError::Input(format!(
                    "shot {shot} has no finite timing state for its active Target rows"
                )));
            }
        };
        let mut chosen = vec![0usize; rows];
        chosen[rows - 1] = best_col;
        for row in (1..rows).rev() {
            if cancelled() {
                return Err(AlignError::Cancelled);
            }
            let k = back[row][chosen[row]]
                .ok_or_else(|| AlignError::Input(format!("shot {shot} lost its traceback at Target row {}", s_lo + row)))?;
            chosen[row - 1] = k as usize;
        }

        // ── Rule 5: the confidence classes. A pin is manual and never counts as measured support; the
        // strict screen needs the unique reciprocal minimum in both channels, both forward gaps at least
        // 0.005, positive reverse gaps, no conflict and valid priority evidence.
        let mut statuses = vec![Status::Unresolved; rows];
        let mut conflicts = vec![false; rows];
        for row in 0..rows {
            let trow = s_lo + row;
            let idx = chosen[row];
            let j = d_lo + idx;
            let cost_p = costs_p[row * cols + idx];
            let cost_l = costs_l[row * cols + idx];
            let rp = &ranks_p.rows[row];
            let rl = &ranks_l.rows[row];
            // Conflict: both forward winners exist and differ.
            conflicts[row] = match (rp.winner, rl.winner) {
                (Some(a), Some(b)) => a != b,
                _ => false,
            };
            let pinned = shot_pins.iter().any(|&(r, pj)| r == trow && pj == j);
            if pinned {
                statuses[row] = Status::Manual;
                continue;
            }
            let usable = cost_p.is_finite() || cost_l.is_finite();
            let gap_p = rp.gap.unwrap_or(0.0);
            let gap_l = rl.gap.unwrap_or(0.0);
            let positive_gap = gap_p > 0.0 || gap_l > 0.0;
            let strict = usable
                && positive_gap
                && gap_p >= STRICT_GAP
                && gap_l >= STRICT_GAP
                && ranks_p.cols[idx].gap.map_or(false, |g| g > 0.0)
                && ranks_l.cols[idx].gap.map_or(false, |g| g > 0.0)
                && rp.winner == Some(idx)
                && rl.winner == Some(idx)
                && ranks_p.cols[idx].winner == Some(row)
                && ranks_l.cols[idx].winner == Some(row)
                && !conflicts[row]
                && lips_evidence(inputs, options.priority, trow, j);
            statuses[row] = if strict {
                Status::Strict
            } else if usable && positive_gap {
                // A supported DP choice failing the screen is approximate and flagged.
                Status::Approximate
            } else {
                Status::Unresolved
            };
        }

        // ── Rule 6: retain native x at manual, strict and approximate rows; fill unresolved intervals
        // by interpolation in native units and extend open ends by ±v per Target tick from the nearest
        // support using the native rate ratio.
        let retained: Vec<usize> = (0..rows).filter(|&row| !matches!(statuses[row], Status::Unresolved)).collect();
        let mut phases = vec![f64::NAN; rows];
        for row in 0..rows {
            if !matches!(statuses[row], Status::Unresolved) {
                phases[row] = x[d_lo + chosen[row]];
            }
        }
        // Interpolate between bracketing retained rows.
        for pair in retained.windows(2) {
            let (a, b) = (pair[0], pair[1]);
            let span = (b - a) as f64;
            for row in (a + 1)..b {
                let t = (row - a) as f64 / span;
                phases[row] = phases[a] * (1.0 - t) + phases[b] * t;
            }
        }
        // Extend open ends by the native rate ratio.
        if let Some(&first) = retained.first() {
            for row in 0..first {
                phases[row] = phases[first] - rate_v * (first - row) as f64;
            }
        }
        if let Some(&last) = retained.last() {
            for row in (last + 1)..rows {
                phases[row] = phases[last] + rate_v * (row - last) as f64;
            }
        }
        // A shot with eligible evidence but no discriminating rows or pins starts at its first
        // eligible native sample and advances by the ratio.
        if retained.is_empty() {
            let first_eligible = (0..cols).find(|&idx| eligible[idx]);
            match first_eligible {
                Some(idx) => {
                    for row in 0..rows {
                        phases[row] = x[d_lo + idx] + rate_v * row as f64;
                    }
                }
                None => {
                    return Err(AlignError::Input(format!(
                        "shot {shot} has eligible evidence but no eligible donor to start its timing"
                    )));
                }
            }
        }
        // Clamp to the shot and pin bounds, then choose the nearest eligible real donor within those
        // bounds, tie earlier. The donor choice is additionally bracketed by the retained rows on
        // either side: every pin is itself a retained row, so the bracket already subsumes the pin
        // bounds for a fill row, and it keeps the final map nondecreasing and never bridges an
        // identity break, since eligible donors form contiguous runs.
        let mut bracket: Vec<(Option<usize>, Option<usize>)> = vec![(None, None); rows];
        let mut prev_retained: Option<usize> = None;
        for &r in &retained {
            if let Some(p) = prev_retained {
                for row in (p + 1)..r {
                    bracket[row] = (Some(p), Some(r));
                }
            }
            prev_retained = Some(r);
        }
        if let Some(&first) = retained.first() {
            for row in 0..first {
                bracket[row] = (None, Some(first));
            }
        }
        if let Some(&last) = retained.last() {
            for row in (last + 1)..rows {
                bracket[row] = (Some(last), None);
            }
        }
        let mut clamped = vec![false; rows];
        let mut fill_ops = 0u32;
        for row in 0..rows {
            if !matches!(statuses[row], Status::Unresolved) {
                continue;
            }
            fill_ops += 1;
            if fill_ops >= CHECK_EVERY {
                fill_ops = 0;
                if cancelled() {
                    return Err(AlignError::Cancelled);
                }
            }
            let (bl, bh) = bracket[row];
            let lo_col = bl.map(|r| chosen[r]).unwrap_or(0);
            let hi_col = bh.map(|r| chosen[r]).unwrap_or(cols - 1);
            let lo_x = x[d_lo + lo_col];
            let hi_x = x[d_lo + hi_col];
            let mut phase = phases[row];
            if !phase.is_finite() {
                return Err(AlignError::Input(format!(
                    "shot {shot} cannot place Target row {} between retained rows",
                    s_lo + row
                )));
            }
            if phase < lo_x {
                phase = lo_x;
                clamped[row] = true;
            }
            if phase > hi_x {
                phase = hi_x;
                clamped[row] = true;
            }
            // Propagate the clamped phase into the decision; the donor snaps below.
            phases[row] = phase;
            // The nearest eligible donor within the bounds, tie earlier.
            let mut best_idx: Option<usize> = None;
            let mut best_dist = f64::INFINITY;
            for idx in lo_col..=hi_col {
                if !eligible[idx] {
                    continue;
                }
                let dist = (phase - x[d_lo + idx]).abs();
                if dist < best_dist {
                    best_dist = dist;
                    best_idx = Some(idx);
                }
            }
            let idx = best_idx.ok_or_else(|| {
                AlignError::Input(format!("shot {shot} has no eligible donor to fill Target row {}", s_lo + row))
            })?;
            chosen[row] = idx;
            // The phase stays the clamped interpolation; only the donor snaps to the nearest eligible
            // real ordinal.
        }

        // ── Assemble the decisions for this shot's active rows.
        let mut prev_donor: Option<usize> = None;
        for row in 0..rows {
            let trow = s_lo + row;
            let idx = chosen[row];
            let j = d_lo + idx;
            let cost = features::score(&inputs.target_samples[trow], &inputs.source_samples[j], options.priority);
            let rp = &ranks_p.rows[row];
            let rl = &ranks_l.rows[row];
            let cp = &ranks_p.cols[idx];
            let cl = &ranks_l.cols[idx];
            let cadence = match prev_donor {
                Some(p) => p == idx,
                None => false,
            };
            prev_donor = Some(idx);
            decisions[trow] = Some(Decision {
                graph: target_start + trow as i64,
                shot,
                phase: phases[row],
                donor: j,
                native: native[j],
                frame: frames[j],
                patch: cost.patch,
                landmark: cost.landmark,
                offsets: cost.offsets,
                support: cost.support,
                flags: cost.flags,
                patch_channel: Channel {
                    fwd_winner: rp.winner,
                    fwd_runner: rp.runner,
                    rev_winner: cp.winner,
                    rev_runner: cp.runner,
                    gap_fwd: rp.gap.map(|g| g as f32),
                    gap_rev: cp.gap.map(|g| g as f32),
                },
                landmark_channel: Channel {
                    fwd_winner: rl.winner,
                    fwd_runner: rl.runner,
                    rev_winner: cl.winner,
                    rev_runner: cl.runner,
                    gap_fwd: rl.gap.map(|g| g as f32),
                    gap_rev: cl.gap.map(|g| g as f32),
                },
                status: statuses[row],
                anchor: shot_pins.iter().any(|&(r, pj)| r == trow && pj == j),
                conflict: conflicts[row],
                cadence,
                clamped: clamped[row],
                hold: false,
            });
        }
        active_rows_total += rows;
        progress((active_rows_total as f32 / active_end as f32).min(1.0));
    }

    // ── The explicit hold tail: copy the last active phase and donor exactly through the remaining
    // Target rows, inheriting any uncertainty. Never inferred from inactivity, and separate from an
    // ordinary equal adjacent index or an exhausted range.
    if let Some(h) = hold {
        let last_row = (h - target_start) as usize;
        let tail = decisions[last_row]
            .as_ref()
            .ok_or_else(|| AlignError::Input(format!("the active end frame {h} produced no decision")))?
            .clone();
        for trow in (last_row + 1)..n {
            let mut held = tail.clone();
            held.graph = target_start + trow as i64;
            held.hold = true;
            decisions[trow] = Some(held);
        }
    }

    // Exactly one bounded decision per Target row or a clear error.
    let mut out = Vec::with_capacity(n);
    for (row, decision) in decisions.into_iter().enumerate() {
        out.push(decision.ok_or_else(|| AlignError::Input(format!("Target row {row} received no timing decision")))?);
    }
    if cancelled() {
        return Err(AlignError::Cancelled);
    }
    Ok(out)
}

/// The Lips priority evidence for the strict screen: a mouth patch, lip geometry and expression.
/// A head-only comparison never establishes lip support.
fn lips_evidence(inputs: &Inputs, priority: Priority, trow: usize, j: usize) -> bool {
    if priority != Priority::Lips {
        return true;
    }
    let has = |sample: &Sample| {
        sample.mouth_supported
            && sample.norm.as_ref().map_or(false, |n| n.lip_geom.is_some() && n.expression.is_some())
    };
    has(&inputs.target_samples[trow]) && has(&inputs.source_samples[j])
}

// ── T15.1 fractional sampling: the separate output map (shared RIFE review C4–C8). resolve_samples
// never re-solves: it consumes the exact decisions of a completed solve, refines only the eligible
// bounded cadence interiors and addresses every request through the real donor table. Callers never call
// this function for Whole.

/// The bounded resolution limit of the output (handoff precision limits): rows and table entries.
const MAX_RESOLVED: usize = 4096;

/// One requested Source sample of a resolved row. `donor`, `lo` and `hi` are table indices into
/// `coverage.frames/native`, never graph arithmetic; `active` is the Target row of the hold anchor H.
#[derive(Clone, Copy, Debug, PartialEq)]
pub enum SampleOp {
    /// The exact table entry whose native ordinal is the row's phase.
    Direct { donor: u32 },
    /// A bounded blend of two adjacent real table entries; `fraction_bits` is the exact f64 fraction.
    Between { lo: u32, hi: u32, fraction_bits: u64 },
    /// The row aliases the hold anchor's active row; it produces no request of its own.
    Hold { active: u32 },
}

/// Why a row's phase is what it is. Every protection stays distinct from a manual hold.
#[derive(Clone, Copy, Debug, PartialEq, serde::Serialize, serde::Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum SampleReason {
    /// A manual anchor pins this row.
    Manual,
    /// The row passed the strict reciprocal screen.
    Strict,
    /// A maximal run of one row: nothing adjacent to refine against.
    Singleton,
    /// The first or last active row of its shot: no cross-shot adjacency.
    ShotEdge,
    /// The hold anchor row H itself.
    ActiveEnd,
    /// A free cadence interior row, refined or bounded within its half step.
    Refined,
    /// The row or one side of its interval was protected; the variant names why.
    Protected(Protect),
    /// An unresolved fill, never refined; its exact phase stands.
    Unresolved,
    /// The row copies the explicit hold tail.
    Held,
}

/// Why a row or one side of its interval was protected or constrained.
#[derive(Clone, Copy, Debug, PartialEq, serde::Serialize, serde::Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum Protect {
    /// The Target row or the Source donor is not an associated performer.
    NoAssociation,
    /// The priority evidence (lips) is missing.
    NoPriorityEvidence,
    /// The Target derivative adjacency is broken on an incoming or outgoing edge.
    NoAdjacency,
    /// Neither the patch nor the landmark cost is finite.
    NoCost,
    /// The Source boundary veto forbids the adjacent pair on the clamped side.
    Veto,
    /// The native neighbour s∓1 is not a genuine, same-shot, associated table neighbour.
    NotNeighbour,
}

/// One resolved Target row: the exact phase bits, the shot index, the requested sample, the reason and
/// whether the row was constrained to its original phase.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct ResolvedSample {
    /// The exact f64 phase of this row in native ordinal units.
    pub phase_bits: u64,
    /// The shot index of this row.
    pub shot: u32,
    /// The requested sample: exact, bounded blend or hold alias.
    pub op: SampleOp,
    /// Why the phase is what it is.
    pub reason: SampleReason,
    /// True when the row stayed at its original phase inside a degenerate interval.
    pub constrained: bool,
}

/// The table index of one native ordinal inside the shot's source range, by binary search. Cancellation
/// is checked at least every 256 search steps.
fn find_native(
    inputs: &Inputs,
    d_lo: usize,
    d_hi: usize,
    target: i64,
    row: usize,
    ops: &mut u32,
    cancelled: &dyn Fn() -> bool,
) -> Result<usize, AlignError> {
    let native = &inputs.coverage.native;
    let mut lo = d_lo;
    let mut hi = d_hi;
    while lo < hi {
        *ops += 1;
        if *ops >= CHECK_EVERY {
            *ops = 0;
            if cancelled() {
                return Err(AlignError::Cancelled);
            }
        }
        let mid = (lo + hi) / 2;
        if native[mid] < target {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if lo >= d_hi || native[lo] != target {
        return Err(AlignError::Input(format!(
            "Target row {row} has no table entry with native {target}"
        )));
    }
    Ok(lo)
}

/// The exact or bounded request for one row's final phase: an integral phase addresses the exact table
/// entry whose native is that phase, a fractional phase the validated adjacent pair. Nothing is ever
/// rounded or bridged; a named error names the Target row, both natives and the reason.
fn resolve_op(
    inputs: &Inputs,
    phase: f64,
    row: usize,
    d_shot: usize,
    ops: &mut u32,
    cancelled: &dyn Fn() -> bool,
) -> Result<SampleOp, AlignError> {
    let span = &inputs.shots[d_shot];
    let (d_lo, d_hi) = (span.source.start, span.source.end);
    let floor = phase.floor();
    if floor == phase {
        let lo = find_native(inputs, d_lo, d_hi, floor as i64, row, ops, cancelled)?;
        return Ok(SampleOp::Direct {
            donor: u32::try_from(lo).map_err(|_| AlignError::Input("the donor index is out of range".into()))?,
        });
    }
    let fl = floor as i64;
    let lo = find_native(inputs, d_lo, d_hi, fl, row, ops, cancelled)?;
    let hi = lo + 1;
    if hi >= d_hi || inputs.coverage.native[hi] != fl + 1 {
        return Err(AlignError::Input(format!(
            "Target row {row} needs natives {fl} and {} but the table does not pair them",
            fl + 1
        )));
    }
    if !associated(&inputs.source_samples[lo]) || !associated(&inputs.source_samples[hi]) {
        return Err(AlignError::Input(format!(
            "Target row {row} pair {fl}/{} is not associated",
            fl + 1
        )));
    }
    if inputs.source_veto[hi] {
        return Err(AlignError::Input(format!(
            "Target row {row} pair {fl}/{} crosses the Source boundary veto",
            fl + 1
        )));
    }
    Ok(SampleOp::Between {
        lo: u32::try_from(lo).map_err(|_| AlignError::Input("the donor index is out of range".into()))?,
        hi: u32::try_from(hi).map_err(|_| AlignError::Input("the donor index is out of range".into()))?,
        fraction_bits: (phase - floor).to_bits(),
    })
}

/// The shot index owning one Target row: the shots tile the rows in order.
fn inputs_target_shot(inputs: &Inputs, row: usize) -> usize {
    inputs
        .shots
        .iter()
        .position(|s| s.target.contains(&row))
        .unwrap_or(0)
}

/// Resolve the separate output map of a completed solve: exactly one [`ResolvedSample`] per Target row,
/// or a named error. The preconditions of review C5 are checked first and never re-solved; locks, runs,
/// interval bounds and placement follow handoff rules 2–4 and review C6–C8. `cancelled` is checked per
/// row and at least every 256 operations.
pub fn resolve_samples(
    inputs: &Inputs,
    decisions: &[Decision],
    options: &PerformanceOptions,
    cancelled: &dyn Fn() -> bool,
) -> Result<Vec<ResolvedSample>, AlignError> {
    let n = decisions.len();
    if n != inputs.target_count {
        return Err(AlignError::Input(format!(
            "resolve_samples received {n} decisions for {} Target rows",
            inputs.target_count
        )));
    }
    if n > MAX_RESOLVED {
        return Err(AlignError::Input(format!(
            "Target row count {n} exceeds the resolution limit {MAX_RESOLVED}"
        )));
    }
    let native = &inputs.coverage.native;
    let frames = &inputs.coverage.frames;
    if frames.len() > MAX_RESOLVED {
        return Err(AlignError::Input(format!(
            "the donor table has {} entries; the resolution limit is {MAX_RESOLVED}",
            frames.len()
        )));
    }
    let target_start = inputs.target_start;
    let hold_row: Option<usize> = match options.hold_after {
        None => None,
        Some(h) => {
            let row = h
                .checked_sub(target_start)
                .and_then(|d| usize::try_from(d).ok())
                .filter(|r| *r < n)
                .ok_or_else(|| AlignError::Input(format!("hold_after frame {h} is outside the analysed range")))?;
            Some(row)
        }
    };
    let active_end = hold_row.map_or(n, |h| h + 1);

    // ── C5 preconditions, each naming the offending row.
    for (row, d) in decisions.iter().enumerate() {
        if d.graph != target_start + row as i64 {
            return Err(AlignError::Input(format!("Target row {row} does not match its graph frame")));
        }
        if d.donor >= frames.len() {
            return Err(AlignError::Input(format!(
                "Target row {row} donor {} is outside the donor table",
                d.donor
            )));
        }
        if d.native != native[d.donor] || d.frame != frames[d.donor] {
            return Err(AlignError::Input(format!(
                "Target row {row} donor identity does not match the table"
            )));
        }
        let span = inputs.shots.get(d.shot).ok_or_else(|| {
            AlignError::Input(format!("Target row {row} shot {} is outside the shots", d.shot))
        })?;
        if !span.target.contains(&row) || !span.source.contains(&d.donor) {
            return Err(AlignError::Input(format!(
                "Target row {row} and its donor are not paired in one shot"
            )));
        }
        if !d.phase.is_finite() {
            return Err(AlignError::Input(format!("Target row {row} has a non-finite phase")));
        }
    }
    // The held rows form one contiguous tail after H and copy H's phase bits exactly.
    for (row, d) in decisions.iter().enumerate() {
        if d.hold != (row >= active_end) {
            return Err(AlignError::Input(format!(
                "Target row {row} hold state does not match the active end"
            )));
        }
    }
    if let Some(h) = hold_row {
        let h_bits = decisions[h].phase.to_bits();
        for row in active_end..n {
            if decisions[row].phase.to_bits() != h_bits {
                return Err(AlignError::Input(format!(
                    "held Target row {row} does not copy the active end phase exactly"
                )));
            }
        }
    }
    // All phases are non-decreasing within each shot over the active rows.
    for (shot, span) in inputs.shots.iter().enumerate() {
        let lo = span.target.start;
        let hi = span.target.end.min(active_end);
        let mut prev = f64::NEG_INFINITY;
        for row in lo..hi {
            if decisions[row].phase < prev {
                return Err(AlignError::Input(format!(
                    "shot {shot} phases decrease at Target row {row}"
                )));
            }
            prev = decisions[row].phase;
        }
    }

    // Whole keeps the legacy path: this vestigial branch resolves every active row Direct at an exact
    // table entry and every held row to the hold alias, with no refinement. The dispatch keeps Whole
    // callers away from it.
    if options.sampling.is_whole() {
        let mut out = Vec::with_capacity(n);
        for d in decisions.iter() {
            if cancelled() {
                return Err(AlignError::Cancelled);
            }
            let op = if d.hold {
                SampleOp::Hold {
                    active: u32::try_from(hold_row.ok_or_else(|| {
                        AlignError::Input("a held row exists without the hold anchor".to_string())
                    })?)
                    .map_err(|_| AlignError::Input("the hold anchor row is out of range".into()))?,
                }
            } else {
                SampleOp::Direct {
                    donor: u32::try_from(d.donor)
                        .map_err(|_| AlignError::Input("the donor index is out of range".into()))?,
                }
            };
            let reason = if d.hold {
                SampleReason::Held
            } else if d.anchor || d.status == Status::Manual {
                SampleReason::Manual
            } else if d.status == Status::Strict {
                SampleReason::Strict
            } else if d.status == Status::Unresolved {
                SampleReason::Unresolved
            } else {
                SampleReason::Refined
            };
            out.push(ResolvedSample {
                phase_bits: d.phase.to_bits(),
                shot: u32::try_from(d.shot)
                    .map_err(|_| AlignError::Input("the shot index is out of range".into()))?,
                op,
                reason,
                constrained: false,
            });
        }
        return Ok(out);
    }

    // ── C6 locks: manual/Strict rows, the first and last active row of each shot and the hold anchor H.
    let mut locked = vec![false; n];
    for span in inputs.shots.iter() {
        let lo = span.target.start;
        let hi = span.target.end.min(active_end);
        if lo < hi {
            locked[lo] = true;
            locked[hi - 1] = true;
        }
    }
    if let Some(h) = hold_row {
        locked[h] = true;
    }
    for row in 0..active_end {
        let d = &decisions[row];
        if d.anchor || d.status == Status::Manual || d.status == Status::Strict {
            locked[row] = true;
        }
    }

    // ── C6 runs: maximal within-shot runs of active rows with an equal integer phase on the same
    // donor, split at every locked row and at every invalid Target derivative edge. Each run carries
    // (start, end exclusive, donor, source range, active target range).
    let mut runs: Vec<(usize, usize, usize, usize, usize, usize, usize)> = Vec::new();
    for span in inputs.shots.iter() {
        let t_lo = span.target.start;
        let t_hi = span.target.end.min(active_end);
        let (d_lo, d_hi) = (span.source.start, span.source.end);
        let mut start: Option<usize> = None;
        let mut donor = 0usize;
        for row in t_lo..t_hi {
            let d = &decisions[row];
            let joins = !locked[row] && d.phase == native[d.donor] as f64;
            let extends = start.is_some() && joins && d.donor == donor && inputs.target_adjacent[row];
            if extends {
                continue;
            }
            if let Some(p) = start {
                runs.push((p, row, donor, d_lo, d_hi, t_lo, t_hi));
            }
            start = if joins { Some(row) } else { None };
            if joins {
                donor = d.donor;
            }
        }
        if let Some(p) = start {
            runs.push((p, t_hi, donor, d_lo, d_hi, t_lo, t_hi));
        }
    }

    // Per-row refinement plan: the refined phase (None keeps the original), the reason and the
    // constrained flag. Unresolved stays the default for every row outside a run or a lock.
    let mut refined: Vec<Option<f64>> = vec![None; n];
    let mut reasons: Vec<SampleReason> = vec![SampleReason::Unresolved; n];
    let mut constrained: Vec<bool> = vec![false; n];
    let mut ops = 0u32;

    // Locked rows keep their exact identity reason outside every run.
    for row in 0..active_end {
        if !locked[row] {
            continue;
        }
        let d = &decisions[row];
        reasons[row] = if d.anchor || d.status == Status::Manual {
            SampleReason::Manual
        } else if d.status == Status::Strict {
            SampleReason::Strict
        } else if Some(row) == hold_row {
            SampleReason::ActiveEnd
        } else {
            SampleReason::ShotEdge
        };
    }

    for &(start, end, donor, d_lo, d_hi, t_lo, t_hi) in &runs {
        let len = end - start;
        let centre = decisions[start].phase; // the integer phase == native[donor]
        if len == 1 {
            reasons[start] = SampleReason::Singleton;
            continue;
        }
        // ── C6 freedom: only contiguous Approximate rows with valid associated Target and Source, the
        // priority evidence, both derivative edges and at least one finite cost are free.
        let mut free = vec![false; len];
        for (i, row) in (start..end).enumerate() {
            let d = &decisions[row];
            if d.status == Status::Approximate
                && associated(&inputs.target_samples[row])
                && associated(&inputs.source_samples[donor])
                && lips_evidence(inputs, options.priority, row, donor)
                && inputs.target_adjacent[row]
                && (row + 1 >= n || inputs.target_adjacent[row + 1])
                && (d.patch.is_some_and(f32::is_finite) || d.landmark.is_some_and(f32::is_finite))
            {
                free[i] = true;
                continue;
            }
            reasons[row] = if d.status != Status::Approximate {
                SampleReason::Unresolved
            } else if !associated(&inputs.target_samples[row]) || !associated(&inputs.source_samples[donor]) {
                SampleReason::Protected(Protect::NoAssociation)
            } else if !lips_evidence(inputs, options.priority, row, donor) {
                SampleReason::Protected(Protect::NoPriorityEvidence)
            } else if !inputs.target_adjacent[row] || (row + 1 < n && !inputs.target_adjacent[row + 1]) {
                SampleReason::Protected(Protect::NoAdjacency)
            } else {
                SampleReason::Protected(Protect::NoCost)
            };
        }
        // ── C7 bounds and placement per maximal contiguous free block, from the original phases only,
        // independent of processing order. Adjacent free blocks with consecutive centres already share
        // their half-step boundary through the defaults; a jump larger than one leaves its gap.
        let mut i = 0;
        while i < len {
            if !free[i] {
                i += 1;
                continue;
            }
            let b0 = i;
            while i < len && free[i] {
                i += 1;
            }
            let k = i - b0;
            let row0 = start + b0;
            let row1 = start + i; // exclusive
            let mut lo = centre - 0.5;
            let mut hi = centre + 0.5;
            let mut lo_cause: Option<Protect> = None;
            let mut hi_cause: Option<Protect> = None;
            // Row neighbours inside the shot: locked or unchanged at the centre clamps that side to s.
            if row0 > t_lo && decisions[row0 - 1].phase == centre && refined[row0 - 1].is_none() {
                lo = centre;
            }
            if row1 < t_hi && decisions[row1].phase == centre && refined[row1].is_none() {
                hi = centre;
            }
            // Donor neighbours: native centre∓1 must be a genuine, same-shot, associated, unvetoed
            // table neighbour, or that side clamps to s.
            if donor > d_lo {
                let nb = donor - 1;
                if native[nb] != centre as i64 - 1 || !associated(&inputs.source_samples[nb]) {
                    lo = centre;
                    lo_cause = Some(Protect::NotNeighbour);
                } else if inputs.source_veto[nb] {
                    lo = centre;
                    lo_cause = Some(Protect::Veto);
                }
            } else {
                lo = centre;
                lo_cause = Some(Protect::NotNeighbour);
            }
            if donor + 1 < d_hi {
                let nb = donor + 1;
                if native[nb] != centre as i64 + 1 || !associated(&inputs.source_samples[nb]) {
                    hi = centre;
                    hi_cause = Some(Protect::NotNeighbour);
                } else if inputs.source_veto[nb] {
                    hi = centre;
                    hi_cause = Some(Protect::Veto);
                }
            } else {
                hi = centre;
                hi_cause = Some(Protect::NotNeighbour);
            }
            // A degenerate interval keeps s and records the constraint; the donor cause names why.
            let degenerate = lo == centre && hi == centre;
            let has_veto = lo_cause == Some(Protect::Veto) || hi_cause == Some(Protect::Veto);
            let has_not_neighbour =
                lo_cause == Some(Protect::NotNeighbour) || hi_cause == Some(Protect::NotNeighbour);
            let block_reason = if degenerate && has_veto {
                SampleReason::Protected(Protect::Veto)
            } else if degenerate && has_not_neighbour {
                SampleReason::Protected(Protect::NotNeighbour)
            } else {
                SampleReason::Refined
            };
            let kf = k as f64;
            let spanf = hi - lo;
            for (j, row) in (row0..row1).enumerate() {
                ops += 1;
                if ops >= CHECK_EVERY {
                    ops = 0;
                    if cancelled() {
                        return Err(AlignError::Cancelled);
                    }
                }
                if lo == hi {
                    // L == U == s: keep s, flag the constraint and store the reason with the row.
                    constrained[row] = true;
                    reasons[row] = block_reason;
                    continue;
                }
                let f = lo + spanf * ((2 * j + 1) as f64) / (2.0 * kf);
                if !(lo <= f && f <= hi && (f - centre).abs() <= 0.5) {
                    return Err(AlignError::Input(format!(
                        "the refinement interval of Target row {row} collapsed"
                    )));
                }
                refined[row] = Some(f);
                reasons[row] = block_reason;
            }
        }
    }

    // ── Pass C: emit exactly one resolved sample per row, in row order, with the non-decreasing final
    // phase check over each shot.
    let mut out: Vec<ResolvedSample> = Vec::with_capacity(n);
    let mut prev_phase = f64::NEG_INFINITY;
    let mut prev_shot: Option<usize> = None;
    for (row, d) in decisions.iter().enumerate() {
        ops += 1;
        if ops >= CHECK_EVERY {
            ops = 0;
            if cancelled() {
                return Err(AlignError::Cancelled);
            }
        }
        let shot = u32::try_from(d.shot)
            .map_err(|_| AlignError::Input("the shot index is out of range".into()))?;
        if d.hold {
            let h = hold_row.ok_or_else(|| {
                AlignError::Input("a held row exists without the hold anchor".to_string())
            })?;
            out.push(ResolvedSample {
                phase_bits: decisions[h].phase.to_bits(),
                shot,
                op: SampleOp::Hold {
                    active: u32::try_from(h)
                        .map_err(|_| AlignError::Input("the hold anchor row is out of range".into()))?,
                },
                reason: SampleReason::Held,
                constrained: false,
            });
            continue;
        }
        let phase = refined[row].unwrap_or(d.phase);
        if prev_shot == Some(d.shot) && phase < prev_phase {
            return Err(AlignError::Input(format!(
                "the refined phases decrease at Target row {row}"
            )));
        }
        prev_shot = Some(d.shot);
        prev_phase = phase;
        let op = resolve_op(inputs, phase, row, d.shot, &mut ops, cancelled)?;
        out.push(ResolvedSample {
            phase_bits: phase.to_bits(),
            shot,
            op,
            reason: reasons[row],
            constrained: constrained[row],
        });
    }
    if cancelled() {
        return Err(AlignError::Cancelled);
    }
    Ok(out)
}
