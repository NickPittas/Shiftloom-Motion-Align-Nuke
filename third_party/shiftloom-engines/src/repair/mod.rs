//! Exact repeat detection, motion attribution and repair decisions.
mod motion;
pub mod solve;

use std::sync::Arc;
use effectcraft_raster::{cuts, warp, Image};
use serde::{Deserialize, Serialize};
use crate::Res;
use crate::input::{AlphaState, FrameReader, PinFrame, Placement};

/// Detection knobs, carried in every decision record so a set is fully reproducible and the
/// engine can change underneath without invalidating decisions. Only `analysis_width` still
/// drives detection (the cut series' downscale); the motion-era knobs are retained purely for
/// legacy record compatibility and deserialization — new exact-only decisions never read them.
#[derive(Clone, Copy, Debug, PartialEq, Serialize, Deserialize)]
#[serde(default)]
pub struct DetectorParams {
    /// Width the analysis downscales to before measuring cut signatures (0 keeps the stored
    /// size).
    pub analysis_width: u32,
    /// Legacy: multiplier on the old adaptive step threshold. Retained for record compatibility.
    pub sensitivity: f32,
    /// Legacy: confidence floor of the old partial detector. Retained for record compatibility.
    pub floor: f32,
    /// Legacy: static-shot baseline of the old motion gating. Retained for record compatibility.
    pub baseline: f32,
    /// Legacy: motion-dip share of the old partial detector. Retained for record compatibility.
    pub dip: f32,
    /// Legacy: block-flow displacement threshold of the old motion gating. Retained for record
    /// compatibility.
    pub motion: f32,
    /// Legacy: neighbour window of the old local baselines. Retained for record compatibility.
    pub window: usize,
}

impl Default for DetectorParams {
    fn default() -> Self {
        Self {
            analysis_width: 480,
            sensitivity: 1.0,
            floor: 0.2,
            baseline: 0.3,
            dip: 0.2,
            motion: 0.5,
            window: 4,
        }
    }
}

/// Why a frame is redundant, and how strongly the repair should act on it.
#[derive(Clone, Copy, Debug, PartialEq, Serialize, Deserialize)]
pub enum Collapse {
    /// The stored routed channels, including alpha, are exactly equal to the immediately
    /// preceding stored frame — the zero absolute-difference test. The later ordinal of every
    /// exact adjacent pair, marked once regardless of motion, hold duration or cuts; the
    /// unambiguous full-synthesis repair target.
    Exact,
    /// Legacy only: the old motion-dip collapse, its confidence (0…1) still weighting the repair
    /// blend. New detection never creates one; saved records keep deserializing and blending it.
    Partial(f32),
}

/// One redundant frame.
#[derive(Clone, Copy, Debug, PartialEq, Serialize, Deserialize)]
pub struct Slot {
    /// Local ordinal of the redundant frame (graph frame `trim_start + ordinal`).
    pub ordinal: usize,
    pub collapse: Collapse,
}

/// Why a run cannot be repaired; the run is reported and left alone, never forced.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Serialize, Deserialize)]
pub enum Unrepairable {
    /// No retained frame precedes the group: nothing anchors the repair.
    NoAnchor,
    /// No distinct frame follows the group within the sequence.
    NoFollowingFrame,
    /// A cut falls inside the bracket `(anchor, next]`: the group's next distinct frame is across
    /// a shot change, which is never forced.
    CutInBracket(usize),
}

/// A contiguous run of redundant slots between the retained anchor and the next distinct frame.
/// Newly detected runs are exactly the admitted ones — interior, usable following donor, no cut
/// in the bracket — and always carry no reason; legacy records may carry runs with a reported
/// reason, which [`Decisions::effective`] keeps protecting.
#[derive(Clone, Debug, PartialEq, Serialize, Deserialize)]
pub struct Run {
    /// First redundant slot (local ordinal).
    pub start: usize,
    /// One past the last redundant slot (local ordinal, half-open).
    pub end: usize,
    /// The retained frame before the run (local ordinal); its picture anchors the repair.
    pub anchor: usize,
    /// The next distinct frame in the same shot (local ordinal), or `None` when the run reaches
    /// the last frame.
    pub next: Option<usize>,
    pub unrepairable: Option<Unrepairable>,
    /// Whether the span fits FFmpeg's checked size limits; an oversized run is admitted only
    /// under RIFE. Records saved without it read as fitting.
    #[serde(default = "default_true")]
    pub ffmpeg_span: bool,
    /// The original copy the run's motion attribution keeps (§1A). Valid only when
    /// `attribution` is present and the copy sits inside the run
    /// (`anchor <= retained < end.min(count)`); every other value — a legacy record, missing
    /// attribution, an out-of-range copy — reads as [`Run::valid_retained`]`::None`.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub retained: Option<usize>,
    /// The motion attribution that chose `retained`; absent for legacy records, which keep
    /// keep-first membership and are never guarded.
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub attribution: Option<Attribution>,
}

fn default_true() -> bool {
    true
}

/// Why a run's kept copy was chosen and how strongly (§1A): the motion attribution of the
/// detected repeat. `review` set flags the group for manual check ("check original"); it never
/// blocks repair and never changes membership.
#[derive(Clone, Copy, Debug, PartialEq, Serialize, Deserialize)]
pub struct Attribution {
    pub confidence: f32,
    pub review: Option<Review>,
}

/// The manual-check flags of an attributed run (§1C).
#[derive(Clone, Copy, Debug, PartialEq, Eq, Serialize, Deserialize)]
pub enum Review {
    /// The motion vote could not separate the copies.
    Ambiguous,
    /// Too little reliable motion evidence.
    Insufficient,
    /// The surrounding motion is a still picture.
    Stationary,
    /// A touching repeat: the surrounding holds decide, the motion cannot.
    AdjacentHold,
    /// The entry frame is unusable as entrance evidence.
    EntranceUnusable,
}

impl Run {
    /// Where slot `ordinal` sits between the anchors: `(ordinal − anchor) / (next − anchor)`, or
    /// `None` when the run has no following anchor or the ordinal is outside the bracket.
    #[allow(dead_code)] // consumed by the Frame Repair wiring (T4)
    pub fn phase(&self, ordinal: usize) -> Option<f32> {
        let next = self.next?;
        if ordinal < self.anchor || ordinal > next {
            return None;
        }
        Some((ordinal - self.anchor) as f32 / (next - self.anchor) as f32)
    }

    /// The kept copy this run's attribution chose, when it is valid: only an attributed run
    /// with a copy inside the run (`anchor <= retained < end.min(count)`) has one. Legacy
    /// records, missing attribution and out-of-range values read as `None`, so membership
    /// falls back to today's keep-first span.
    pub fn valid_retained(&self, count: usize) -> Option<usize> {
        let retained = self.retained?;
        self.attribution?;
        (self.anchor <= retained && retained < self.end.min(count)).then_some(retained)
    }

    /// The frames this run repairs: today's `start..end` span exactly when the kept copy is
    /// invalid or is the anchor itself (keep-first), otherwise the run's hold without the
    /// kept copy (§1A) — the donor brackets split around it as `[anchor, kept)` and
    /// `[kept+1, end)`.
    pub fn members(&self, count: usize) -> Vec<usize> {
        let end = self.end.min(count);
        let kept = self.valid_retained(count);
        let span: std::ops::Range<usize> = match kept {
            None => self.start..end,
            Some(k) if k == self.anchor => self.start..end,
            Some(_) => self.anchor..end,
        };
        match kept {
            Some(k) if k != self.anchor => span.into_iter().filter(|&o| o != k).collect(),
            _ => span.collect(),
        }
    }

    /// The held span of the run — the anchor through the last member, the full repeat
    /// including its first copy. Legacy (unattributed) runs hold exactly their span.
    pub fn hold(&self, count: usize) -> std::ops::Range<usize> {
        let end = self.end.min(count);
        if self.attribution.is_some() {
            self.anchor..end
        } else {
            self.start..end
        }
    }
}

/// What repair does with a frame under a decision set.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Serialize, Deserialize)]
pub enum State {
    /// Redundant: synthesise (repair) it.
    Repair,
    /// Distinct: keep it as stored.
    Keep,
}

/// A forced decision over a range.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Serialize, Deserialize)]
pub enum Forced {
    /// Force the frames into the repair (treat them as redundant).
    Force,
    /// Exclude the frames from the repair (treat them as distinct), even if detection flagged
    /// them.
    Exclude,
}

/// One force/exclude range, per frame, run or range; a manual selection carries `manual`.
#[derive(Clone, Copy, Debug, PartialEq, Serialize, Deserialize)]
pub struct Override {
    /// Half-open local-ordinal range.
    pub start: usize,
    pub end: usize,
    pub forced: Forced,
    /// True when the user selected these frames; false when a tool set them.
    pub manual: bool,
}

/// A repairable group of contiguous slots with its anchors, as [`Decisions::effective`]
/// resolves it.
#[derive(Clone, Copy, Debug, PartialEq)]
#[allow(dead_code)] // consumed by the Frame Repair wiring (T4)
pub struct Bracket {
    /// Half-open local-ordinal range of the group's slots.
    pub start: usize,
    pub end: usize,
    /// The nearest retained frame before the group (A).
    pub anchor: usize,
    /// The nearest following frame closing the group (B); no cut falls in `(anchor, next]`.
    pub next: usize,
}

impl Bracket {
    /// Where slot `ordinal` of the group sits between the anchors: `(ordinal − anchor) / (next − anchor)`.
    #[allow(dead_code)] // consumed by the Frame Repair wiring (T4)
    pub fn phase(&self, ordinal: usize) -> f32 {
        let span = (self.next - self.anchor) as f32;
        (ordinal.saturating_sub(self.anchor) as f32 / span).clamp(0.0, 1.0)
    }
}

/// A range left unrepaired, with the reason.
#[derive(Clone, Copy, Debug, PartialEq)]
#[allow(dead_code)] // consumed by the Frame Repair wiring (T4)
pub struct Blocked {
    /// Half-open local-ordinal range.
    pub start: usize,
    pub end: usize,
    pub reason: Unrepairable,
    /// True for a detected flag left unresolved: export protection retains it until the frames
    /// are repaired or explicitly excluded. False for a forced group that could not be bracketed.
    pub automatic: bool,
}

/// What [`Decisions::effective`] resolves to: the final per-frame states, the repairable
/// groups with their anchors, and every range left unrepaired with its reason.
#[derive(Clone, Debug, PartialEq)]
#[allow(dead_code)] // consumed by the Frame Repair wiring (T4)
pub struct Effective {
    /// Final state per frame; the `Repair` frames are what the repair synthesises.
    pub states: Vec<State>,
    /// Repairable groups with anchors; a slot `i` sits at phase `(i − anchor) / (next − anchor)`.
    pub brackets: Vec<Bracket>,
    /// Ranges left unrepaired, ordered by start.
    pub blocked: Vec<Blocked>,
}


#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum EngineChoice { Ffmpeg, RifeCpu, RifeCuda }

/// Borrowed record contents, without project identity or persistence.
pub struct Decisions<'a> {
    pub count: usize,
    pub runs: &'a [Run],
    pub cuts: &'a [usize],
    pub slots: &'a [Slot],
    pub overrides: &'a [Override],
}

impl<'a> Decisions<'a> {
    /// The attributed holds left with no kept copy under `eff`: runs whose every held
    /// ordinal resolved to `Repair` (§1D). Only attributed runs are guarded; legacy runs and
    /// bare matches never are. Cost O(count).
    pub fn orphaned_holds(&self, eff: &Effective) -> Vec<(usize, usize)> {
        self.runs
            .iter()
            .filter(|run| run.attribution.is_some())
            .filter_map(|run| {
                let hold = run.hold(self.count);
                (hold.start < hold.end && hold.clone().all(|ordinal| eff.states.get(ordinal) == Some(&State::Repair)))
                    .then_some((hold.start, hold.end))
            })
            .collect()
    }

    /// The detected runs that count under `engine`: legacy reported runs always, runs within
    /// FFmpeg's size limits always, and oversized runs only under RIFE.
    pub fn admitted_runs(&self, engine: Option<EngineChoice>) -> impl Iterator<Item = &'a Run> + use<'a> {
        let rife = matches!(engine, Some(EngineChoice::RifeCuda | EngineChoice::RifeCpu));
        self.runs.iter().filter(move |run| run.unrepairable.is_some() || run.ffmpeg_span || rife)
    }

    /// Resolve the decision set into the final per-frame states, the repairable groups with their
    /// anchors and every range left unrepaired. No frame is read: this is pure decision math over
    /// the record. Detected repairable runs mark their slots; overrides are enforced here, not
    /// only in the UI — later edits win per ordinal, an excluded frame always passes through, and
    /// contiguous forced slots adjoining detected repairs join one bracket. A group with no
    /// preceding frame (NoAnchor), no following frame, or a cut inside `(anchor, next]` is kept
    /// with its reason, never repaired. Detected flags left unrepaired and not excluded stay
    /// unresolved: export protection retains them until repaired or explicitly excluded.
    ///
    /// Decisions are per ordinal; whether a forced or bracketed frame is pixel-distinct from its
    /// anchors is not re-checked here — detection establishes it, or a manual force assumes it.
    ///
    /// Only the runs admitted under `engine` count ([`Self::admitted_runs`]).
    #[allow(dead_code)] // consumed by the Frame Repair wiring (T4)
    pub fn effective(&self, engine: Option<EngineChoice>) -> Effective {
        let count = self.count;
        // Overrides, later edits win per ordinal; bounds clamp so a malformed record can never
        // force past the clip.
        let mut forced: Vec<Option<Forced>> = vec![None; count];
        for ov in self.overrides {
            for ordinal in ov.start..ov.end.min(count) {
                forced[ordinal] = Some(ov.forced);
            }
        }
        let mut detected = vec![false; count];
        for run in self.admitted_runs(engine) {
            for ordinal in run.members(count) {
                detected[ordinal] = true;
            }
        }
        let mut states = vec![State::Keep; count];
        for run in self.admitted_runs(engine) {
            if run.unrepairable.is_none() {
                for ordinal in run.members(count) {
                    states[ordinal] = State::Repair;
                }
            }
        }
        for (ordinal, forced) in forced.iter().enumerate() {
            if let Some(forced) = forced {
                states[ordinal] = match forced {
                    Forced::Force => State::Repair,
                    Forced::Exclude => State::Keep,
                };
            }
        }
        // Group the contiguous repair slots — forced and detected together — into brackets.
        let mut brackets = Vec::new();
        let mut blocked = Vec::new();
        let mut i = 0;
        while i < count {
            if states[i] != State::Repair {
                i += 1;
                continue;
            }
            let mut j = i;
            while j + 1 < count && states[j + 1] == State::Repair {
                j += 1;
            }
            let reason = match (i.checked_sub(1), (j + 1 < count).then_some(j + 1)) {
                (None, _) => Some(Unrepairable::NoAnchor),
                (_, None) => Some(Unrepairable::NoFollowingFrame),
                (Some(anchor), Some(next)) => {
                    self.cuts.iter().copied().find(|&c| c > anchor && c <= next).map(Unrepairable::CutInBracket)
                }
            };
            match reason {
                None => brackets.push(Bracket { start: i, end: j + 1, anchor: i - 1, next: j + 1 }),
                Some(reason) => {
                    let automatic = detected[i..=j].iter().any(|&flag| flag);
                    for ordinal in i..=j {
                        states[ordinal] = State::Keep;
                    }
                    blocked.push(Blocked { start: i, end: j + 1, reason, automatic });
                }
            }
            i = j + 1;
        }
        // Detected flags left unrepaired and not excluded stay unresolved; an explicit exclusion
        // resolves them out of the report.
        for run in self.admitted_runs(engine) {
            let Some(reason) = run.unrepairable else {
                continue;
            };
            // The same unresolved scan over the run's members: legacy runs keep today's
            // contiguous `start..end` walk exactly; an attributed run scans its hold minus
            // its kept copy.
            let members = run.members(count);
            let mut i = 0;
            while i < members.len() {
                let ordinal = members[i];
                if forced[ordinal].is_none() && states[ordinal] == State::Keep {
                    let mut j = i + 1;
                    while j < members.len()
                        && members[j] == members[j - 1] + 1
                        && forced[members[j]].is_none()
                        && states[members[j]] == State::Keep
                    {
                        j += 1;
                    }
                    blocked.push(Blocked { start: ordinal, end: members[j - 1] + 1, reason, automatic: true });
                    i = j;
                } else {
                    i += 1;
                }
            }
        }
        blocked.sort_by_key(|b| (b.start, b.end));
        Effective { states, brackets, blocked }
    }
}

/// What one [`analyse`] run observed: the detected slots and runs, the mapped cuts and the
/// identity of the sequence.
pub struct Analysis {
    /// The analyzed upstream identity (`FrameReader::stored_signature`), stable across reopen.
    pub upstream: u64,
    pub trim_start: i64,
    pub count: usize,
    pub fps: (i64, i64),
    pub params: DetectorParams,
    /// Always `0.0` for new exact-only decisions; legacy sets carry their adaptive threshold.
    pub threshold: f32,
    /// Frames that start a new shot, mapped from the compact cut series to local ordinals.
    pub cuts: Vec<usize>,
    /// Exact repeated frames in ordinal order, one per matched adjacent pair.
    pub slots: Vec<Slot>,
    /// Admitted contiguous exact chains with anchors; unadmitted groups stay bare slots.
    pub runs: Vec<Run>,
}

/// Detect exact repeats and use surrounding motion to attribute the original copy.
/// Keeps the previous stored frame, compact signatures and downscaled evidence.
/// Call off the UI thread. The caller supplies cancellation, progress and the
/// selected FFmpeg runtime's size check.
pub fn analyse(
    pin: &dyn FrameReader,
    params: &DetectorParams,
    cancel: &dyn Fn() -> bool,
    progress: &dyn Fn(usize, usize),
    checked_interpolation_size: &dyn Fn(u32, u32, usize) -> Res<usize>,
) -> Res<Analysis> {
    let len = pin.len();
    if len == 0 {
        return Err("the trimmed clip has no frames".into());
    }
    let (trim, fps) = (pin.trim(), pin.fps());
    // The project-stored identity: fail before doing the work if it cannot be computed.
    let upstream = pin.stored_signature()?;
    // Streaming state: the previous frame's stored picture and alpha (exact equality), its
    // signature (the compact cut series) and whether it was an exact repeat (the closing exit
    // evidence of the chain that ends with it).
    let mut prev: Option<(Arc<Image>, AlphaState)> = None;
    let mut prev_sig: Option<cuts::Signature> = None;
    let mut prev_exact = false;
    let mut prev_finite = true;
    let mut capture = motion::Capture::default();
    let mut geom: Option<(u32, u32, Placement)> = None;
    let mut slots: Vec<Slot> = Vec::new();
    // The compact cut series: the frame-0 sentinel plus one measured step per non-exact
    // transition, each mapped to its original later ordinal. Exact repeats are the only omitted
    // steps, so structural zeros never depress the neighbourhood median `cuts::detect` takes;
    // a genuine non-exact transition whose downscaled metric happens to be zero stays.
    let mut compact_steps: Vec<f32> = vec![0.0];
    let mut compact_ordinals: Vec<usize> = vec![0];
    // The exit evidence of each exact chain, indexed by its last slot's ordinal, measured once
    // at the closing transition between the two pictures already read (no second read).
    let mut exit_evidence: Vec<Option<ExitEvidence>> = vec![None; len];

    for ordinal in 0..len {
        if cancel() {
            return Err("the frame repair analysis was cancelled".into());
        }
        let frame = pin.stored_frame(ordinal).map_err(|error| format!("frame {ordinal}: {error}"))?;
        // Explicit geometry equality: every frame sits at the same window, or the sequence is not
        // one comparable picture and the analysis stops.
        let here = (frame.image.width, frame.image.height, frame.placement);
        match geom {
            None => geom = Some(here),
            Some((w, h, p)) if (w, h) == (here.0, here.1) && p == here.2 => {}
            Some((w, h, p)) => {
                return Err(format!(
                    "frame {ordinal} changes the picture geometry ({}x{} at {:?}, expected {}x{} at {:?})",
                    here.0, here.1, here.2.origin, w, h, p.origin
                ));
            }
        }
        let duplicate = match &prev {
            Some((image, alpha)) => exact_duplicate(image, *alpha, &frame),
            None => false,
        };
        if duplicate {
            // The later ordinal of an exact adjacent pair, marked once — regardless of motion,
            // hold duration or cuts. Identical pixels produce an identical signature, so the
            // previous signature is reused; that reuse is valid for exact equality only.
            if !prev_exact {
                let left_adjacent = ordinal >= 2 && slots.last().is_some_and(|s| s.ordinal == ordinal - 2);
                capture.open(ordinal - 1, left_adjacent);
            }
            slots.push(Slot { ordinal, collapse: Collapse::Exact });
            prev_exact = true;
            prev = Some((frame.image, frame.alpha));
            progress(ordinal, len);
            continue;
        }
        // A non-exact transition, measured between the two pictures already held. It is also the
        // closing exit evidence of the exact chain that ended with the previous frame.
        let finite = is_finite(&frame.image);
        let transition = prev.as_ref().map(|(image, alpha)| motion::TransitionEvidence {
            finite_prev: prev_finite,
            finite_cur: finite,
            alpha_prev: *alpha,
            alpha_cur: frame.alpha,
            rgb_diff: rgb_differs(image, &frame.image),
        });
        if prev_exact {
            if let Some(t) = &transition {
                exit_evidence[ordinal - 1] = Some(ExitEvidence {
                    finite: t.finite_prev && t.finite_cur,
                    alpha_match: t.alpha_prev == t.alpha_cur,
                    rgb_diff: t.rgb_diff,
                });
            }
        }
        prev_exact = false;
        prev_finite = finite;
        let small = Arc::new(analysis_image(&frame, params.analysis_width));
        let sig = cuts::signature(&small);
        if let Some(previous) = prev_sig.as_ref() {
            compact_steps.push(cuts::dissimilarity(previous, &sig));
            compact_ordinals.push(ordinal);
        }
        prev = Some((frame.image, frame.alpha));
        prev_sig = Some(sig);
        capture.frame(ordinal, small, transition, cancel)?;
        progress(ordinal, len);
    }
    capture.finish(cancel)?;

    // Cuts for the repair boundaries only: `cuts::detect` over the compact series with its
    // defaults, its indices mapped back through the ordinal map before any bracket or
    // persistence. With no non-exact transitions there are no cuts.
    let cuts = if compact_ordinals.len() > 1 {
        cuts::detect(&compact_steps, &cuts::CutOpts::default())
            .into_iter()
            .filter_map(|index| compact_ordinals.get(index).copied())
            .collect()
    } else {
        Vec::new()
    };
    // The sequence geometry every frame shares (checked above), for the engine's size admission.
    let (width, height) = match geom {
        Some((w, h, _)) => (w, h),
        // Unreachable: the clip has at least one frame, so frame 0 learned the geometry.
        None => return Err("the frame repair analysis read no frames".into()),
    };
    // The first frame of the shot containing `ordinal`: the latest cut at or before it, or the
    // trim's first frame when no cut precedes it. `cuts` ascends.
    let shot_first = |ordinal: usize| {
        let after = cuts.partition_point(|&cut| cut <= ordinal);
        if after == 0 { 0 } else { cuts[after - 1] }
    };

    // Maximal adjacent exact chains become runs under the approved repair policy only when the
    // whole group is supported: an interior chain (its anchor after the shot's first frame), a
    // following distinct donor measured usable at the closing transition (finite, matching alpha
    // state, differing RGB) and no cut in `(anchor, next]`. Every other group — leading,
    // trailing, cut-crossing or donor-less — stays bare slots: kept, visible, passed through
    // unchanged, never an automatic blocked range and never an export failure. Existing saved
    // blocked groups keep their protection in [`Decisions::effective`]. Whether the span
    // fits FFmpeg's size limits is recorded on the run, not used to drop it.
    let mut runs = Vec::new();
    let mut i = 0;
    let mut chains = 0usize;
    while i < slots.len() {
        if chains % 1024 == 0 && cancel() {
            return Err("the frame repair analysis was cancelled".into());
        }
        chains += 1;
        let mut j = i;
        while j + 1 < slots.len() && slots[j + 1].ordinal == slots[j].ordinal + 1 {
            j += 1;
        }
        let (start, end) = (slots[i].ordinal, slots[j].ordinal);
        let mut run = bracket(&cuts, len, start, end);
        let admitted = match run.next {
            Some(_) if run.unrepairable.is_none() => {
                run.anchor > shot_first(start)
                    && exit_evidence[end].is_some_and(|e| e.finite && e.alpha_match && e.rgb_diff)
            }
            _ => false,
        };
        if admitted {
            run.ffmpeg_span = run.next.is_some_and(|next| {
                checked_interpolation_size(width, height, next - run.anchor).is_ok()
            });
            // A repeat touching this one on either side: the holds decide, the motion cannot.
            let left_adjacent = i > 0 && slots[i - 1].ordinal + 1 == run.anchor;
            let right_adjacent = slots.get(j + 1).is_some_and(|slot| slot.ordinal == end + 2);
            let (retained, attribution) =
                capture.attribute(run.anchor, end, left_adjacent || right_adjacent, shot_first);
            run.retained = Some(retained);
            run.attribution = Some(attribution);
            runs.push(run);
        }
        i = j + 1;
    }
    if cancel() {
        return Err("the frame repair analysis was cancelled".into());
    }

    Ok(Analysis {
        upstream,
        trim_start: trim.start,
        count: len,
        fps,
        params: *params,
        // New exact-only decisions carry no adaptive threshold; the field survives for legacy
        // records and the decision-set schema.
        threshold: 0.0,
        cuts,
        slots,
        runs,
    })
}

/// The exit evidence of one maximal exact chain, measured once at its closing transition — the
/// chain's last frame against the first frame after it — between the two pictures the stream has
/// already read. No second read: the chain's last exact copy equals its anchor, so this pair is
/// the anchor pair.
#[derive(Clone, Copy, Debug)]
struct ExitEvidence {
    /// Every routed component of both pictures is finite.
    finite: bool,
    /// Both pictures carry the same alpha state.
    alpha_match: bool,
    /// The pictures differ in at least one RGB component: a real distinct donor.
    rgb_diff: bool,
}

/// True when every routed component of the picture is finite.
fn is_finite(image: &Image) -> bool {
    image.data.iter().all(|p| p.iter().all(|v| v.is_finite()))
}

/// True when the two pictures differ in at least one RGB component (NaN never compares equal, so
/// a non-finite sample counts as differing).
fn rgb_differs(a: &Image, b: &Image) -> bool {
    a.data.iter().zip(b.data.iter()).any(|(p, q)| p[0] != q[0] || p[1] != q[1] || p[2] != q[2])
}

/// Exact duplicate equality on the original stored routed channels, including alpha: same alpha
/// state, same dimensions, same data length and every pixel equal with all components finite —
/// the zero absolute-difference test, the native equivalent of FFmpeg `tblend absdiff=0`. f32
/// equality: NaN never compares equal, so noise is never called a duplicate.
fn exact_duplicate(prev: &Image, prev_alpha: AlphaState, frame: &PinFrame) -> bool {
    prev_alpha == frame.alpha
        && prev.width == frame.image.width
        && prev.height == frame.image.height
        && prev.data.len() == frame.image.data.len()
        && prev.data.iter().zip(frame.image.data.iter()).all(|(p, q)| {
            p.iter().all(|v| v.is_finite()) && q.iter().all(|v| v.is_finite()) && p == q
        })
}

/// The frame as the cut series sees it: the alpha state resolved like the comp's frame-float
/// route (straight colour multiplied by its own alpha, a picture without alpha fully covered),
/// then downscaled to the analysis width. Repair boundaries only.
fn analysis_image(frame: &PinFrame, width: u32) -> Image {
    let img = frame.image.as_ref();
    let mut src = Image::new(img.width, img.height);
    match frame.alpha {
        // A picture without alpha is fully covered; its stored alpha is not meaningful.
        AlphaState::None => {
            for (i, p) in img.data.iter().enumerate() {
                src.data[i] = [p[0], p[1], p[2], 1.0];
            }
        }
        AlphaState::Straight => {
            for (i, p) in img.data.iter().enumerate() {
                src.data[i] = [p[0] * p[3], p[1] * p[3], p[2] * p[3], p[3]];
            }
        }
        AlphaState::Premultiplied => src.data.clone_from_slice(&img.data),
    }
    if width == 0 || width >= img.width || img.width == 0 {
        return src;
    }
    let height = ((width as f64 * img.height as f64 / img.width as f64).round() as u32).max(1);
    warp::resample(&src, width, height)
}

/// Bracket a contiguous redundant run: the retained frame before it anchors it, the next distinct
/// frame of the same shot closes it. A run with no following distinct frame, or a bracket that
/// crosses a cut, is reported unrepairable — never forced.
fn bracket(cuts: &[usize], len: usize, start: usize, end: usize) -> Run {
    // Slot 0 is never redundant, so a retained frame always precedes the run.
    let anchor = start - 1;
    let next = (end + 1 < len).then_some(end + 1);
    let unrepairable = match next {
        None => Some(Unrepairable::NoFollowingFrame),
        Some(n) => cuts.iter().copied().find(|&c| c > anchor && c <= n).map(Unrepairable::CutInBracket),
    };
    Run { start, end: end + 1, anchor, next, unrepairable, ffmpeg_span: true, retained: None, attribution: None }
}
