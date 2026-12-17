//! Sequential repair over one frozen input. The caller owns backend setup and delivery.
use std::sync::Arc;
use std::sync::atomic::{AtomicBool, Ordering};
use effectcraft_raster::Image;

use super::{Blocked, Bracket, Collapse, Decisions, Effective, EngineChoice, Forced, State};
use crate::Res;
use crate::input::{AlphaState, FrameReader, PinFrame};

/// Which of the decision set's repairable slots the solve synthesises. A refill after a reopen or
/// an eviction is a new solve over a subset; the selection is validated against the resolved
/// decision set, and a slot outside a repairable bracket is a named error, never skipped.
#[derive(Clone, Debug)]
pub enum Selection {
    /// Every repairable slot of the resolved decision set.
    All,
    /// Explicit local ordinals; each must be a repairable slot.
    Ordinals(Vec<usize>),
    /// Indices into the resolved repairable brackets; each contributes all of its slots.
    Brackets(Vec<usize>),
}

/// A bracket the solve did not synthesize, named: an anchor that could not be read, anchors that
/// differ in geometry or placement, or anchors that are pixel-identical. Reported, never retried
/// with another engine and never synthesized around silently.
pub struct Unresolved {
    /// The bracket's half-open local-ordinal range.
    pub start: usize,
    pub end: usize,
    pub reason: String,
}

#[derive(Debug)]
pub enum RepairError {
    /// The run was cancelled; no result is published for it.
    Cancelled,
    /// The pin, the decisions, the selection or their identity is invalid.
    Input(String),
    /// The selected engine failed (runtime, limits, subprocess, protocol); never a fallback.
    Engine(String),
    /// The delivery target refused or failed, or the solved pictures could not be saved.
    Sink(String),
}

impl std::fmt::Display for RepairError {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        match self {
            Self::Cancelled => f.write_str("Frame repair cancelled"),
            Self::Input(message) | Self::Engine(message) | Self::Sink(message) => f.write_str(message),
        }
    }
}

pub struct Outcome {
    pub solved: Vec<usize>,
    pub selected: Vec<usize>,
    pub unresolved: Vec<Unresolved>,
    pub blocked: Vec<Blocked>,
}

pub struct Delivery {
    pub ordinal: usize,
    pub anchor: usize,
    pub next: usize,
    pub image: Arc<Image>,
    pub blend: f32,
}

pub trait Session {
    fn interpolate(&mut self, a: &Image, b: &Image, phase: f64, cancel: &AtomicBool) -> Res<Image>;
    fn shutdown(self) -> Res<()>;
}

pub enum Backend<'job, S> {
    Ffmpeg(Box<dyn FnMut(&Image, &Image, usize, &AtomicBool) -> Res<Vec<Image>> + 'job>),
    Rife(S),
}

/// The caller verifies the frozen input identity against the decision record before entering.
#[allow(clippy::too_many_arguments)]
pub fn solve<'job, S: Session>(
    pin: &dyn FrameReader, decisions: &Decisions<'_>, engine: EngineChoice, selection: &Selection,
    cancel: &AtomicBool, prepare: impl FnOnce() -> Result<Backend<'job, S>, RepairError>,
    progress: impl Fn(f32), deliver: impl Fn(Delivery, &AtomicBool) -> Res<()>,
) -> Result<Outcome, RepairError> {
    let cancelled = || cancel.load(Ordering::SeqCst);
    let effective = decisions.effective(Some(engine));
    let selected = select(&effective, selection)?;
    let weights = blend_weights(decisions);
    // One work item per touched bracket, in bracket order.
    let mut work: Vec<(Bracket, Vec<usize>)> = Vec::new();
    for bracket in &effective.brackets {
        if cancelled() {
            return Err(RepairError::Cancelled);
        }
        // Selection is sorted and unique. Do not rescan it for every bracket.
        let first = selected.partition_point(|&o| o < bracket.start);
        let last = selected.partition_point(|&o| o < bracket.end);
        let ordinals = selected[first..last].to_vec();
        if !ordinals.is_empty() {
            work.push((*bracket, ordinals));
        }
    }
    if work.is_empty() {
        return Err(RepairError::Input("the repair selection matches no repairable bracket".into()));
    }
    // The engine, resolved before any frame is read: a missing engine or runtime is terminal,
    // never a reason to fall back to the other one.
    let mut backend = prepare()?;
    match (&backend, engine) {
        (Backend::Ffmpeg(_), EngineChoice::Ffmpeg)
        | (Backend::Rife(_), EngineChoice::RifeCpu | EngineChoice::RifeCuda) => {}
        _ => return Err(RepairError::Engine("prepared backend differs from the selected engine".into())),
    }
    progress(0.0);
    let mut solved = Vec::new();
    let mut unresolved = Vec::new();
    let total = work.len();
    for (done, (bracket, ordinals)) in work.iter().enumerate() {
        if cancelled() {
            return Err(RepairError::Cancelled);
        }
        let step = || progress((done + 1) as f32 / total as f32);
        let anchors = match read_anchors(pin, bracket) {
            Ok(pair) => pair,
            Err(reason) => {
                if cancelled() { return Err(RepairError::Cancelled); }
                unresolved.push(Unresolved { start: bracket.start, end: bracket.end, reason });
                step();
                continue;
            }
        };
        let (anchor, next) = anchors;
        // Equal native geometry, placement and actually distinct anchor pixels — or the bracket is
        // named unresolved, never synthesized around silently.
        let (ai, bi) = (&anchor.image, &next.image);
        if ai.width != bi.width || ai.height != bi.height || anchor.placement != next.placement {
            unresolved.push(Unresolved {
                start: bracket.start,
                end: bracket.end,
                reason: format!(
                    "the bracket's anchors differ in geometry or placement ({}x{} at {:?} and {}x{} at {:?})",
                    ai.width, ai.height, anchor.placement.origin, bi.width, bi.height, next.placement.origin
                ),
            });
            step();
            continue;
        }
        if ai.data.iter().zip(bi.data.iter()).all(|(p, q)| p == q) {
            unresolved.push(Unresolved {
                start: bracket.start,
                end: bracket.end,
                reason: format!(
                    "the bracket's anchors ({} and {}) are pixel-identical; there is nothing to interpolate between them",
                    bracket.anchor, bracket.next
                ),
            });
            step();
            continue;
        }
        // Straight linear RGB for the engines, zero-alpha safe; both return opaque straight RGB.
        let ra = straight_rgb(&anchor.image, anchor.alpha);
        let rb = straight_rgb(&next.image, next.alpha);
        let span = bracket.next - bracket.anchor;
        let named = |e: String| {
            RepairError::Engine(format!("bracket {}–{} (anchors {}→{}): {e}", bracket.start, bracket.end, bracket.anchor, bracket.next))
        };
        match &mut backend {
            Backend::Ffmpeg(interpolate) => {
                // One call per bracket; the returned pictures are the interior frames at output
                // index `ordinal − anchor − 1`.
                let frames = interpolate(&ra, &rb, span, cancel).map_err(named)?;
                for &ordinal in ordinals {
                    if cancelled() {
                        return Err(RepairError::Cancelled);
                    }
                    let at = ordinal - bracket.anchor - 1;
                    let image = frames.get(at).ok_or_else(|| {
                        named(format!("the FFmpeg pipe returned {} frames for the span {span}; frame {ordinal} is out of range", frames.len()))
                    })?;
                    deliver_one(&deliver, cancel, &weights, bracket, ordinal, image.clone())?;
                }
            }
            Backend::Rife(session) => {
                // One session for the whole solve, reused strictly sequentially; one interior
                // picture per selected ordinal at its bracket phase.
                for &ordinal in ordinals {
                    if cancelled() {
                        return Err(RepairError::Cancelled);
                    }
                    let image = session.interpolate(&ra, &rb, f64::from(bracket.phase(ordinal)), cancel).map_err(named)?;
                    deliver_one(&deliver, cancel, &weights, bracket, ordinal, image)?;
                }
            }
        }
        solved.extend_from_slice(ordinals);
        step();
    }
    if cancelled() { return Err(RepairError::Cancelled); }
    if let Backend::Rife(session) = backend {
        session.shutdown().map_err(RepairError::Engine)?;
    }
    Ok(Outcome { solved, selected, unresolved, blocked: effective.blocked })
}

/// The selected local ordinals, sorted and deduplicated, each validated as a repairable slot of
/// the resolved decision set.
fn select(effective: &Effective, selection: &Selection) -> Result<Vec<usize>, RepairError> {
    let count = effective.states.len();
    let mut selected: Vec<usize> = match selection {
        Selection::All => (0..count).filter(|&i| effective.states[i] == State::Repair).collect(),
        Selection::Ordinals(list) => {
            for &o in list {
                if o >= count || effective.states[o] != State::Repair {
                    return Err(RepairError::Input(format!("frame {o} is not a repairable slot of the decision set")));
                }
            }
            list.clone()
        }
        Selection::Brackets(list) => {
            let mut v = Vec::new();
            for &b in list {
                let bracket = effective.brackets.get(b).ok_or_else(|| {
                    RepairError::Input(format!(
                        "bracket {b} does not exist; the decision set resolves {} repairable brackets", effective.brackets.len()
                    ))
                })?;
                v.extend(bracket.start..bracket.end);
            }
            v
        }
    };
    selected.sort_unstable();
    selected.dedup();
    if selected.is_empty() {
        return Err(RepairError::Input("the repair selection is empty".into()));
    }
    Ok(selected)
}

/// The exact T5 blend weight per local ordinal: an `Exact` collapse or a forced range is the full
/// synthesis (1.0); a `Partial(c)` collapse blends `c·synth + (1−c)·original`. Later edits win per
/// ordinal, the way [`Decisions::effective`] resolves them.
pub fn blend_weights(decisions: &Decisions<'_>) -> Vec<f32> {
    let count = decisions.count;
    let mut forced: Vec<Option<Forced>> = vec![None; count];
    for ov in decisions.overrides {
        for ordinal in ov.start..ov.end.min(count) {
            forced[ordinal] = Some(ov.forced);
        }
    }
    let mut collapse = vec![None; count];
    for slot in decisions.slots {
        if slot.ordinal < count {
            collapse[slot.ordinal] = Some(slot.collapse);
        }
    }
    (0..count)
        .map(|i| match (forced[i], collapse[i]) {
            (Some(Forced::Force), _) | (_, Some(Collapse::Exact)) => 1.0,
            (_, Some(Collapse::Partial(c))) => c.clamp(0.0, 1.0),
            // A repair slot always carries a collapse or a force; this default never reaches a delivery.
            _ => 1.0,
        })
        .collect()
}

/// Both anchor frames of a bracket as stored, or the named reason the bracket cannot be read.
fn read_anchors(pin: &dyn FrameReader, bracket: &Bracket) -> Result<(PinFrame, PinFrame), String> {
    let anchor = pin
        .stored_frame(bracket.anchor)
        .map_err(|e| format!("the anchor frame {} could not be read: {e}", bracket.anchor))?;
    let next = pin
        .stored_frame(bracket.next)
        .map_err(|e| format!("the next frame {} could not be read: {e}", bracket.next))?;
    Ok((anchor, next))
}

/// One stored pin frame as the engines' input: straight linear RGB, zero-alpha safe. Associated
/// (premultiplied) pictures are unpremultiplied; a zero or non-finite alpha carries no colour
/// claim and becomes black. The engines ignore the alpha channel; it is set to 1.0 so the picture
/// reads as the opaque straight RGB they hand back.
fn straight_rgb(image: &Image, alpha: AlphaState) -> Image {
    let mut out = Image::new(image.width, image.height);
    for (i, p) in image.data.iter().enumerate() {
        out.data[i] = match alpha {
            AlphaState::Premultiplied if p[3].is_finite() && p[3] > 0.0 => [p[0] / p[3], p[1] / p[3], p[2] / p[3], 1.0],
            AlphaState::Premultiplied => [0.0, 0.0, 0.0, 1.0],
            _ => [p[0], p[1], p[2], 1.0],
        };
    }
    out
}

/// Hand one synthesised frame to the delivery callback; its refusal (backpressure) stops the job.
fn deliver_one(
    deliver: &impl Fn(Delivery, &AtomicBool) -> Res<()>, cancel: &AtomicBool,
    weights: &[f32],
    bracket: &Bracket, ordinal: usize, image: Image,
) -> Result<(), RepairError> {
    let frame = Delivery {
        ordinal,
        anchor: bracket.anchor,
        next: bracket.next,
        image: Arc::new(image),
        blend: weights[ordinal],
    };
    deliver(frame, cancel).map_err(|e| RepairError::Sink(format!("the repair delivery rejected frame {ordinal}: {e}")))
}
