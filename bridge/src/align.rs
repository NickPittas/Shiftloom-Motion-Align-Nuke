use super::*;
use shiftloom_engines::{
    align::{
        features::{self, Priority, Sample},
        input::*,
        timing::*,
    },
    input::Placement,
};
use std::{collections::BTreeMap, ffi::c_void};
fn classify(category: &Category, e: shiftloom_engines::align::AlignError) -> String {
    use shiftloom_engines::align::AlignError::*;
    category.set(match &e {
        Input(_) => Failure::Input,
        Matcher(_) => Failure::Engine,
        Cancelled => Failure::Cancelled,
    });
    e.to_string()
}
fn copy_buffer<T: Copy>(values: &[T], category: &Category) -> Res<Vec<T>> {
    let mut out = reserved(values.len(), category)?;
    out.extend_from_slice(values);
    Ok(out)
}
type Ptr = *mut c_void;
#[repr(C)]
struct Score {
    name: *const u8,
    length: u64,
    value: f32,
}
#[repr(C)]
struct Face {
    xyz: [[f32; 3]; 478],
    matrix: [[f32; 4]; 4],
    scores: [Score; 52],
}
#[repr(C)]
pub struct Measure {
    graph: i64,
    seq: u64,
    index: u64,
    rgb: *const u8,
    valid: *const u8,
    mask: *const f32,
    faces: *const Face,
    rgb_size: u64,
    valid_size: u64,
    mask_size: u64,
    face_count: u64,
    width: u32,
    height: u32,
    stream: u8,
    available: u8,
}
#[repr(C)]
#[derive(Default)]
struct WireChannel {
    indices: [u32; 4],
    gaps: [f32; 2],
    present: [u8; 6],
}
#[repr(C)]
#[derive(Default)]
struct Row {
    graph: i64,
    native: i64,
    frame: i64,
    phase: u64,
    sample_phase: u64,
    fraction: u64,
    shot: u32,
    donor: u32,
    a: u32,
    b: u32,
    patch: f32,
    landmark: f32,
    offsets: [[f32; 2]; 4],
    support: [f32; 4],
    channels: [WireChannel; 2],
    flags: u16,
    present: [u8; 7],
    status: u8,
    anchor: u8,
    conflict: u8,
    cadence: u8,
    clamped: u8,
    hold: u8,
    sampled: u8,
    kind: u8,
    reason: u8,
    protect: u8,
    constrained: u8,
}
#[repr(C)]
pub struct Job {
    version: u32,
    size: u32,
    ctx: Ptr,
    poll: Option<extern "C" fn(Ptr, f32) -> u8>,
    emit: Option<extern "C" fn(Ptr, *const Row) -> u8>,
    n: u64,
    m: u64,
    shot_count: u64,
    pin_count: u64,
    start: i64,
    x: i64,
    y: i64,
    tn: i64,
    td: i64,
    sn: i64,
    sd: i64,
    hold: i64,
    frames: *const i64,
    native: *const i64,
    pins: *const [i64; 2],
    shots: *const [u32; 4],
    adjacent: *const u8,
    veto: *const u8,
    tw: u32,
    th: u32,
    sw: u32,
    sh: u32,
    held: u32,
    absent: u32,
    repeats: u32,
    mask: u8,
    priority: u8,
    sampling: u8,
    has_hold: u8,
}
const _: () =
    assert!(size_of::<Job>() == 208 && size_of::<Measure>() == 104 && size_of::<Row>() == 208);
struct State {
    _permit: Permit,
    n: u64,
    m: u64,
    frames: Vec<i64>,
    target: Vec<Sample>,
    source: Vec<Sample>,
    consumed: bool,
}
fn check(ok: bool) -> Res<()> {
    if ok {
        Ok(())
    } else {
        Err("invalid Follow Performance data".into())
    }
}
unsafe fn job<'a>(p: *const Job, category: &Category) -> Res<&'a Job> {
    let j = &unsafe { borrowed(p, 1)? }[0];
    check(
        j.version == 1
            && j.size as usize == size_of::<Job>()
            && j.poll.is_some()
            && !j.ctx.is_null()
            && (1..=4096).contains(&j.n)
            && (1..=4096).contains(&j.m)
            && (1..=16777216).contains(&(u64::from(j.tw) * u64::from(j.th)))
            && (1..=16777216).contains(&(u64::from(j.sw) * u64::from(j.sh)))
            && j.mask <= 1,
    )?;
    if (j.poll.unwrap())(j.ctx, -1.) != 0 {
        category.set(Failure::Cancelled);
        return Err("Follow cancelled".into());
    }
    Ok(j)
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn sl_follow_begin_v1(
    p: *const Job,
    out: *mut Ptr,
    e: *mut u8,
    len: u64,
) -> u8 {
    boundary(e, len, |category| unsafe {
        let j = job(p, category)?;
        check(!out.is_null() && out.is_aligned())?;
        *out = Box::into_raw(Box::new(State {
            _permit: Permit::take(category)?,
            n: j.n,
            m: j.m,
            frames: copy_buffer(borrowed(j.frames, j.m as usize)?, category)?,
            target: reserved(j.n as usize, category)?,
            source: reserved(j.m as usize, category)?,
            consumed: false,
        }))
        .cast();
        Ok(())
    })
}
unsafe fn state<'a>(h: Ptr, j: &Job) -> Res<&'a mut State> {
    check(!h.is_null() && h.cast::<State>().is_aligned())?;
    let s = unsafe { &mut *h.cast::<State>() };
    check(!s.consumed && s.n == j.n && s.m == j.m)?;
    Ok(s)
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn sl_follow_push_v1(
    p: *const Job,
    h: Ptr,
    m: *const Measure,
    e: *mut u8,
    len: u64,
) -> u8 {
    boundary(e, len, |category| unsafe {
        let j = job(p, category)?;
        let s = state(h, j)?;
        let m = &borrowed(m, 1)?[0];
        let target = s.target.len() < s.n as usize;
        let index = if target {
            s.target.len()
        } else {
            s.source.len()
        };
        check(
            m.index == index as u64
                && m.stream == (!target) as u8
                && m.seq == (s.target.len() + s.source.len()) as u64
                && (target || m.index < j.m),
        )?;
        let graph = if target {
            j.start
                .checked_add(index as i64)
                .ok_or("Target range overflow")?
        } else {
            s.frames[index]
        };
        check(graph == m.graph)?;
        let key = Key {
            seq: m.seq,
            stream: if target {
                Stream::Target
            } else {
                Stream::Source
            },
            graph,
        };
        let sample = if m.available == 0 {
            check(target && [m.rgb_size, m.valid_size, m.mask_size, m.face_count] == [0; 4])?;
            Sample::unavailable(key)
        } else {
            let pixels = u64::from(m.width) * u64::from(m.height);
            check(
                m.available == 1
                    && (m.width, m.height) == (if target { (j.tw, j.th) } else { (j.sw, j.sh) })
                    && (1..=16777216).contains(&pixels)
                    && m.rgb_size == 3 * pixels
                    && m.valid_size == pixels
                    && m.mask_size == if target && j.mask == 1 { pixels } else { 0 }
                    && m.face_count <= 2,
            )?;
            let mut faces = Vec::new();
            for f in borrowed(m.faces, m.face_count as usize)? {
                check(
                    f.xyz
                        .iter()
                        .flatten()
                        .chain(f.matrix.iter().flatten())
                        .all(|v| v.is_finite()),
                )?;
                let mut scores = BTreeMap::new();
                for entry in &f.scores {
                    check((1..=128).contains(&entry.length) && entry.value.is_finite())?;
                    let name = std::str::from_utf8(borrowed(entry.name, entry.length as usize)?)
                        .map_err(|_| "invalid face score name")?;
                    check(
                        !name.contains('\0')
                            && scores.insert(name.to_owned(), entry.value).is_none(),
                    )?;
                }
                check(
                    ["jawOpen", "mouthSmileLeft", "mouthSmileRight"]
                        .iter()
                        .all(|k| scores.contains_key(*k)),
                )?;
                faces.push(FaceObservation {
                    xyz: f.xyz.to_vec(),
                    scores,
                    matrix: f.matrix,
                });
            }
            let mask = borrowed(m.mask, m.mask_size as usize)?;
            check(mask.iter().all(|v| v.is_finite()))?;
            let measurement = Measurement {
                key,
                size: (m.width, m.height),
                rgb: copy_buffer(borrowed(m.rgb, m.rgb_size as usize)?, category)?,
                valid: copy_buffer(borrowed(m.valid, m.valid_size as usize)?, category)?,
                faces,
            };
            features::extract(&measurement, (!mask.is_empty()).then_some(mask))
                .map_err(|err| classify(category, err))?
        };
        if target {
            s.target.push(sample)
        } else {
            s.source.push(sample)
        }
        Ok(())
    })
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn sl_follow_destroy_v1(h: Ptr) {
    if !h.is_null() && h.cast::<State>().is_aligned() {
        let _ = catch_unwind(AssertUnwindSafe(|| unsafe {
            drop(Box::from_raw(h.cast::<State>()))
        }));
    }
}
fn channel(c: &Channel) -> WireChannel {
    let mut w = WireChannel::default();
    for (i, v) in [c.fwd_winner, c.fwd_runner, c.rev_winner, c.rev_runner]
        .into_iter()
        .enumerate()
    {
        if let Some(v) = v {
            w.indices[i] = v as u32;
            w.present[i] = 1;
        }
    }
    for (i, v) in [c.gap_fwd, c.gap_rev].into_iter().enumerate() {
        if let Some(v) = v {
            w.gaps[i] = v;
            w.present[i + 4] = 1;
        }
    }
    w
}
fn row(d: &Decision, sample: Option<&ResolvedSample>) -> Row {
    let mut r = Row {
        graph: d.graph,
        native: d.native,
        frame: d.frame,
        phase: d.phase.to_bits(),
        shot: d.shot as u32,
        donor: d.donor as u32,
        patch: d.patch.unwrap_or_default(),
        landmark: d.landmark.unwrap_or_default(),
        support: d.support,
        flags: d.flags,
        channels: [channel(&d.patch_channel), channel(&d.landmark_channel)],
        status: match d.status {
            Status::Manual => 0,
            Status::Strict => 1,
            Status::Approximate => 2,
            Status::Unresolved => 3,
        },
        anchor: d.anchor as u8,
        conflict: d.conflict as u8,
        cadence: d.cadence as u8,
        clamped: d.clamped as u8,
        hold: d.hold as u8,
        ..Default::default()
    };
    r.present[0] = d.patch.is_some() as u8;
    r.present[1] = d.landmark.is_some() as u8;
    if let Some(o) = d.offsets {
        r.present[2] = 1;
        for (i, v) in o.into_iter().enumerate() {
            if let Some(v) = v {
                r.present[i + 3] = 1;
                r.offsets[i] = v
            }
        }
    }
    if let Some(s) = sample {
        r.sampled = 1;
        r.sample_phase = s.phase_bits;
        r.constrained = s.constrained as u8;
        match s.op {
            SampleOp::Direct { donor } => r.a = donor,
            SampleOp::Between {
                lo,
                hi,
                fraction_bits,
            } => {
                r.kind = 1;
                r.a = lo;
                r.b = hi;
                r.fraction = fraction_bits
            }
            SampleOp::Hold { active } => {
                r.kind = 2;
                r.a = active
            }
        }
        use SampleReason::*;
        r.reason = match s.reason {
            Manual => 0,
            Strict => 1,
            Singleton => 2,
            ShotEdge => 3,
            ActiveEnd => 4,
            Refined => 5,
            Protected(p) => {
                r.protect = match p {
                    Protect::NoAssociation => 1,
                    Protect::NoPriorityEvidence => 2,
                    Protect::NoAdjacency => 3,
                    Protect::NoCost => 4,
                    Protect::Veto => 5,
                    Protect::NotNeighbour => 6,
                };
                6
            }
            Unresolved => 7,
            Held => 8,
        };
    }
    r
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn sl_follow_solve_v1(p: *const Job, h: Ptr, e: *mut u8, len: u64) -> u8 {
    boundary(e, len, |category| unsafe {
        let j = job(p, category)?;
        let s = state(h, j)?;
        s.consumed = true;
        let (n, m) = (j.n as usize, j.m as usize);
        check(
            s.frames == borrowed(j.frames, m)?
                && s.target.len() == n
                && s.source.len() == m
                && j.shot_count <= j.n.min(j.m)
                && j.pin_count <= j.n
                && j.has_hold <= 1
                && j.priority <= 1
                && [j.tn, j.td, j.sn, j.sd].iter().all(|v| *v > 0),
        )?;
        let emit = j.emit.ok_or("missing decision handler")?;
        let mut shots = Vec::new();
        let (mut t, mut a) = (0, 0);
        for &[tb, te, sb, se] in borrowed(j.shots, j.shot_count as usize)? {
            check(
                tb == t
                    && sb == a
                    && tb < te
                    && sb < se
                    && te as usize <= n
                    && se as usize <= m
                    && (te - tb) * (se - sb) <= 2_000_000,
            )?;
            shots.push(Shot {
                target: tb as usize..te as usize,
                source: sb as usize..se as usize,
            });
            t = te;
            a = se;
        }
        check(t as usize == n && a as usize == m)?;
        let adj = borrowed(j.adjacent, n)?;
        let veto = borrowed(j.veto, m)?;
        check(adj.iter().chain(veto).all(|v| *v <= 1))?;
        for (i, &flag) in adj.iter().enumerate().skip(1) {
            if flag == 0 {
                s.target[i].break_derivative();
            }
        }
        let coverage = PerformanceCoverage {
            frames: std::mem::take(&mut s.frames),
            native: copy_buffer(borrowed(j.native, m)?, category)?,
            rate: (j.sn, j.sd),
            held: j.held,
            absent: j.absent,
            repeats: j.repeats,
        };
        check(
            coverage
                .frames
                .windows(2)
                .chain(coverage.native.windows(2))
                .all(|v| v[0] < v[1]),
        )?;
        let mut inputs = Inputs {
            coverage,
            target_start: j.start,
            target_count: n,
            target_fps: (j.tn, j.td),
            target_placement: Placement {
                format: (j.tw, j.th),
                origin: (j.x, j.y),
            },
            source_format: (j.sw, j.sh),
            target_samples: std::mem::take(&mut s.target),
            source_samples: std::mem::take(&mut s.source),
            target_adjacent: adj.iter().map(|x| *x == 1).collect(),
            source_veto: veto.iter().map(|x| *x == 1).collect(),
            shots,
            mask: j.mask == 1,
        };
        let options = PerformanceOptions {
            enabled: true,
            priority: if j.priority == 0 {
                Priority::Face
            } else {
                Priority::Lips
            },
            anchors: borrowed(j.pins, j.pin_count as usize)?
                .iter()
                .map(|&[target, source]| Anchor { target, source })
                .collect(),
            hold_after: (j.has_hold == 1).then_some(j.hold),
            sampling: match j.sampling {
                0 => Sampling::Whole,
                1 => Sampling::RifeCpu,
                2 => Sampling::RifeCuda,
                _ => return Err("unknown sampling method".into()),
            },
        };
        let poll = j.poll.unwrap();
        let cancelled = || poll(j.ctx, -1.) != 0;
        let mut decisions = solve(&mut inputs, &options, &cancelled, &|v| {
            poll(j.ctx, v);
        })
        .map_err(|e| classify(category, e))?;
        check(decisions.len() == n)?;
        // A gap in the performance track can leave a fill phase
        // on or beside a lost face. Keep the solver's eligible whole donor for
        // that unresolved row. Never send an unassociated pair to CUDA.
        if options.sampling == Sampling::RifeCuda {
            let associated = |sample: &Sample| {
                sample.eligible
                    && sample.flags
                        & (features::FLAG_AMBIGUOUS
                            | features::FLAG_UNASSOCIATED
                            | features::FLAG_DISCONTINUITY)
                        == 0
            };
            for d in &mut decisions {
                if cancelled() {
                    return Err(classify(category, shiftloom_engines::align::AlignError::Cancelled));
                }
                if d.status != Status::Unresolved || d.anchor {
                    continue;
                }
                let span = &inputs.shots[d.shot].source;
                let native = &inputs.coverage.native[span.clone()];
                let Ok(offset) = native.binary_search(&(d.phase.floor() as i64)) else {
                    continue;
                };
                let lo = span.start + offset;
                let hi = if d.phase.fract() == 0.0 { lo } else { lo + 1 };
                if hi >= span.end || (hi != lo
                    && (native[offset].checked_add(1) != Some(native[offset + 1])
                        || inputs.source_veto[hi]))
                {
                    continue;
                }
                if associated(&inputs.source_samples[d.donor])
                    && (!associated(&inputs.source_samples[lo])
                        || !associated(&inputs.source_samples[hi]))
                {
                    d.phase = d.native as f64;
                    d.clamped = true;
                }
            }
        }
        let samples = if j.sampling == 0 {
            None
        } else {
            Some(
                resolve_samples(&inputs, &decisions, &options, &cancelled)
                    .map_err(|e| classify(category, e))?,
            )
        };
        if let Some(ref samples) = samples {
            check(samples.len() == n)?;
        }
        for (i, d) in decisions.iter().enumerate() {
            let sample = samples.as_ref().map(|v| &v[i]);
            if let Some(v) = sample {
                check(v.shot as usize == d.shot)?;
            }
            if cancelled() || emit(j.ctx, &row(d, sample)) != 0 {
                category.set(Failure::Sink);
                return Err("Follow result delivery stopped".into());
            }
        }
        Ok(())
    })
}

const _: () = {
    use std::mem::offset_of;
    assert!(
        offset_of!(Job, frames) == 128
            && offset_of!(Job, mask) == 204
            && offset_of!(Measure, stream) == 96
    );
    assert!(offset_of!(Row, channels) == 120 && offset_of!(Row, present) == 186);
    assert!(size_of::<Score>() == 24 && size_of::<Face>() == 7048);
};
