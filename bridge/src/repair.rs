use super::{Category, Failure, Permit, borrowed, boundary};
use effectcraft_raster::Image;
use shiftloom_engines::{
    Res,
    input::{AlphaState, FrameReader, PinFrame, Placement},
    repair::{
        self as fr,
        solve::{self, Backend, RepairError, Session},
    },
};
use std::{
    cell::Cell,
    ffi::c_void,
    sync::{
        Arc,
        atomic::{AtomicBool, Ordering},
    },
};

type Ctx = *mut c_void;
#[repr(C)]
#[derive(Default)]
struct Frame {
    pixels: *const [f32; 4],
    count: u64,
    x: i64,
    y: i64,
    width: u32,
    height: u32,
    format_w: u32,
    format_h: u32,
    alpha: u8,
}
#[repr(C)]
struct Run {
    anchor: u64,
    start: u64,
    end: u64,
    next: u64,
    retained: u64,
    confidence: f32,
    review: u8,
    fits: u8,
    admitted: u8,
}
#[repr(C)]
struct Job {
    version: u32,
    size: u32,
    ctx: Ctx,
    first: i64,
    num: i64,
    den: i64,
    revision: u64,
    count: u64,
    requests: *const u64,
    length: u64,
    proxy: u32,
    engine: u8,
    protect: u8,
    cancel: Option<extern "C" fn(Ctx) -> u8>,
    progress: Option<extern "C" fn(Ctx, u64, u64) -> u8>,
    read: Option<extern "C" fn(Ctx, u64, *mut Frame) -> u8>,
    release: Option<extern "C" fn(Ctx)>,
    fits: Option<extern "C" fn(Ctx, u32, u32, u64) -> u8>,
    mark: Option<extern "C" fn(Ctx, u8, u64) -> u8>,
    run: Option<extern "C" fn(Ctx, *const Run) -> u8>,
    prepare: Option<extern "C" fn(Ctx) -> u8>,
    interpolate:
        Option<extern "C" fn(Ctx, *const [f32; 4], *const [f32; 4], u32, u32, u64, f64) -> u8>,
    result: Option<extern "C" fn(Ctx, u64, *mut Frame) -> u8>,
    stage: Option<extern "C" fn(Ctx, u64, u64, u64, *const Frame, f32, f32) -> u8>,
    blocked: Option<extern "C" fn(Ctx, u64, u64, *const u8, u64) -> u8>,
    close: Option<extern "C" fn(Ctx) -> u8>,
}
const _: () = {
    assert!(size_of::<Job>() == 184 && std::mem::offset_of!(Job, cancel) == 80);
    assert!(size_of::<Run>() == 48 && std::mem::offset_of!(Run, review) == 44);
    assert!(size_of::<Frame>() == 56 && std::mem::offset_of!(Frame, alpha) == 48);
};
struct Reader<'a> {
    category: &'a Category,
    job: &'a Job,
    stopped: AtomicBool,
    solving: Cell<bool>,
}
struct Release<'a>(&'a Job);
impl Drop for Release<'_> {
    fn drop(&mut self) {
        (self.0.release.unwrap())(self.0.ctx);
    }
}
impl Reader<'_> {
    fn stop(&self) -> bool {
        if !self.stopped.load(Ordering::Acquire) && (self.job.cancel.unwrap())(self.job.ctx) != 0 {
            self.category.set(Failure::Cancelled);
            self.stopped.store(true, Ordering::Release);
        }
        self.stopped.load(Ordering::Acquire)
    }
    fn check(&self, status: u8) -> Res<()> {
        if status != 0 {
            self.stopped.store(true, Ordering::Release);
        }
        if self.stopped.load(Ordering::Acquire) {
            Err("repair callback stopped".into())
        } else {
            Ok(())
        }
    }
    fn interpolate(&self, a: &Image, b: &Image, span: usize, phase: f64) -> Res<Vec<Image>> {
        if self.stop() {
            return Err("cancelled".into());
        }
        let j = self.job;
        self.check((j.interpolate.unwrap())(
            j.ctx,
            a.data.as_ptr(),
            b.data.as_ptr(),
            a.width,
            a.height,
            span as u64,
            phase,
        ))?;
        let _release = Release(j);
        let mut frames = Vec::new();
        for index in 0..span - 1 {
            if self.stop() {
                return Err("cancelled".into());
            }
            let mut f = Frame::default();
            self.check((j.result.unwrap())(j.ctx, index as u64, &mut f))?;
            if (f.width, f.height) != (a.width, a.height) {
                return Err("incorrect interpolated geometry".into());
            }
            frames.push(f.image(self.category)?);
        }
        Ok(frames)
    }
}
impl Frame {
    fn image(&self, category: &Category) -> Res<Image> {
        if self.count == 0
            || self.count > 16_777_216
            || self.count != u64::from(self.width) * u64::from(self.height)
        {
            return Err("invalid image dimensions".into());
        }
        let pixels = unsafe { borrowed(self.pixels, self.count as usize)? };
        let mut data = Vec::new();
        data.try_reserve_exact(pixels.len()).map_err(|_| {
            category.set(Failure::Engine);
            "insufficient frame memory"
        })?;
        data.extend_from_slice(pixels);
        Ok(Image {
            width: self.width,
            height: self.height,
            data,
        })
    }
}
impl FrameReader for Reader<'_> {
    fn len(&self) -> usize {
        self.job.count as usize
    }
    fn trim(&self) -> std::ops::Range<i64> {
        self.job.first..self.job.first + self.job.count as i64
    }
    fn fps(&self) -> (i64, i64) {
        (self.job.num, self.job.den)
    }
    fn stored_signature(&self) -> Res<u64> {
        Ok(self.job.revision)
    }
    fn stored_frame(&self, i: usize) -> Res<PinFrame> {
        if self.stop() || i >= self.len() {
            return Err("cancelled or invalid ordinal".into());
        }
        let j = self.job;
        let mut f = Frame::default();
        let _release = Release(j);
        let code = (j.read.unwrap())(j.ctx, i as u64, &mut f);
        if code == 2 && self.solving.get() {
            return Err("donor unavailable".into());
        }
        self.check(code)?;
        let frame = (|| {
            if f.format_w == 0 || f.format_h == 0 {
                return Err("invalid format".into());
            }
            let alpha = match f.alpha {
                0 => AlphaState::None,
                1 => AlphaState::Straight,
                2 => AlphaState::Premultiplied,
                _ => return Err("invalid alpha".into()),
            };
            Ok(PinFrame {
                image: Arc::new(f.image(self.category)?),
                alpha,
                placement: Placement {
                    format: (f.format_w, f.format_h),
                    origin: (f.x, f.y),
                },
            })
        })();
        if frame.is_err() {
            self.stopped.store(true, Ordering::Release);
        }
        frame
    }
}
struct Rife<'a>(&'a Reader<'a>);
impl Session for Rife<'_> {
    fn interpolate(&mut self, a: &Image, b: &Image, t: f64, _: &AtomicBool) -> Res<Image> {
        self.0
            .interpolate(a, b, 2, t)?
            .pop()
            .ok_or_else(|| "missing RIFE output".into())
    }
    fn shutdown(self) -> Res<()> {
        if self.0.stop() {
            return Err("cancelled".into());
        }
        let j = self.0.job;
        self.0.check((j.close.unwrap())(j.ctx))
    }
}
fn execute(j: &Job, generate: bool, category: &Category) -> Res<()> {
    let _permit = Permit::take(category)?;
    if j.version != 1
        || j.size as usize != size_of::<Job>()
        || j.ctx.is_null()
        || !(1..=500001).contains(&j.count)
        || j.num <= 0
        || j.den <= 0
        || j.first.checked_add(j.count as i64).is_none()
        || j.length > j.count
        || j.protect > 1
        || j.read.is_none()
        || j.release.is_none()
        || j.cancel.is_none()
        || j.progress.is_none()
        || j.fits.is_none()
        || j.mark.is_none()
        || j.run.is_none()
        || (generate
            && (j.prepare.is_none()
                || j.interpolate.is_none()
                || j.result.is_none()
                || j.stage.is_none()
                || j.blocked.is_none()
                || j.close.is_none()))
    {
        return Err("invalid Frame Repair job".into());
    }
    let engine = match j.engine {
        0 => fr::EngineChoice::Ffmpeg,
        1 => fr::EngineChoice::RifeCpu,
        2 => fr::EngineChoice::RifeCuda,
        _ => return Err("unknown repair engine".into()),
    };
    let requested = unsafe { borrowed(j.requests, j.length as usize)? };
    if requested.windows(2).any(|p| p[0] >= p[1]) || requested.last().is_some_and(|&o| o >= j.count)
    {
        return Err("invalid repair ordinals".into());
    }
    let reader = Reader {
        category,
        job: j,
        stopped: AtomicBool::new(false),
        solving: Cell::new(false),
    };
    let params = fr::DetectorParams {
        analysis_width: j.proxy,
        ..Default::default()
    };
    let a = fr::analyse(
        &reader,
        &params,
        &|| reader.stop(),
        &|i, n| {
            if !reader.stop() {
                let _ = reader.check((j.progress.unwrap())(j.ctx, i as u64 + 1, n as u64));
            }
        },
        &|w, h, span| {
            if reader.stop() {
                return Err("cancelled".into());
            }
            match (j.fits.unwrap())(j.ctx, w, h, span as u64) {
                0 => Ok(span - 1),
                2 => Err("FFmpeg size limit".into()),
                code => {
                    reader.check(code)?;
                    unreachable!()
                }
            }
        },
    )?;
    if reader.stop() {
        return Err("cancelled".into());
    }
    for &i in &a.cuts {
        reader.check((j.mark.unwrap())(j.ctx, 0, i as u64))?;
    }
    let mut decisions = fr::Decisions {
        count: a.count,
        runs: &a.runs,
        cuts: &a.cuts,
        slots: &a.slots,
        overrides: &[],
    };
    if !generate {
        for s in &a.slots {
            reader.check((j.mark.unwrap())(j.ctx, 1, s.ordinal as u64))?;
        }
        let mut admitted = decisions.admitted_runs(Some(engine)).peekable();
        for r in &a.runs {
            use fr::Review::*;
            let ok = admitted.next_if(|item| std::ptr::eq(*item, r)).is_some();
            let attr = r.attribution.ok_or("missing motion attribution")?;
            let review = match attr.review {
                None => 0,
                Some(Ambiguous) => 1,
                Some(Insufficient) => 2,
                Some(Stationary) => 3,
                Some(AdjacentHold) => 4,
                Some(EntranceUnusable) => 5,
            };
            let run = Run {
                anchor: r.anchor as u64,
                start: r.start as u64,
                end: r.end as u64,
                next: r.next.ok_or("missing next donor")? as u64,
                retained: r.valid_retained(a.count).ok_or("missing retained copy")? as u64,
                confidence: attr.confidence,
                review,
                fits: r.ffmpeg_span as u8,
                admitted: ok as u8,
            };
            reader.check((j.run.unwrap())(j.ctx, &run))?;
            if ok {
                for i in r.members(a.count) {
                    reader.check((j.mark.unwrap())(j.ctx, 2, i as u64))?;
                }
            }
        }
    } else {
        let mut overrides = Vec::new();
        let mut first = 0;
        for &o in requested {
            let at = o as usize;
            if first < at {
                overrides.push(fr::Override {
                    start: first,
                    end: at,
                    forced: fr::Forced::Exclude,
                    manual: true,
                });
            }
            overrides.push(fr::Override {
                start: at,
                end: at + 1,
                forced: fr::Forced::Force,
                manual: true,
            });
            first = at + 1;
        }
        if first < a.count {
            overrides.push(fr::Override {
                start: first,
                end: a.count,
                forced: fr::Forced::Exclude,
                manual: true,
            });
        }
        decisions.overrides = &overrides;
        if j.protect == 0 {
            decisions.cuts = &[];
        }
        generate_frames(&reader, &decisions, engine)?;
    }
    if reader.stop() {
        return Err("cancelled".into());
    }
    Ok(())
}
fn generate_frames(
    reader: &Reader<'_>,
    d: &fr::Decisions<'_>,
    engine: fr::EngineChoice,
) -> Res<()> {
    let category = reader.category;
    let j = reader.job;
    let effective = d.effective(Some(engine));
    if let Some((lo, hi)) = d.orphaned_holds(&effective).first() {
        return Err(format!(
            "Keep one original frame in {}–{}",
            j.first + *lo as i64,
            j.first + *hi as i64 - 1
        ));
    }
    let report = |lo: usize, hi: usize, why: &str| {
        if reader.stop() {
            return Err("cancelled".into());
        }
        reader.check((j.blocked.unwrap())(
            j.ctx,
            lo as u64,
            hi as u64,
            why.as_ptr(),
            why.len() as u64,
        ))
    };
    for block in &effective.blocked {
        use fr::Unrepairable::*;
        let why = match block.reason {
            NoAnchor => "no retained frame precedes the group".into(),
            NoFollowingFrame => "no frame follows the group".into(),
            CutInBracket(at) => format!(
                "a cut at frame {} falls inside the bracket",
                j.first + at as i64
            ),
        };
        report(block.start, block.end, &why)?;
    }
    if effective.brackets.is_empty() {
        return Ok(());
    }
    drop(effective);
    reader.solving.set(true);
    let prepare = || {
        if reader.stop() {
            return Err(RepairError::Cancelled);
        }
        reader
            .check((j.prepare.unwrap())(j.ctx))
            .map_err(RepairError::Engine)?;
        match engine {
            fr::EngineChoice::Ffmpeg => Ok(Backend::Ffmpeg(Box::new(|a, b, span, _| {
                reader.interpolate(a, b, span, 0.0)
            }))),
            _ => Ok(Backend::Rife(Rife(reader))),
        }
    };
    let outcome = solve::solve(
        reader,
        d,
        engine,
        &solve::Selection::All,
        &reader.stopped,
        prepare,
        |_| {
            reader.stop();
        },
        |delivery, _| {
            if reader.stop() {
                return Err("cancelled".into());
            }
            let img = &delivery.image;
            let f = Frame {
                pixels: img.data.as_ptr(),
                count: img.data.len() as u64,
                width: img.width,
                height: img.height,
                ..Default::default()
            };
            let phase = (delivery.ordinal - delivery.anchor) as f32
                / (delivery.next - delivery.anchor) as f32;
            reader.check((j.stage.unwrap())(
                j.ctx,
                delivery.ordinal as u64,
                delivery.anchor as u64,
                delivery.next as u64,
                &f,
                delivery.blend,
                phase,
            ))
        },
    )
    .map_err(|e| {
        if category.get() == Failure::Input {
            category.set(match &e {
                RepairError::Engine(_) => Failure::Engine,
                RepairError::Cancelled => Failure::Cancelled,
                RepairError::Sink(_) => Failure::Sink,
                RepairError::Input(_) => Failure::Input,
            });
        }
        e.to_string()
    })?;
    if reader.stop() {
        return Err("repair interrupted".into());
    }
    for u in outcome.unresolved {
        report(u.start, u.end, &u.reason)?;
    }
    Ok(())
}
#[unsafe(no_mangle)]
unsafe extern "C" fn sl_fr_analyse_v1(job: *const Job, error: *mut u8, len: u64) -> u8 {
    boundary(error, len, |category| {
        execute(&unsafe { borrowed(job, 1)? }[0], false, category)
    })
}
#[unsafe(no_mangle)]
unsafe extern "C" fn sl_fr_generate_v1(job: *const Job, error: *mut u8, len: u64) -> u8 {
    boundary(error, len, |category| {
        execute(&unsafe { borrowed(job, 1)? }[0], true, category)
    })
}
