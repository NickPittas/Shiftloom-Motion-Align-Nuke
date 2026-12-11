// Motion Alignment Nuke 17.1 adapter -- T13 host frame acquisition (plan R6 sec. 3, 4, 7.3-7.4, 8.1/T13).
//
// Production acquisition adapter called by the Analyze Executable in Plugin.cpp. It acquires one exact
// (input, frame, view) from the host and feeds the existing engine content-identity path. Registration, knobs
// and the Executable lifecycle live in Plugin.cpp.
//
// Contract (SDK addendum r2 sec. 2.2, time/hash addendum r3 sec. 3.1, plan R6 sec. 7.3/7.4):
//  * One `Execute` per HostFrameAcquirer. Per frame: `Execute::generateOp(owner, opInput, frame, view)`
//    where `owner` is the analysis op itself and `opInput` is the FLATTENED op input index (Target 0, Source donor
//    A 1, donor B 2). The returned `Op*` is the ONLY pixel source: `validate`, `request`, `Interest` and
//    `Row::get` all go to that returned Iop; `input0()` and `generateOpGraphForInput` are never used.
//  * The context actually generated is read back from the returned op's outputContext() and must equal the
//    requested frame and view; otherwise the acquisition fails (invalid context). Format, bbox/origin, pixel
//    aspect, proxy scale, view name and channels come from that returned op, never from the owner.
//  * Pixels stream row by row (bounded: one full-format row of RGBA32F scratch, no frame or clip allocation)
//    into FrameIdentity (MA1E) and, optionally, a consumer sink. Outside bbox ∩ format and absent alpha are +0.
//    Float bit patterns are copied untouched (no clamp, colour transform or premultiplication).
//  * Cancellation: owner->aborted() and the engine cancel flag are checked on every row; a cancelled or failed
//    acquisition returns no partial result (the exception leaves nothing published).
//  * `Execute::reset()` runs at the end of EVERY acquire (also on exception) after the Interest has been
//    destroyed; the host hash value and every identity field are copied before that. No Op*, Row or Interest
//    pointer escapes acquire().
//
// Finalization seam: HostRoleCapture::sequence()/local identities are what the T12 finalization/MA1 publication
// path consumes once finalizeSequence exists (not in this tree).
//
// UNVERIFIED host assumptions (named for the NDK reviewer, no runtime evidence yet):
//  U-A. `generateOp` returns an op whose info() is valid after `Op::validate(true)`; validate is called here
//       because Iop::request/Row::get require a validated Iop and the example only validates via the host path.
//  U-B. (resolved) The canonical format is the FULL Format extent at (0,0): [0,0,width(),height()]; the aperture box is
//       not used and stays out of the digest metadata. The data bbox is info() (x,y,r,t), half-open.
//  U-C. Op::hash()/haveHash() are read from the returned op after validate.
//  U-D. Time context: time = frame/fps with fps = Root real fps (exact rational), time origin = 0 seconds; Source has
//       its own frame range from its returned Iop but shares the root fps (Nuke has one script rate).

#include <DDImage/Box.h>
#include <DDImage/Enumeration_KnobI.h>
#include <DDImage/Knob.h>
#include <DDImage/Read.h>
#include <chrono>
#include <cinttypes>
#include <DDImage/ChannelSet.h>
#include <DDImage/Execute.h>
#include <DDImage/Format.h>
#include <DDImage/Hash.h>
#include <DDImage/Interest.h>
#include <DDImage/Iop.h>
#include <DDImage/Op.h>
#include <DDImage/OutputContext.h>
#include <DDImage/Row.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <list>
#include <mutex>
#include <sstream>
#if !defined(_WIN32)
#include <dlfcn.h>
#include <limits.h>
#include <stdlib.h>
#endif
#include <limits>

#include "nuke/MotionAlignNuke.h"
#include "engine/NativeInput.h"

namespace shiftloom::ma::nuke {

namespace {

std::int64_t gcd64(std::int64_t a, std::int64_t b) {
  while (b != 0) {
    const std::int64_t t = a % b;
    a = b;
    b = t;
  }
  return a < 0 ? -a : a;
}

// Reduced positive rational that converts back to exactly `value` (round trip in double). No tolerance: if no
// bounded exact form exists the acquisition fails rather than inventing a rounded one.
Rational exactPositiveRational(double value, const char* what) {
  if (!std::isfinite(value) || value <= 0.0) throw HostAcquireError(std::string(what) + " is not a positive finite number");
  constexpr std::int64_t kLimit = std::int64_t(1) << 40;
  std::int64_t h0 = 0, h1 = 1, k0 = 1, k1 = 0;
  double x = value;
  for (int i = 0; i < 64; ++i) {
    const double fl = std::floor(x);
    if (fl > static_cast<double>(kLimit)) break;
    const std::int64_t a = static_cast<std::int64_t>(fl);
    const std::int64_t h2 = a * h1 + h0, k2 = a * k1 + k0;
    if (h2 > kLimit || k2 > kLimit || h2 <= 0 || k2 <= 0) break;
    h0 = h1; h1 = h2; k0 = k1; k1 = k2;
    if (static_cast<double>(h1) / static_cast<double>(k1) == value) {
      const std::int64_t g = gcd64(h1, k1);
      return Rational{h1 / g, k1 / g};
    }
    const double frac = x - fl;
    if (frac == 0.0) break;
    x = 1.0 / frac;
  }
  throw HostAcquireError(std::string(what) + " has no exact bounded rational form");
}

// Flattened op input index -> role: 0 = Target, 1/2 = Source donor A/B (plan sec. 7.3). Anything else is rejected.
void checkRoleAndIndex(const DD::Image::Op* owner, bool isTarget, int opInput) {
  if (opInput < 0 || opInput > 2) throw HostAcquireError("host acquisition: op input index must be 0 (Target) or 1/2 (Source)");
  if (opInput >= owner->inputs()) throw HostAcquireError("host acquisition: op input index is not connected on the owner");
  if (isTarget != (opInput == 0)) throw HostAcquireError("host acquisition: role does not match the flattened op input index");
}

// Context generated for the acquisition: the OWNER's executing context with the requested frame and view.
DD::Image::OutputContext acquisitionContext(const DD::Image::Op* owner, std::int64_t frame, int view) {
  DD::Image::OutputContext oc = owner->outputContext();
  oc.setFrame(static_cast<double>(frame));
  oc.setView(view);
  return oc;
}

// Closes the Execute scope for one call on every exit path (declared BEFORE the Interest so the Interest is
// destroyed first).
struct ResetGuard {
  DD::Image::Execute& exec;
  ~ResetGuard() { exec.reset(); }
};

std::string metaText(const FrameMeta& m) {
  auto r = [](const Rational& q) { return std::to_string(q.num) + "/" + std::to_string(q.den); };
  std::string s = m.role + "|" + std::to_string(m.frame) + "|" + std::to_string(m.rangeFirst) + "," + std::to_string(m.rangeLast) +
                  "|" + r(m.time) + "|" + r(m.timeOrigin) + "|" + r(m.fps) + "|" + r(m.par) + "|" + m.view + "|" + r(m.proxy[0]) +
                  "," + r(m.proxy[1]) + "|";
  for (int i = 0; i < 4; ++i) s += std::to_string(m.format[i]) + ",";
  s += "|";
  for (int i = 0; i < 4; ++i) s += std::to_string(m.bbox[i]) + ",";
  return s + "|" + m.channels;
}

using Clock = std::chrono::steady_clock;
inline double secondsBetween(Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double>(b - a).count(); }

// Full diagnostic of what the returned op reported (values already held by the op; no extra evaluation).
std::string contextDiagnostic(const DD::Image::Op* op, bool isTarget, int opInput, std::int64_t frame, int view, const std::string& firstMismatch) {
  const DD::Image::OutputContext& ctx = op->outputContext();
  char buf[512];
  char hash[40];
  std::snprintf(hash, sizeof hash, "0x%016" PRIx64, static_cast<std::uint64_t>(op->hash().value()));
  std::snprintf(buf, sizeof buf, "role %s, op input %d, requested frame %.17g view %d, returned frame %.17g view %d, returned hash %s (haveHash %s), varyingOutputHash %s",
                isTarget ? "target" : "source", opInput, static_cast<double>(frame), view, ctx.frame(), ctx.view(), hash, op->haveHash() ? "true" : "false",
                op->varyingOutputHash() ? "true" : "false");
  return std::string(buf) + (firstMismatch.empty() ? std::string() : "; first mismatch: " + firstMismatch);
}

// A directly connected Read with raw enabled delivers untransformed data; the analysis conversion assumes colour-managed
// Nuke-linear pixels, so it is refused (no transform is inferred; indirect raw/OCIO paths are not detectable here).
void refuseDirectRaw(DD::Image::Op* op, const char* role) {
  if (const DD::Image::Read* rd = dynamic_cast<const DD::Image::Read*>(op))
    if (rd->raw()) throw HostAcquireError(std::string("the ") + role + " is a Read with raw enabled; analysis requires colour-managed (Nuke-linear) pixels");
}

}  // namespace

HostFrameAcquirer::HostFrameAcquirer(DD::Image::Op* owner, std::function<bool()> cancelled)
    : owner_(owner), cancelled_(std::move(cancelled)) {
  if (!owner_) throw HostAcquireError("host acquisition: null owner op");
}

HostFrameAcquirer::Probe HostFrameAcquirer::probe(int opInput, std::int64_t frame, int view) {
  using namespace DD::Image;
  checkRoleAndIndex(owner_, opInput == 0, opInput);
  if (owner_->aborted() || (cancelled_ && cancelled_())) throw Cancelled{};
  ResetGuard guard{exec_};
  Op* op = exec_.generateOp(owner_, opInput, acquisitionContext(owner_, frame, view));
  if (!op) throw HostAcquireError("host acquisition: generateOp returned no op for the requested input");
  Iop* iop = op->iop();
  if (!iop) throw HostAcquireError("host acquisition: the generated op is not an image op");
  op->validate(true);  // U-A
  if (owner_->aborted() || (cancelled_ && cancelled_())) throw Cancelled{};
  if (op->inErrorState() || op->hasError() || op->aborted())
    throw HostAcquireError("host acquisition: upstream op error while probing the frame (" + contextDiagnostic(op, opInput == 0, opInput, frame, view, "error/abort state") + ")");
  const OutputContext& ctx = op->outputContext();
  if (ctx.frame() != static_cast<double>(frame) || ctx.view() != view) {
    char v[160];
    std::snprintf(v, sizeof v, "%s: requested %.17g returned %.17g", ctx.view() != view ? "view" : "frame",
                  ctx.view() != view ? static_cast<double>(view) : static_cast<double>(frame), ctx.view() != view ? static_cast<double>(ctx.view()) : ctx.frame());
    throw HostAcquireError("host acquisition: generated context differs from the requested frame/view while probing (" + contextDiagnostic(op, opInput == 0, opInput, frame, view, v) + ")");
  }
  Probe p;
  p.haveHash = op->haveHash();
  p.hash = op->hash().value();
  p.range.first = iop->first_frame();
  p.range.last = iop->last_frame();
  p.width = iop->format().width();
  p.height = iop->format().height();
  return p;
}

HostRange HostFrameAcquirer::rangeOf(int opInput, std::int64_t frame, int view) { return probe(opInput, frame, view).range; }

namespace {
void describeInput(DD::Image::Iop* iop, const char* role, FrameMeta& m, bool& hasAlpha);
}  // namespace

HostFrameAcquirer::Witness HostFrameAcquirer::publicationWitness(int opInput, std::int64_t frame, int view, const FrameMeta& cap, const HostRange& capRange,
                                                                 bool savedHaveHash, std::uint64_t savedHash) {
  using namespace DD::Image;
  const bool isTarget = opInput == 0;
  checkRoleAndIndex(owner_, isTarget, opInput);
  if (owner_->aborted() || (cancelled_ && cancelled_())) throw Cancelled{};
  ResetGuard guard{exec_};
  Op* op = exec_.generateOp(owner_, opInput, acquisitionContext(owner_, frame, view));
  if (!op) throw HostAcquireError("publication witness: generateOp returned no op (role " + std::string(isTarget ? "target" : "source") + ", op input " + std::to_string(opInput) +
                                  ", requested frame " + std::to_string(frame) + " view " + std::to_string(view) + ")");
  Iop* iop = op->iop();
  if (!iop) throw HostAcquireError("publication witness: the returned op is not an image op (" + contextDiagnostic(op, isTarget, opInput, frame, view, "op type") + ")");
  op->validate(true);
  if (owner_->aborted() || (cancelled_ && cancelled_())) throw Cancelled{};
  auto fail = [&](const std::string& field) -> HostAcquireError {
    return HostAcquireError("publication witness failed (" + contextDiagnostic(op, isTarget, opInput, frame, view, field) + ")");
  };
  if (op->inErrorState() || op->hasError() || op->aborted()) throw fail("error/abort state of the returned op");
  const OutputContext& ctx = op->outputContext();
  if (ctx.view() != view) throw fail("view: requested " + std::to_string(view) + " returned " + std::to_string(ctx.view()));
  if (!savedHaveHash || !op->haveHash()) throw fail(std::string("hash availability: saved ") + (savedHaveHash ? "true" : "false") + ", returned " + (op->haveHash() ? "true" : "false"));
  if (op->hash().value() != savedHash) {
    char b[96];
    std::snprintf(b, sizeof b, "hash: saved 0x%016" PRIx64 " returned 0x%016" PRIx64, savedHash, static_cast<std::uint64_t>(op->hash().value()));
    throw fail(b);
  }
  if (iop->first_frame() != capRange.first || iop->last_frame() != capRange.last)
    throw fail("range: saved " + std::to_string(capRange.first) + ".." + std::to_string(capRange.last) + " returned " + std::to_string(iop->first_frame()) + ".." + std::to_string(iop->last_frame()));
  FrameMeta now;
  bool alpha = false;
  describeInput(iop, isTarget ? "target" : "source", now, alpha);  // geometry/channels/proxy of the returned op (throws on its own error)
  auto fmtv = [](const std::int64_t* v) { return std::to_string(v[0]) + "," + std::to_string(v[1]) + "," + std::to_string(v[2]) + "," + std::to_string(v[3]); };
  for (int i = 0; i < 4; ++i)
    if (now.format[i] != cap.format[i]) throw fail("format: saved " + fmtv(cap.format) + " returned " + fmtv(now.format));
  for (int i = 0; i < 4; ++i)
    if (now.bbox[i] != cap.bbox[i]) throw fail("bbox: saved " + fmtv(cap.bbox) + " returned " + fmtv(now.bbox));
  if (now.par.num != cap.par.num || now.par.den != cap.par.den)
    throw fail("pixel aspect: saved " + std::to_string(cap.par.num) + "/" + std::to_string(cap.par.den) + " returned " + std::to_string(now.par.num) + "/" + std::to_string(now.par.den));
  if (now.channels != cap.channels) throw fail("channel set: saved " + cap.channels + " returned " + now.channels);
  for (int i = 0; i < 2; ++i)
    if (now.proxy[i].num != 1 || now.proxy[i].den != 1 || cap.proxy[i].num != 1 || cap.proxy[i].den != 1) throw fail("proxy: not full resolution 1/1");
  if (ctx.translate_x() != 0.0f || ctx.translate_y() != 0.0f) throw fail("proxy translation is not zero");
  Witness w;
  w.representativeFrame = ctx.frame() != static_cast<double>(frame);  // accepted only here, only after every check above
  return w;
}

AcquiredFrame HostFrameAcquirer::acquire(const HostFrameRequest& req, const NativeRowSink& sink) {
  using namespace DD::Image;
  {
    const std::uint16_t one = 1;
    std::uint8_t first;
    std::memcpy(&first, &one, 1);
    if (first != 1) throw HostAcquireError("host acquisition: big-endian hosts are not supported");
  }
  checkRoleAndIndex(owner_, req.isTarget, req.opInput);
  // Owner cancellation (Abort, job cancel, engine flag) is a Cancelled; a failure of the generated op's own tree or an
  // upstream error is a HostAcquireError. Owner cancellation is always tested first.
  auto stop = [&]() {
    throwIfCancelled();
    if (owner_->aborted() || (cancelled_ && cancelled_())) throw Cancelled{};
  };
  stop();

  HostRoleTimes* tm = timers_ ? &timers_->role[req.isTarget ? 0 : 1] : nullptr;
  ResetGuard guard{exec_};  // reset runs last, after the Interest below is gone
  const Clock::time_point tGen0 = Clock::now();
  Op* op = exec_.generateOp(owner_, req.opInput, acquisitionContext(owner_, req.frame, req.view));
  if (tm) tm->generate += secondsBetween(tGen0, Clock::now());
  if (!op) throw HostAcquireError("host acquisition: generateOp returned no op for the requested input/frame/view");
  Iop* iop = op->iop();
  if (!iop) throw HostAcquireError("host acquisition: the generated op is not an image op");

  // The context actually generated must be the one requested.
  const OutputContext& ctx = op->outputContext();
  if (ctx.frame() != static_cast<double>(req.frame) || ctx.view() != req.view) {
    // Diagnostic only: values already held by the returned op; no extra frames, rows or graph changes.
    char v[160];
    std::snprintf(v, sizeof v, "%s: requested %.17g returned %.17g", ctx.view() != req.view ? "view" : "frame",
                  ctx.view() != req.view ? static_cast<double>(req.view) : static_cast<double>(req.frame), ctx.view() != req.view ? static_cast<double>(ctx.view()) : ctx.frame());
    throw HostAcquireError("host acquisition: generated context differs from the requested frame/view (" + contextDiagnostic(op, req.isTarget, req.opInput, req.frame, req.view, v) + ")");
  }

  const Clock::time_point tVal0 = Clock::now();
  op->validate(true);  // U-A
  if (tm) tm->validate += secondsBetween(tVal0, Clock::now());
  auto upstream = [&](const char* when) {
    stop();
    if (op->inErrorState() || op->hasError() || op->aborted())
      throw HostAcquireError(std::string("host acquisition: upstream op error ") + when + " (frame " + std::to_string(req.frame) + ")");
  };
  upstream("after validate");
  refuseDirectRaw(op, req.isTarget ? "Target" : "Source");
  if (!op->haveHash()) throw HostAcquireError("host acquisition: generated op has no meaningful hash; frame not accepted");

  AcquiredFrame out;
  FrameMeta& m = out.meta;
  m.role = req.isTarget ? "target" : "source";
  m.frame = req.frame;
  m.rangeFirst = req.timing.rangeFirst;
  m.rangeLast = req.timing.rangeLast;
  m.time = req.timing.time;
  m.timeOrigin = req.timing.timeOrigin;
  m.fps = req.timing.fps;

  const Format& fmt = iop->format();  // U-B
  m.format[0] = 0;  // full Format extent at the origin; the aperture box (x,y,r,t) is deliberately not used
  m.format[1] = 0;
  m.format[2] = fmt.width();
  m.format[3] = fmt.height();
  m.par = exactPositiveRational(fmt.pixel_aspect(), "pixel aspect");
  if (ctx.translate_x() != 0.0f || ctx.translate_y() != 0.0f)
    throw HostAcquireError("host acquisition: proxy translation is not representable in the canonical proxy scale");
  m.proxy[0] = exactPositiveRational(static_cast<double>(ctx.scale_x()), "proxy scale x");
  m.proxy[1] = exactPositiveRational(static_cast<double>(ctx.scale_y()), "proxy scale y");
  m.view = OutputContext::viewname(ctx.view());

  const Iop::Info& info = iop->info();
  m.bbox[0] = info.x();
  m.bbox[1] = info.y();
  m.bbox[2] = info.r();
  m.bbox[3] = info.t();

  const ChannelSet present = iop->channels();
  if (!(present & Chan_Red) || !(present & Chan_Green) || !(present & Chan_Blue))
    throw HostAcquireError("host acquisition: the returned image lacks R, G or B");
  const bool hasAlpha = (present & Chan_Alpha);
  m.channels = hasAlpha ? "RGBA" : "RGB";
  ChannelSet want(Mask_RGB);
  if (hasAlpha) want += Chan_Alpha;

  try {
    validateMeta(m);
  } catch (const std::exception& e) {
    throw HostAcquireError(std::string("host acquisition: invalid frame context: ") + e.what());
  }

  out.local.haveHash = true;
  out.local.hash = op->hash().value();
  out.local.opInput = req.opInput;
  out.local.frame = req.frame;
  out.local.view = req.view;
  out.local.viewName = m.view;

  const std::int64_t fx = m.format[0], fy = m.format[1], w = m.format[2], h = m.format[3];
  // Region actually read: bbox ∩ format. Everything else is +0 by the identity contract.
  const std::int64_t rl = std::max<std::int64_t>(m.bbox[0], fx), rb = std::max<std::int64_t>(m.bbox[1], fy);
  const std::int64_t rr = std::min<std::int64_t>(m.bbox[2], fx + w), rt = std::min<std::int64_t>(m.bbox[3], fy + h);
  const bool haveRegion = rl < rr && rb < rt;

  FrameIdentity id(m);
  const std::string backendAtStart = id.backendName();
  std::vector<float>* fb = req.q.q8 ? req.q.frameBuffer : nullptr;
  if (req.q.q8) {
    if (!fb) throw HostAcquireError("host acquisition: analysis capture needs a frame buffer");
    if (w > std::numeric_limits<int>::max() / 4 || h > std::numeric_limits<int>::max() / 4)
      throw HostAcquireError("host acquisition: frame extent exceeds the analysis conversion range");
    const std::uint64_t floats = checkedMul(checkedMul(static_cast<std::uint64_t>(w), static_cast<std::uint64_t>(h)), 4);
    try {
      fb->resize(static_cast<std::size_t>(floats));  // admission: checked product, clean failure on allocation
    } catch (const std::bad_alloc&) {
      throw HostAcquireError("host acquisition: not enough memory for one native frame (" + std::to_string(checkedMul(floats, 4)) + " bytes)");
    }
  }
  std::vector<std::uint8_t> scratch(static_cast<std::size_t>(checkedMul(static_cast<std::uint64_t>(w), kBytesPerNativePixel)));

  const int ix = static_cast<int>(rl), iy = static_cast<int>(rb), ir = static_cast<int>(rr), it = static_cast<int>(rt);
  const Clock::time_point tReq0 = Clock::now();
  if (haveRegion) iop->request(ix, iy, ir, it, want, 1);
  {
    // Interest (when a region exists) is scoped inside this block so it is released before the guard resets.
    struct OptInterest {
      DD::Image::Interest* p = nullptr;
      ~OptInterest() { delete p; }
    } interest;
    if (haveRegion) {
      interest.p = new Interest(*iop, ix, iy, ir, it, want, true);
      interest.p->unlock();  // per the reviewed pattern: encourage caching, rows are pulled with Row::get below
    }
    if (tm) tm->request += secondsBetween(tReq0, Clock::now());
    for (std::int64_t y = fy; y < fy + h; ++y) {
      stop();
      if (op->inErrorState() || op->hasError() || op->aborted()) upstream("while reading rows");
      // The row is assembled directly in its owned destination: the native frame buffer when one exists (Q capture), otherwise
      // the one-row scratch. Defined RGB/A, bounds and outside-bbox zeros are all written there once; the digest and the sink
      // read the same bytes (no second copy, no second host read).
      std::uint8_t* rowBuf = fb ? reinterpret_cast<std::uint8_t*>(fb->data()) + static_cast<std::size_t>((y - fy) * w) * kBytesPerNativePixel : scratch.data();
      const bool inRegion = haveRegion && y >= rb && y < rt;
      Clock::time_point t0 = Clock::now(), t1 = t0, t2;
      std::memset(rowBuf, 0, static_cast<std::size_t>(w) * kBytesPerNativePixel);
      if (inRegion) {
        Row row(ix, ir);
        t0 = Clock::now();
        row.get(*iop, static_cast<int>(y), ix, ir, want);
        t1 = Clock::now();
        if (tm) tm->rowPull += secondsBetween(t0, t1);
        upstream("while reading rows");
        for (int lane = 0; lane < (hasAlpha ? 4 : 3); ++lane) {
          const Channel z = lane == 0 ? Chan_Red : lane == 1 ? Chan_Green : lane == 2 ? Chan_Blue : Chan_Alpha;
          const float* src = row[z];  // indexable over [ix, ir); row buffers are shared, never retained
          for (std::int64_t x = rl; x < rr; ++x) {
            std::uint8_t* dst = rowBuf + static_cast<std::size_t>((x - fx) * kBytesPerNativePixel + lane * 4);
            std::memcpy(dst, src + x, 4);  // bit-exact copy; no clamp or conversion
          }
        }
      }
      if (sink && inRegion) sink(y, rl, rowBuf + static_cast<std::size_t>((rl - fx) * kBytesPerNativePixel), static_cast<std::size_t>(rr - rl));
      t2 = Clock::now();
      if (tm) tm->pack += secondsBetween(t1, t2);
      id.addPixels(rowBuf, static_cast<std::size_t>(w));
      if (tm) tm->identity += secondsBetween(t2, Clock::now());
    }
  }
  upstream("after the last row");  // no successful hash for a frame whose upstream read failed
  if (fb) {
    const Clock::time_point tq0 = Clock::now();
    bool nonFinite = false;
    buildAnalysisQ8(fb->data(), 4, static_cast<int>(w), static_cast<int>(h), true, req.q.color, req.q.q8, nonFinite);
    if (tm) tm->qBuild += secondsBetween(tq0, Clock::now());
    if (nonFinite) throw HostAcquireError("host acquisition: non-finite RGB in frame " + std::to_string(req.frame) + "; analysis refused");
  }
  const Clock::time_point tf0 = Clock::now();
  out.digest = id.finish();
  if (tm) {
    const std::string backendAtEnd = id.backendName();  // a mid-frame fallback shows as a difference
    if (backendAtStart != backendAtEnd) ++tm->mixedFrames;
    else if (backendAtEnd == "af_alg-sha256") ++tm->accelFrames;
    else ++tm->scalarFrames;
    tm->identity += secondsBetween(tf0, Clock::now());
    ++tm->frames;
    tm->bytes += checkedMul(checkedMul(static_cast<std::uint64_t>(w), static_cast<std::uint64_t>(h)), kBytesPerNativePixel);
  }
  return out;
}

NativeRowSink makeBufferSink(NativeFrameBuffer& buf) {
  return [&buf](std::int64_t y, std::int64_t x, const std::uint8_t* rgbaLE, std::size_t count) {
    if (buf.rgba.size() != checkedMul(checkedMul(static_cast<std::uint64_t>(buf.meta.format[2]), static_cast<std::uint64_t>(buf.meta.format[3])), 4))
      throw HostAcquireError("host acquisition: destination buffer is not the format size");
    const std::int64_t fx = buf.meta.format[0], fy = buf.meta.format[1], w = buf.meta.format[2], h = buf.meta.format[3];
    if (y < fy || y >= fy + h || x < fx || x + static_cast<std::int64_t>(count) > fx + w)
      throw HostAcquireError("host acquisition: row outside the destination buffer");
    float* dst = buf.rgba.data() + static_cast<std::size_t>(((y - fy) * w + (x - fx)) * 4);
    std::memcpy(dst, rgbaLE, count * kBytesPerNativePixel);
  };
}

void HostRoleCapture::add(const AcquiredFrame& f) {
  if (f.meta.role != role) throw HostAcquireError("host acquisition: frame role does not match the capture");
  frames.push_back(f.meta.frame);
  frameIdentity.push_back(f.digest);
  time.push_back(f.meta.time);
  local.push_back(f.local);
  metaText.push_back(nuke::metaText(f.meta));
}

Rational hostFpsRational(double fps) { return exactPositiveRational(fps, "root frame rate"); }

FrameTiming makeTiming(const HostRange& range, std::int64_t frame, const Rational& fps) {
  FrameTiming t;
  t.rangeFirst = range.first;
  t.rangeLast = range.last;
  t.fps = fps;
  // time = frame * den / num, reduced; overflow is checked (throws).
  const bool neg = frame < 0;
  const std::uint64_t mag = neg ? static_cast<std::uint64_t>(-frame) : static_cast<std::uint64_t>(frame);
  const std::int64_t num = static_cast<std::int64_t>(checkedMul(mag, static_cast<std::uint64_t>(fps.den)));
  const std::int64_t g = gcd64(num, fps.num);
  t.time = Rational{(neg ? -num : num) / (g ? g : 1), fps.num / (g ? g : 1)};
  if (num == 0) t.time = Rational{0, 1};
  t.timeOrigin = Rational{0, 1};  // U-D
  return t;
}

void captureRole(HostFrameAcquirer& acq, bool isTarget, int opInput, const HostRange& range, int view, const Rational& fps,
                 HostRoleCapture& out, const std::function<void(std::int64_t, std::int64_t)>& step) {
  out = HostRoleCapture();
  out.role = isTarget ? "target" : "source";
  const std::int64_t total = range.count();
  if (total <= 0) throw HostAcquireError("host acquisition: empty frame range for " + out.role);
  std::int64_t done = 0;
  for (std::int64_t f = range.first; f <= range.last; ++f) {
    HostFrameRequest req;
    req.isTarget = isTarget;
    req.opInput = opInput;
    req.frame = f;
    req.view = view;
    req.timing = makeTiming(range, f, fps);
    out.add(acq.acquire(req));
    if (step) step(++done, total);
  }
}

bool sameCapture(const HostRoleCapture& a, const HostRoleCapture& b, std::string* why) {
  auto fail = [&](const std::string& m) {
    if (why) *why = m;
    return false;
  };
  if (a.frames != b.frames) return fail(a.role + " frame set changed");
  for (std::size_t i = 0; i < a.frames.size(); ++i) {
    if (a.frameIdentity[i] != b.frameIdentity[i]) return fail(a.role + " frame " + std::to_string(a.frames[i]) + " pixels changed");
    if (a.metaText[i] != b.metaText[i]) return fail(a.role + " frame " + std::to_string(a.frames[i]) + " geometry/timing changed");
    if (a.local[i].haveHash != b.local[i].haveHash || a.local[i].hash != b.local[i].hash)
      return fail(a.role + " frame " + std::to_string(a.frames[i]) + " upstream hash changed");
  }
  if (a.sequence() != b.sequence()) return fail(a.role + " sequence identity changed");
  return true;
}


// ======================================================================================================================
// Analysis colour binding, private OpenCV policy, saved record
// ======================================================================================================================

bool readRootColorBinding(const DD::Image::Op* owner, AnalysisColorBinding& out, std::string& why) {
  using namespace DD::Image;
  Op* root = owner ? owner->rootOp() : nullptr;
  if (!root) {
    why = "the script root is unavailable, so the colour interpretation cannot be established";
    return false;
  }
  auto selected = [&](const char* name, std::string& value) {
    Knob* k = root->knob(name);
    if (!k) return false;
    Enumeration_KnobI* e = k->enumerationKnob();
    if (!e) return false;
    value = e->getSelectedItemString();
    return true;
  };
  std::string management, working;
  if (!selected("colorManagement", management) || !selected("workingSpaceLUT", working)) {
    why = "the root colorManagement/workingSpaceLUT settings could not be read, so the colour interpretation cannot be established";
    return false;
  }
  if (management != "Nuke") {
    why = "root colour management is '" + management + "'; only Nuke colour management with the linear working space is supported "
          "(OCIOColorSpace-based analysis conversion is not available in this build). Set the project colour management to Nuke/linear.";
    return false;
  }
  if (working != "linear") {
    why = "the Nuke working space is '" + working + "'; only 'linear' (Rec.709 primaries) is supported for analysis.";
    return false;
  }
  out.color = AnalysisColor::LinearRec709;
  out.identity = "colorManagement=Nuke;workingSpaceLUT=linear;transform=" + std::string(analysisColorName(out.color)) + "->BT709-OETF;luma=709-full;grid=640x360-area-topdown";
  return true;
}

std::string loadedModuleDirectory() {
#if !defined(_WIN32)
  Dl_info info;
  if (dladdr(reinterpret_cast<void*>(&loadedModuleDirectory), &info) && info.dli_fname) {
    char resolved[PATH_MAX];
    if (realpath(info.dli_fname, resolved)) {
      std::string p(resolved);
      const std::size_t slash = p.find_last_of('/');
      if (slash != std::string::npos) return p.substr(0, slash);
    }
  }
#endif
  return std::string();
}

bool ensureFastPolicy(std::string& why) {
  static std::mutex mu;
  std::lock_guard<std::mutex> lk(mu);
  FastPolicyRequest req;
  req.expectedLibraryDir = loadedModuleDirectory();
  FastPolicyIdentity id;
  std::string err;
  if (!initializeFastPolicy(req, id, err)) {
    why = "the private OpenCV computation policy could not be established (no OpenCV setting was changed): " + err;
    return false;
  }
  return true;
}

namespace {

const char kRecordMagic[] = "shiftloom.motion_alignment.nuke_record v2";
const char kRecordMagicV1[] = "shiftloom.motion_alignment.nuke_record v1";
const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string b64encode(const std::string& in) {
  std::string out;
  out.reserve((in.size() + 2) / 3 * 4);
  std::size_t i = 0;
  for (; i + 2 < in.size(); i += 3) {
    const unsigned v = (static_cast<unsigned char>(in[i]) << 16) | (static_cast<unsigned char>(in[i + 1]) << 8) | static_cast<unsigned char>(in[i + 2]);
    out += kB64[v >> 18]; out += kB64[(v >> 12) & 63]; out += kB64[(v >> 6) & 63]; out += kB64[v & 63];
  }
  if (i + 1 == in.size()) {
    const unsigned v = static_cast<unsigned char>(in[i]) << 16;
    out += kB64[v >> 18]; out += kB64[(v >> 12) & 63]; out += "==";
  } else if (i + 2 == in.size()) {
    const unsigned v = (static_cast<unsigned char>(in[i]) << 16) | (static_cast<unsigned char>(in[i + 1]) << 8);
    out += kB64[v >> 18]; out += kB64[(v >> 12) & 63]; out += kB64[(v >> 6) & 63]; out += '=';
  }
  return out;
}

bool b64decode(const std::string& in, std::string& out) {
  out.clear();
  int val[256];
  for (int& v : val) v = -1;
  for (int i = 0; i < 64; ++i) val[static_cast<unsigned char>(kB64[i])] = i;
  unsigned acc = 0;
  int bits = 0;
  std::size_t pad = 0;
  for (char c : in) {
    if (c == '\n' || c == '\r' || c == ' ') continue;
    if (c == '=') { ++pad; continue; }
    if (pad || val[static_cast<unsigned char>(c)] < 0) return false;
    acc = (acc << 6) | static_cast<unsigned>(val[static_cast<unsigned char>(c)]);
    bits += 6;
    if (bits >= 8) { bits -= 8; out += static_cast<char>((acc >> bits) & 0xff); }
  }
  return pad <= 2;
}

std::string pctEscape(const std::string& s) {
  std::string o;
  char b[4];
  for (unsigned char c : s) {
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-') o += static_cast<char>(c);
    else { std::snprintf(b, sizeof b, "%%%02X", c); o += b; }
  }
  return o.empty() ? std::string("%") : o;
}

bool pctUnescape(const std::string& s, std::string& o) {
  o.clear();
  if (s == "%") return true;
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (s[i] != '%') { o += s[i]; continue; }
    if (i + 3 > s.size()) return false;
    unsigned v = 0;
    if (std::sscanf(s.substr(i + 1, 2).c_str(), "%2x", &v) != 1) return false;
    o += static_cast<char>(v);
    i += 2;
  }
  return true;
}

}  // namespace

std::string encodeRecord(AnalysisColor color, const std::string& colorIdentity, const std::vector<ViewRecord>& views) {
  std::ostringstream o;
  o << kRecordMagic << "\n";
  o << "color " << static_cast<int>(color) << " " << pctEscape(colorIdentity) << "\n";
  o << "views " << views.size() << "\n";
  for (const ViewRecord& v : views) {
    const std::string text = serializeFastRecipe(v.result);
    o << "view " << v.view << " " << pctEscape(v.viewName) << " " << v.targetFirst << " " << v.targetLast << " " << v.sourceFirst << " " << v.sourceLast << " "
      << v.targetFormat[0] << " " << v.targetFormat[1] << " " << v.sourceFormat[0] << " " << v.sourceFormat[1] << " " << text.size() << "\n";
    o << text << "\n";
    for (int role = 0; role < 2; ++role) {
      const std::vector<std::uint64_t>& hs = role == 0 ? v.targetHash : v.sourceHash;
      o << "hashes " << (role == 0 ? "target" : "source") << " " << hs.size();
      for (std::uint64_t h : hs) o << " " << std::hex << h << std::dec;
      o << "\n";
    }
  }
  return b64encode(o.str());
}

namespace {

std::mutex g_recordMu;
std::list<std::pair<std::string, std::shared_ptr<const RecordState>>> g_records;  // small MRU of parsed immutable records

std::string sha256Hex(const std::string& text) {
  Sha256 sha;
  sha.update(text.data(), text.size());
  return toHex(sha.finish());
}

}  // namespace

std::shared_ptr<const RecordState> loadRecord(const std::string& text, std::string& why) {
  if (text.empty()) {
    why = "analysis required: no saved Motion Align record";
    return nullptr;
  }
  const std::string cacheKey = std::to_string(text.size()) + ":" + std::to_string(std::hash<std::string>()(text));
  {
    std::lock_guard<std::mutex> lk(g_recordMu);
    for (auto it = g_records.begin(); it != g_records.end(); ++it)
      if (it->first == cacheKey) {
        auto hit = it->second;
        g_records.splice(g_records.begin(), g_records, it);
        return hit;
      }
  }
  const std::string id = sha256Hex(text);
  std::string raw;
  if (!b64decode(text, raw)) {
    why = "the saved Motion Align record is damaged; run Analyze again";
    return nullptr;
  }
  std::istringstream is(raw);
  std::string line;
  auto bad = [&](const std::string& m) -> std::shared_ptr<const RecordState> {
    why = "the saved Motion Align record is unusable (" + m + "); run Analyze again";
    return nullptr;
  };
  if (!std::getline(is, line)) return bad("unsupported format");
  if (line == kRecordMagicV1) return bad("it carries no input bindings");
  if (line != kRecordMagic) return bad("unsupported format");
  auto st = std::make_shared<RecordState>();
  st->id = id;
  int colorInt = 0;
  {
    if (!std::getline(is, line)) return bad("color line");
    std::istringstream ls(line);
    std::string tag, ident;
    if (!(ls >> tag >> colorInt >> ident) || tag != "color" || colorInt < 0 || colorInt > 2 || !pctUnescape(ident, st->colorIdentity)) return bad("color line");
    st->color = static_cast<AnalysisColor>(colorInt);
  }
  std::size_t nviews = 0;
  {
    if (!std::getline(is, line)) return bad("views line");
    std::istringstream ls(line);
    std::string tag;
    if (!(ls >> tag >> nviews) || tag != "views" || nviews == 0 || nviews > 64) return bad("views line");
  }
  for (std::size_t i = 0; i < nviews; ++i) {
    if (!std::getline(is, line)) return bad("view line");
    std::istringstream ls(line);
    std::string tag, vname;
    ViewRecord v;
    std::size_t bytes = 0;
    if (!(ls >> tag >> v.view >> vname >> v.targetFirst >> v.targetLast >> v.sourceFirst >> v.sourceLast >> v.targetFormat[0] >> v.targetFormat[1] >> v.sourceFormat[0] >>
          v.sourceFormat[1] >> bytes) ||
        tag != "view" || !pctUnescape(vname, v.viewName) || bytes == 0 || bytes > raw.size())
      return bad("view line");
    std::string recipeText(bytes, '\0');
    is.read(&recipeText[0], static_cast<std::streamsize>(bytes));
    if (static_cast<std::size_t>(is.gcount()) != bytes) return bad("truncated recipe");
    std::getline(is, line);  // the separating newline
    std::string err;
    if (!parseFastRecipe(recipeText, v.result, err)) return bad(err);
    for (int role = 0; role < 2; ++role) {
      if (!std::getline(is, line)) return bad("hash line");
      std::istringstream hs(line);
      std::string tag, who;
      std::size_t n = 0;
      std::vector<std::uint64_t>& dst = role == 0 ? v.targetHash : v.sourceHash;
      const std::int64_t expect = role == 0 ? v.targetLast - v.targetFirst + 1 : v.sourceLast - v.sourceFirst + 1;
      if (!(hs >> tag >> who >> n) || tag != "hashes" || who != (role == 0 ? "target" : "source") || expect <= 0 || n != static_cast<std::size_t>(expect)) return bad("hash line");
      dst.resize(n);
      for (std::size_t q = 0; q < n; ++q)
        if (!(hs >> std::hex >> dst[q] >> std::dec)) return bad("hash value");
    }
    if (st->views.count(v.view)) return bad("duplicate view");
    const int key = v.view;
    st->views.emplace(key, std::move(v));
  }
  // Reopen / live policy binding: every view's saved policy must equal the current private policy.
  std::string perr;
  if (!ensureFastPolicy(perr)) {
    why = perr;
    return nullptr;
  }
  for (const auto& kv : st->views) {
    std::string diff;
    if (!fastPolicyMatches(kv.second.result.policy, diff)) {
      why = "the saved analysis was made under a different computation policy (" + diff + "); run Analyze again";
      return nullptr;
    }
  }
  std::shared_ptr<const RecordState> out = st;
  std::lock_guard<std::mutex> lk(g_recordMu);
  g_records.emplace_front(cacheKey, out);
  while (g_records.size() > 4) g_records.pop_back();
  return out;
}

// ======================================================================================================================
// Native render
// ======================================================================================================================

namespace {

// Describes the Iop that Nuke built for an input at its actual context (geometry only; timing is neutral for rendering).
void describeInput(DD::Image::Iop* iop, const char* role, FrameMeta& m, bool& hasAlpha) {
  using namespace DD::Image;
  iop->validate(true);  // the actual requested context: geometry/channel state is read only from a validated Iop
  if (iop->inErrorState() || iop->hasError()) throw HostAcquireError(std::string("render: the ") + role + " input is in an error state");
  refuseDirectRaw(iop, role);
  const OutputContext& ctx = iop->outputContext();
  m = FrameMeta();
  m.role = role;
  m.frame = static_cast<std::int64_t>(ctx.frame());
  m.rangeFirst = m.rangeLast = m.frame;
  m.time = Rational{0, 1};
  m.timeOrigin = Rational{0, 1};
  m.fps = Rational{1, 1};
  const Format& fmt = iop->format();
  m.format[0] = 0;
  m.format[1] = 0;
  m.format[2] = fmt.width();
  m.format[3] = fmt.height();
  m.par = exactPositiveRational(fmt.pixel_aspect(), "pixel aspect");
  if (ctx.translate_x() != 0.0f || ctx.translate_y() != 0.0f) throw HostAcquireError("render: proxy translation is not supported");
  m.proxy[0] = exactPositiveRational(static_cast<double>(ctx.scale_x()), "proxy scale x");
  m.proxy[1] = exactPositiveRational(static_cast<double>(ctx.scale_y()), "proxy scale y");
  m.view = OutputContext::viewname(ctx.view());
  const Iop::Info& info = iop->info();
  m.bbox[0] = info.x();
  m.bbox[1] = info.y();
  m.bbox[2] = info.r();
  m.bbox[3] = info.t();
  const ChannelSet present = iop->channels();
  if (!(present & Chan_Red) || !(present & Chan_Green) || !(present & Chan_Blue)) throw HostAcquireError("render: the " + std::string(role) + " image lacks R, G or B");
  hasAlpha = (present & Chan_Alpha);
  m.channels = hasAlpha ? "RGBA" : "RGB";
  validateMeta(m);
}

// Full-format RGBA32F (bottom-up, +0 outside bbox ∩ format, +0 alpha lane when absent) from an input Iop's requested rows.
void readInputFrame(DD::Image::Iop& iop, const FrameMeta& m, bool hasAlpha, std::vector<float>& rgba, const std::function<bool()>& cancelled) {
  using namespace DD::Image;
  const std::int64_t fx = m.format[0], fy = m.format[1], w = m.format[2], h = m.format[3];
  if (w > std::numeric_limits<int>::max() / 4 || h > std::numeric_limits<int>::max() / 4) throw HostAcquireError("render: frame extent exceeds the supported range");
  const std::uint64_t floats = checkedMul(checkedMul(static_cast<std::uint64_t>(w), static_cast<std::uint64_t>(h)), 4);
  try {
    rgba.assign(static_cast<std::size_t>(floats), 0.0f);
  } catch (const std::bad_alloc&) {
    throw HostAcquireError("render: not enough memory for one native frame (" + std::to_string(checkedMul(floats, 4)) + " bytes)");
  }
  const std::int64_t rl = std::max<std::int64_t>(m.bbox[0], fx), rb = std::max<std::int64_t>(m.bbox[1], fy);
  const std::int64_t rr = std::min<std::int64_t>(m.bbox[2], fx + w), rt = std::min<std::int64_t>(m.bbox[3], fy + h);
  if (rl >= rr || rb >= rt) return;
  ChannelSet want(Mask_RGB);
  if (hasAlpha) want += Chan_Alpha;
  for (std::int64_t y = rb; y < rt; ++y) {
    if (cancelled && cancelled()) throw Cancelled{};
    Row row(static_cast<int>(rl), static_cast<int>(rr));
    row.get(iop, static_cast<int>(y), static_cast<int>(rl), static_cast<int>(rr), want);
    for (int lane = 0; lane < (hasAlpha ? 4 : 3); ++lane) {
      const Channel z = lane == 0 ? Chan_Red : lane == 1 ? Chan_Green : lane == 2 ? Chan_Blue : Chan_Alpha;
      const float* src = row[z];
      float* dst = rgba.data() + static_cast<std::size_t>(((y - fy) * w + (rl - fx)) * 4 + lane);
      for (std::int64_t x = rl; x < rr; ++x, dst += 4) *dst = src[x];
    }
  }
  if (cancelled && cancelled()) throw Cancelled{};
  if (iop.inErrorState() || iop.hasError()) throw HostAcquireError("render: an upstream error occurred while reading input rows");
}

struct FrameEntry {
  std::chrono::steady_clock::time_point used = std::chrono::steady_clock::now();
  std::mutex m;
  bool ready = false;
  unsigned nd = 1;
  OptionKind kind = OptionKind::Direct;
  float u = 0.0f;
  FrameMeta targetMeta;
  NativeFrameBuffer donor[2];
  std::vector<float> field[2];  // verified, host (bottom-up) convention; kFieldFloats each (1,843,200 bytes)
};

std::mutex g_frameMu;
std::list<std::pair<std::string, std::shared_ptr<FrameEntry>>> g_frames;  // active frames only (small MRU)

std::shared_ptr<FrameEntry> frameEntry(const std::string& key) {
  std::lock_guard<std::mutex> lk(g_frameMu);
  const auto now = std::chrono::steady_clock::now();
  // Entries of expired jobs/nodes do not linger: anything idle for two minutes is dropped (in-flight renders keep their reference).
  for (auto it = g_frames.begin(); it != g_frames.end();) {
    if (now - it->second->used > std::chrono::minutes(2)) it = g_frames.erase(it);
    else ++it;
  }
  for (auto it = g_frames.begin(); it != g_frames.end(); ++it)
    if (it->first == key) {
      it->second->used = now;
      g_frames.splice(g_frames.begin(), g_frames, it);
      return it->second;
    }
  g_frames.emplace_front(key, std::make_shared<FrameEntry>());
  while (g_frames.size() > 3) g_frames.pop_back();
  return g_frames.front().second;
}

// A failed or interrupted entry is removed so the same frame can be prepared again from scratch.
void dropEntry(const std::string& key, const std::shared_ptr<FrameEntry>& e) {
  std::lock_guard<std::mutex> lk(g_frameMu);
  for (auto it = g_frames.begin(); it != g_frames.end(); ++it)
    if (it->first == key && it->second == e) {
      g_frames.erase(it);
      return;
    }
}

OptionKind toKind(FastMethod m) { return m == FastMethod::Direct ? OptionKind::Direct : m == FastMethod::SingleWarp ? OptionKind::SingleWarp : OptionKind::DoubleWarp; }

void prepareEntry(FrameEntry& e, const RenderJob& job, const std::function<bool()>& cancelled) {
  const FastRecipe& rc = *job.recipe;
  e.kind = toKind(rc.method);
  e.nd = rc.method == FastMethod::DoubleWarp ? 2u : 1u;
  e.u = static_cast<float>(1.0 - rc.blendWeight);  // renderDecision: out = (1-u)*donor[0] + u*donor[1]
  if (!job.target) throw HostAcquireError("render: the Target input is unavailable");
  bool alpha[2] = {false, false};
  for (unsigned k = 0; k < e.nd; ++k) {
    if (!job.donor[k]) throw HostAcquireError("render: a Source donor input is unavailable");
    describeInput(job.donor[k], "source", e.donor[k].meta, alpha[k]);
    if (e.donor[k].meta.frame != rc.donorFrame[k])
      throw HostAcquireError("render: the Source donor context is frame " + std::to_string(e.donor[k].meta.frame) + " but the analysis selected frame " +
                             std::to_string(rc.donorFrame[k]) + "; run Analyze again");
  }
  if (e.nd == 2 && e.donor[0].meta.channels != e.donor[1].meta.channels)
    throw HostAcquireError("render: the two Source donors have different channel sets (RGB vs RGBA); mixed donors are refused");
  bool tAlpha = false;
  describeInput(job.target, "target", e.targetMeta, tAlpha);
  // Fail on unsupported geometry before any pixel is read.
  for (unsigned k = 0; k < e.nd; ++k) makeGeometry(e.targetMeta, e.donor[k].meta);
  for (unsigned k = 0; k < e.nd; ++k) readInputFrame(*job.donor[k], e.donor[k].meta, alpha[k], e.donor[k].rgba, cancelled);
  if (e.kind == OptionKind::Direct) {
    if (cancelled && cancelled()) throw Cancelled{};  // an interrupted preparation is never promoted
    return;
  }

  // Warp / blend: regenerate each selected field from the exact Q conversion that solved the recipe, verify its digest.
  std::vector<std::uint8_t> targetQ(static_cast<std::size_t>(kProxyWidth) * kProxyHeight);
  {
    std::vector<float> tf;
    readInputFrame(*job.target, e.targetMeta, tAlpha, tf, cancelled);
    bool nonFinite = false;
    buildAnalysisQ8(tf.data(), 4, static_cast<int>(e.targetMeta.format[2]), static_cast<int>(e.targetMeta.format[3]), true, job.record->color, targetQ.data(), nonFinite);
    if (nonFinite) throw HostAcquireError("render: the Target frame has non-finite RGB; field regeneration refused");
  }
  std::vector<std::uint8_t> donorQ(targetQ.size());
  for (unsigned k = 0; k < e.nd; ++k) {
    bool nonFinite = false;
    buildAnalysisQ8(e.donor[k].rgba.data(), 4, static_cast<int>(e.donor[k].meta.format[2]), static_cast<int>(e.donor[k].meta.format[3]), true, job.record->color,
                    donorQ.data(), nonFinite);
    if (nonFinite) throw HostAcquireError("render: a Source donor frame has non-finite RGB; field regeneration refused");
    e.field[k].assign(kFieldFloats, 0.0f);
    std::string err;
    // No enclosing FastComputeRegion: the bridge takes its own. It verifies the digest on the top-down bytes first, then
    // converts to the host convention (row reverse + fy flip) exactly once.
    if (!regenerateFastHostField(targetQ.data(), donorQ.data(), rc.fieldDigest[k], e.field[k].data(), cancelled, err)) {
      if (cancelled && cancelled()) throw Cancelled{};
      throw HostAcquireError("render: the selected motion field could not be verified (" + err + "); run Analyze again");
    }
  }
  if (cancelled && cancelled()) throw Cancelled{};  // an interrupted preparation is never promoted
}

}  // namespace

void releaseRenderCaches() {
  std::lock_guard<std::mutex> lk(g_frameMu);
  g_frames.clear();
}

void requestRenderInputs(const RenderJob& job, int count) {
  using namespace DD::Image;
  const unsigned nd = job.recipe->method == FastMethod::DoubleWarp ? 2u : 1u;
  auto usable = [](Iop* i, const char* what) {
    if (!i) throw HostAcquireError(std::string("render: the ") + what + " input is not connected");
    i->validate(true);  // validated at its actual requested context before any info/channel/request-box read
    if (i->inErrorState() || i->hasError()) throw HostAcquireError(std::string("render: the ") + what + " input is in an error state");
  };
  for (unsigned k = 0; k < nd; ++k) {
    Iop* d = job.donor[k];
    usable(d, k == 0 ? "Source donor A" : "Source donor B");
    ChannelSet want(Mask_RGB);
    if (d->channels() & Chan_Alpha) want += Chan_Alpha;
    const Iop::Info& i = d->info();
    d->request(i.x(), i.y(), i.r(), i.t(), want, count);
  }
  if (job.recipe->method != FastMethod::Direct) {
    usable(job.target, "Target");
    const Iop::Info& i = job.target->info();
    job.target->request(i.x(), i.y(), i.r(), i.t(), ChannelSet(Mask_RGB), count);
  }
}

void verifyLiveBindings(const RenderJob& job) {
  const ViewRecord& v = *job.view;
  const FastRecipe& rc = *job.recipe;
  if (v.targetHash.size() != static_cast<std::size_t>(v.targetLast - v.targetFirst + 1) || v.sourceHash.size() != static_cast<std::size_t>(v.sourceLast - v.sourceFirst + 1))
    throw HostAcquireError("the saved analysis has no input bindings; run Analyze again");
  auto check = [&](DD::Image::Iop* i, const std::vector<std::uint64_t>& saved, std::int64_t first, std::int64_t frame, const char* what) {
    if (!i) throw HostAcquireError(std::string("render: the ") + what + " input is not connected");
    i->validate(true);
    const std::int64_t idx = frame - first;
    if (idx < 0 || idx >= static_cast<std::int64_t>(saved.size())) throw HostAcquireError(std::string("the ") + what + " frame " + std::to_string(frame) + " is outside the analysed range; run Analyze again");
    if (!i->haveHash()) throw HostAcquireError(std::string("the ") + what + " input has no usable hash; the analysis cannot be validated");
    if (i->hash().value() != saved[static_cast<std::size_t>(idx)])
      throw HostAcquireError(std::string("the ") + what + " changed since the analysis at frame " + std::to_string(frame) + "; run Analyze again");
  };
  check(job.target, v.targetHash, v.targetFirst, job.outFrame, "Target");
  const unsigned nd = rc.method == FastMethod::DoubleWarp ? 2u : 1u;
  for (unsigned k = 0; k < nd; ++k) check(job.donor[k], v.sourceHash, v.sourceFirst, rc.donorFrame[k], k == 0 ? "Source (donor A)" : "Source (donor B)");
}

void renderNativeRow(const RenderJob& job, int y, int x, int r, DD::Image::ChannelMask channels, DD::Image::Row& out, const std::function<bool()>& cancelled) {
  using namespace DD::Image;
  verifyLiveBindings(job);  // live validated hashes: a changed Target/Source never replays a stale recipe or cache
  const FastRecipe& rcp = *job.recipe;
  std::string key = job.nodeKey + "|" + job.record->id + "|" + std::to_string(job.outFrame) + "|" + std::to_string(job.outView) + "|t" + std::to_string(job.target->hash().value());
  for (unsigned k = 0; k < (rcp.method == FastMethod::DoubleWarp ? 2u : 1u); ++k) key += "|d" + std::to_string(rcp.donorFrame[k]) + ":" + std::to_string(job.donor[k]->hash().value());
  std::shared_ptr<FrameEntry> entry = frameEntry(key);
  {
    std::lock_guard<std::mutex> lk(entry->m);
    if (!entry->ready) {
      try {
        prepareEntry(*entry, job, cancelled);
        entry->ready = true;
      } catch (const Cancelled&) {
        dropEntry(key, entry);  // interrupted: never promoted, same-frame retry starts clean
        throw;
      } catch (const std::exception& e) {
        dropEntry(key, entry);
        throw HostAcquireError(e.what());
      }
    }
  }
  out.erase(channels);
  const FrameMeta& tm = entry->targetMeta;
  const std::int64_t fx = tm.format[0], fy = tm.format[1], w = tm.format[2], h = tm.format[3];
  if (y < fy || y >= fy + h) return;
  const std::int64_t cl = std::max<std::int64_t>(x, fx), cr = std::min<std::int64_t>(r, fx + w);
  if (cl >= cr) return;
  RenderDecisionInput in;
  in.kind = entry->kind;
  in.u = entry->u;
  in.region = Region{cl, y, cr, static_cast<std::int64_t>(y) + 1};
  in.targetIndex = job.recipe->targetIndex;
  in.targetMeta = &tm;
  in.wantOutputDigest = false;
  for (unsigned k = 0; k < entry->nd; ++k) {
    in.donors[k].sourceIndex = job.recipe->donorIndex[k];
    in.donors[k].frame = &entry->donor[k];
    in.donors[k].field = entry->kind == OptionKind::Direct ? nullptr : entry->field[k].data();
  }
  std::vector<float> buf(static_cast<std::size_t>(cr - cl) * 4);
  ReconstructionCounters counters;
  renderDecision(in, buf.data(), counters);
  for (int lane = 0; lane < 4; ++lane) {
    const Channel z = lane == 0 ? Chan_Red : lane == 1 ? Chan_Green : lane == 2 ? Chan_Blue : Chan_Alpha;
    if (!(ChannelSet(channels) & z)) continue;
    if (lane == 3 && entry->donor[0].meta.channels == "RGB") continue;  // RGB Source: no alpha channel is produced
    float* dst = out.writable(z);
    for (std::int64_t c = cl; c < cr; ++c) dst[c] = buf[static_cast<std::size_t>(c - cl) * 4 + lane];
  }
}

}  // namespace shiftloom::ma::nuke
