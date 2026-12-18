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
//    `Row::get` all go to that returned Iop; `input0()` is never used. The only other graph entry is the optional Match mask: Execute::generateOpGraphForInput(owner, 2, ctx)
//    (node input 2, zero op inputs), used by acquireMask/probeMask and never by validate/request/render.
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

#ifdef SHIFTLOOM_NUKE_FOLLOW
#include "nuke/FollowNuke.h"
#endif
#include <DDImage/Box.h>
#include <DDImage/Memory.h>
#include <DDImage/Enumeration_KnobI.h>
#include <DDImage/Knob.h>
#include <DDImage/Read.h>
#include <chrono>
#include <exception>
#include <cinttypes>
#include <DDImage/ChannelSet.h>
#include <DDImage/Execute.h>
#include <DDImage/Format.h>
#include <DDImage/Hash.h>
#include <DDImage/Interest.h>
#include <DDImage/Iop.h>
#include <DDImage/MetaData.h>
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
#include <filesystem>
#include <fstream>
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
    if ((h1 && a > (kLimit-h0)/h1) || (k1 && a > (kLimit-k0)/k1)) break;
    const std::int64_t h2 = a * h1 + h0, k2 = a * k1 + k0;
    if (h2 > kLimit || k2 > kLimit || h2 < 0 || k2 <= 0) break;  // h2 is 0 on the first step of a value below 1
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
void checkRoleAndIndex(const DD::Image::Op* owner, bool isTarget, int opInput, HostFrameAcquirer::Layout layout) {
  if (layout == HostFrameAcquirer::Layout::RepairSource) {
    if (isTarget || opInput != 0 || (owner->inputs() != 1 && owner->inputs() != 3))
      throw HostAcquireError("Frame Repair requires one Source input.");
    return;
  }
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

std::string followAcquireDiagnostic(const char* phase, bool isTarget, std::int64_t frame, int view,
                                    const DD::Image::Op* op, const DD::Image::Iop* validated,
                                    const std::string& reason) {
  std::string message = std::string("Follow ") + phase + " " + (isTarget ? "Target" : "Source") +
                        ", requested frame " + std::to_string(frame) + " view " + std::to_string(view);
  if (op) {
    const auto& ctx = op->outputContext();
    char returned[128];
    std::snprintf(returned, sizeof returned, ", returned frame %.17g view %d", ctx.frame(), ctx.view());
    message += returned;
  } else {
    message += ", returned context unavailable";
  }
  if (validated)
    message += ", observed extent " + std::to_string(validated->first_frame()) + ".." + std::to_string(validated->last_frame());
  else
    message += ", validated extent unavailable";
  return message + ": " + reason;
}

// A directly connected Read with raw enabled delivers untransformed data; the analysis conversion assumes colour-managed
// Nuke-linear pixels, so it is refused (no transform is inferred; indirect raw/OCIO paths are not detectable here).
void refuseDirectRaw(DD::Image::Op* op, const char* role) {
  if (const DD::Image::Read* rd = dynamic_cast<const DD::Image::Read*>(op))
    if (rd->raw()) throw HostAcquireError(std::string("the ") + role + " is a Read with raw enabled; analysis requires colour-managed (Nuke-linear) pixels");
}

}  // namespace

HostFrameAcquirer::HostFrameAcquirer(DD::Image::Op* owner, std::function<bool()> cancelled, Layout layout)
    : layout_(layout), owner_(owner), cancelled_(std::move(cancelled)) {
  if (!owner_) throw HostAcquireError("host acquisition: null owner op");
}

DD::Image::Op* HostFrameAcquirer::generate(int input, std::int64_t frame, int view) {
  const auto context = acquisitionContext(owner_, frame, view);
  if (layout_ == Layout::Follow) {
    // Follow indexes node inputs directly, never the flattened second donor.
    if (input != 0 && input != 1) throw HostAcquireError("Invalid Follow movie input.");
    return exec_.generateOpGraphForInput(owner_, input, context).op;
  }
  return exec_.generateOp(owner_, input, context);
}

HostFrameAcquirer::Probe HostFrameAcquirer::probe(int opInput, std::int64_t frame, int view) {
  using namespace DD::Image;
  const bool isTarget = opInput == 0;
  auto diagnostic = [&](const std::string& reason, const Op* op = nullptr, const Iop* validated = nullptr) {
    return HostAcquireError(layout_ == Layout::Follow
        ? followAcquireDiagnostic("probe", isTarget, frame, view, op, validated, reason) : reason);
  };
  try {
    checkRoleAndIndex(owner_, layout_ != Layout::RepairSource && isTarget, opInput, layout_);
  } catch (const HostAcquireError& e) {
    if (layout_ != Layout::Follow) throw;
    throw diagnostic(e.what());
  }
  if (owner_->aborted() || (cancelled_ && cancelled_())) throw Cancelled{};
  ResetGuard guard{exec_};
  Op* op = nullptr;
  try {
    op = generate(opInput, frame, view);
  } catch (const HostAcquireError& e) {
    if (layout_ != Layout::Follow) throw;
    throw diagnostic(e.what());
  }
  if (!op) throw diagnostic("host acquisition: generateOp returned no op for the requested input");
  Iop* iop = op->iop();
  if (!iop) throw diagnostic("host acquisition: the generated op is not an image op", op);
  op->validate(true);  // U-A
  if (owner_->aborted() || (cancelled_ && cancelled_())) throw Cancelled{};
  if (op->inErrorState() || op->hasError() || op->aborted())
    throw diagnostic("host acquisition: upstream op error while probing the frame (" +
                     contextDiagnostic(op, isTarget, opInput, frame, view, "error/abort state") + ")", op);
  const OutputContext& ctx = op->outputContext();
  if ((ctx.frame() != static_cast<double>(frame) &&
       (layout_ == Layout::Follow || !op->haveHash() || !std::isfinite(ctx.frame()) ||
        ctx.frame() != std::floor(ctx.frame()))) || ctx.view() != view) {
    char v[160];
    std::snprintf(v, sizeof v, "%s: requested %.17g returned %.17g", ctx.view() != view ? "view" : "frame",
                  ctx.view() != view ? static_cast<double>(view) : static_cast<double>(frame), ctx.view() != view ? static_cast<double>(ctx.view()) : ctx.frame());
    throw diagnostic("host acquisition: generated context differs from the requested frame/view while probing (" +
                     contextDiagnostic(op, isTarget, opInput, frame, view, v) + ")", op, iop);
  }
  Probe p;
  try {
    if (inspect_) inspect_(*iop, opInput, frame, view);
    p.haveHash = op->haveHash();
    p.hash = op->hash().value();
    p.range.first = iop->first_frame();
    p.range.last = iop->last_frame();
    p.width = iop->format().width();
    p.height = iop->format().height();
    p.par = exactPositiveRational(iop->format().pixel_aspect(), "pixel aspect");
    const auto rateKey = DD::Image::MetaData::FRAME_RATE;
    const double mediaFps = iop->fetchMetaData(rateKey).getDouble(rateKey);
    if (std::isfinite(mediaFps) && mediaFps > 0.0) p.mediaFps = mediaFps;
#ifdef SHIFTLOOM_NUKE_FOLLOW
  } catch (const UnsettledWorker&) {
    throw;
#endif
  } catch (const std::exception& e) {
    if (layout_ != Layout::Follow) throw;
    throw diagnostic(e.what(), op, iop);
  }
  return p;
}

HostRange HostFrameAcquirer::rangeOf(int opInput, std::int64_t frame, int view) { return probe(opInput, frame, view).range; }

namespace {
void describeInput(DD::Image::Iop* iop, const char* role, FrameMeta& m, bool& hasAlpha);
}  // namespace

namespace {
// Field-by-field metadata identity of one frame (the identity-only recheck of verifyFrame).
bool sameRational(const Rational& a, const Rational& b) { return a.num == b.num && a.den == b.den; }
bool sameFrameMeta(const FrameMeta& a, const FrameMeta& b) {
  return a.role == b.role && a.frame == b.frame && a.rangeFirst == b.rangeFirst && a.rangeLast == b.rangeLast &&
         sameRational(a.time, b.time) && sameRational(a.timeOrigin, b.timeOrigin) && sameRational(a.fps, b.fps) &&
         sameRational(a.par, b.par) && a.view == b.view && sameRational(a.proxy[0], b.proxy[0]) &&
         sameRational(a.proxy[1], b.proxy[1]) && std::equal(a.format, a.format + 4, b.format) &&
         std::equal(a.bbox, a.bbox + 4, b.bbox) && a.channels == b.channels;
}
}  // namespace

bool HostFrameAcquirer::verifyFrame(const HostFrameRequest& req, const FrameMeta& captured,
                                    const HostLocalIdentity& local, const Digest& digest) {
  bool representative = false;
  const auto current = read(req, {}, &captured, representative);
  // identityOnly reads no pixels: the frame is compared by graph hash and metadata, never by its digest.
  const bool changed = req.identityOnly ? !sameFrameMeta(current.meta, captured) : current.digest != digest;
  if (!local.haveHash || current.local.hash != local.hash || changed) {
    if (layout_ == Layout::Follow) {
      const auto role = req.isTarget ? "Target" : "Source";
      const auto context = representative && current.local.frame == req.frame
          ? std::string("returned a representative frame outside the integer reporting range")
          : "returned frame " + std::to_string(current.local.frame);
      const auto identity = !local.haveHash ? "captured graph hash unavailable" :
          current.local.hash != local.hash ? "graph identity changed" : "canonical frame identity changed";
      throw HostAcquireError(std::string("Follow publication identity recheck ") + role + ", requested frame " +
          std::to_string(req.frame) + " view " + std::to_string(req.view) + ", " + context + " view " +
          std::to_string(current.local.view) + ", selected request timing bounds " + std::to_string(req.timing.rangeFirst) + ".." +
          std::to_string(req.timing.rangeLast) + ": " + identity + ".");
    }
    throw HostAcquireError(std::string(req.isTarget ? "Target" : "Source") + " changed at frame " +
                           std::to_string(req.frame) + " during analysis. Analyze again.");
  }
  return req.identityOnly ? false : representative;  // identity-only: no frame was verified by its pixels
}

bool HostFrameAcquirer::maskConnected() const {
  using namespace DD::Image;
  const OpGraphLocation loc = owner_->nodeInputConnection(kMaskNodeInput, Op::OUTPUT_OP);
  return loc.op != nullptr;
}

namespace {
// Generates and validates the Match-mask graph at the requested native Target frame/view. The caller owns the Execute scope reset.
DD::Image::Iop* generateMaskIop(DD::Image::Execute& exec, DD::Image::Op* owner, const std::function<bool()>& cancelled, std::int64_t frame, int view,
                                DD::Image::Op*& opOut) {
  using namespace DD::Image;
  const std::string at = "Match mask at Target frame " + std::to_string(frame);
  if (owner->aborted() || (cancelled && cancelled())) throw Cancelled{};
  OpGraphLocation loc = exec.generateOpGraphForInput(owner, HostFrameAcquirer::kMaskNodeInput, acquisitionContext(owner, frame, view));
  Op* op = loc.op;
  if (!op) throw HostAcquireError(at + ": the Match mask input is not connected or returned no op");
  Iop* iop = op->iop();
  if (!iop) throw HostAcquireError(at + ": the Match mask is not an image");
  op->validate(true);
  if (owner->aborted() || (cancelled && cancelled())) throw Cancelled{};
  if (op->inErrorState() || op->hasError() || op->aborted()) throw HostAcquireError(at + ": the Match mask has an upstream error");
  // Only the view is checked: the host graph (Roto animation, TimeOffset, ...) decides which frame it evaluates.
  if (op->outputContext().view() != view) throw HostAcquireError(at + ": the Match mask returned a different view");
  opOut = op;
  return iop;
}
}  // namespace

HostFrameAcquirer::MaskFrame HostFrameAcquirer::probeMask(std::int64_t frame, int view) {
  using namespace DD::Image;
  ResetGuard guard{exec_};
  Op* op = nullptr;
  Iop* iop = generateMaskIop(exec_, owner_, cancelled_, frame, view, op);
  MaskFrame m;
  m.haveHash = op->haveHash();
  m.hash = op->hash().value();
  m.hasAlpha = (iop->channels() & Chan_Alpha);
  m.width = iop->format().width();
  m.height = iop->format().height();
  return m;
}

HostFrameAcquirer::MaskFrame HostFrameAcquirer::acquireMask(const FrameMeta& tm, std::int64_t frame, int view, std::vector<float>& buf, std::uint64_t maxFloats, std::uint8_t* plane, bool fullMask, perf::MaskChannel channel) {
  return acquireMaskImpl(&tm, frame, view, buf, maxFloats, plane, fullMask, channel);
}

// Evaluated-input mask (plan R4 C7, T31): the mask keeps its own format; no Target display-geometry rule and no reserved-scratch
// capacity rule applies (the canvas placement maps it). `witness` = digest verification only (one row of scratch, no raster).
HostFrameAcquirer::MaskFrame HostFrameAcquirer::acquireMaskNative(std::int64_t frame, int view, std::vector<float>& buf,
                                                                  perf::MaskChannel channel, bool witness) {
  return acquireMaskImpl(nullptr, frame, view, buf, std::numeric_limits<std::uint64_t>::max(), nullptr, !witness, channel);
}

// `targetMeta == nullptr` is the evaluated-input form (acquireMaskNative). With a Target the Alpha path is exactly the previous body.
HostFrameAcquirer::MaskFrame HostFrameAcquirer::acquireMaskImpl(const FrameMeta* targetMeta, std::int64_t frame, int view, std::vector<float>& buf, std::uint64_t maxFloats, std::uint8_t* plane, bool fullMask, perf::MaskChannel channel) {
  using namespace DD::Image;
  const bool luma = channel == perf::MaskChannel::Luma;

  ResetGuard guard{exec_};  // runs last, after the Interest below is gone
  Op* op = nullptr;
  Iop* iop = generateMaskIop(exec_, owner_, cancelled_, frame, view, op);
  const std::string at = "Match mask at Target frame " + std::to_string(frame);
  if (!op->haveHash()) throw HostAcquireError(at + ": the Match mask has no meaningful hash; frame not accepted");
  MaskFrame mf;
  mf.haveHash = true;
  mf.hash = op->hash().value();
  const Format& fmt = iop->format();
  mf.width = fmt.width();
  mf.height = fmt.height();
  mf.hasAlpha = (iop->channels() & Chan_Alpha);
  // C7: a frame outside a multi-frame mask input's range is transparent (mask-absent); single-frame generators are not ranged.
  const bool outside = !inspect_ && iop->first_frame() < iop->last_frame() && (frame < iop->first_frame() || frame > iop->last_frame());
  if (outside) mf.hasAlpha = true;
  const OutputContext& ctx = op->outputContext();
  if (ctx.translate_x() != 0.0f || ctx.translate_y() != 0.0f) throw HostAcquireError(at + ": proxy translation is not representable");
  // Same display aspect as the Target (format x pixel aspect), exactly the rule the renderer applies between Target and Source.
  FrameMeta mm;
  mm.format[0] = 0; mm.format[1] = 0; mm.format[2] = fmt.width(); mm.format[3] = fmt.height();
  mm.par = exactPositiveRational(fmt.pixel_aspect(), "Match mask pixel aspect");
  if (targetMeta) {
    const FrameMeta& tm = *targetMeta;
    try {
      (void)makeGeometry(tm, mm);
    } catch (const std::exception& e) {
      throw HostAcquireError(at + ": the Match mask does not fit the Target (" + e.what() + "); put the mask in the Target format");
    }
    if (inspect_ && (!mf.hasAlpha || fmt.x() || fmt.y() || ctx.scale_x() != 1 || ctx.scale_y() != 1 ||
        mf.width != tm.format[2] || mf.height != tm.format[3] || iop->x() < 0 || iop->y() < 0 ||
        iop->r() > mf.width || iop->t() > mf.height))
      throw HostAcquireError("Follow requires full-scale mask alpha in the Target format.");
  }
  if (plane) std::memset(plane, 0, kProxyWidth * kProxyHeight);
  if (luma && !outside) {
    const ChannelSet present = iop->channels();
    if (!(present & Chan_Red) || !(present & Chan_Green) || !(present & Chan_Blue))
      throw HostAcquireError(at + ": the Match mask lacks R, G or B; Luma needs the delivered colour");
  } else if (!mf.hasAlpha) {
    return mf;  // no alpha: unguided, nothing to read
  }
  const std::int64_t w = mm.format[2], h = mm.format[3];
  if (w > std::numeric_limits<int>::max() / 4 || h > std::numeric_limits<int>::max() / 4) throw HostAcquireError(at + ": the Match mask extent exceeds the supported range");
  const std::uint64_t floats = checkedMul(static_cast<std::uint64_t>(w), static_cast<std::uint64_t>(h));
  try {
    const auto needed = (plane || fullMask) ? floats : static_cast<std::uint64_t>(w);
    if (floats > maxFloats || (targetMeta && needed > buf.capacity())) throw HostAcquireError(at + ": mask exceeds the reserved dimensions");
    buf.assign(static_cast<std::size_t>(needed), 0.0f);
  } catch (const std::bad_alloc&) {
    throw HostAcquireError(at + ": not enough memory for the Match mask (" + std::to_string(checkedMul(floats, 4)) + " bytes)");
  }
  const Iop::Info& info = iop->info();
  const std::int64_t rl = std::max<std::int64_t>(info.x(), 0), rb = std::max<std::int64_t>(info.y(), 0);
  const std::int64_t rr = std::min<std::int64_t>(info.r(), w), rt = std::min<std::int64_t>(info.t(), h);
  const bool covered = !outside && rl < rr && rb < rt;
  const ChannelSet want = luma ? ChannelSet(Mask_RGB) : ChannelSet(Chan_Alpha);
  const int ix = static_cast<int>(rl), ir = static_cast<int>(rr);
  std::unique_ptr<Interest> interest;
  if (covered) {
    iop->request(ix, static_cast<int>(rb), ir, static_cast<int>(rt), want, 1);
    interest.reset(new Interest(*iop, ix, static_cast<int>(rb), ir, static_cast<int>(rt), want, true));
    interest->unlock();
  }
  Sha256 alpha;
  for (std::int64_t y = 0; y < h; ++y) {
    if (owner_->aborted() || (cancelled_ && cancelled_())) throw Cancelled{};
    float* dst = buf.data() + ((plane || fullMask) ? y * w : 0);
    // The witness needs just one row. Include the same zero padding as capture.
    if (!plane && !fullMask) std::fill_n(dst, w, 0.0f);
    if (covered && y >= rb && y < rt) {
      if (op->inErrorState() || op->hasError() || op->aborted()) throw HostAcquireError(at + ": the Match mask has an upstream error while reading");
      Row row(ix, ir);
      row.get(*iop, static_cast<int>(y), ix, ir, want);
      if (owner_->aborted() || (cancelled_ && cancelled_())) throw Cancelled{};
      if (op->inErrorState() || op->hasError() || op->aborted()) throw HostAcquireError(at + ": the Match mask has an upstream error while reading");
      if (luma) {
        // C7: Rec.709 luma of the delivered RGB (no unpremultiply); a non-finite result is 0.
        const float* sr = row[Chan_Red];
        const float* sg = row[Chan_Green];
        const float* sb = row[Chan_Blue];
        for (std::int64_t x = rl; x < rr; ++x) {
          const float v = 0.2126f * sr[x] + 0.7152f * sg[x] + 0.0722f * sb[x];
          dst[x] = std::isfinite(v) ? v : 0.0f;
        }
      } else {
        const float* src = row[Chan_Alpha];
        for (std::int64_t x = rl; x < rr; ++x) {
          if (!std::isfinite(src[x])) throw HostAcquireError(at + ": the Match mask alpha is not finite");
          dst[x] = src[x];
        }
      }
    }
    alpha.update(dst, static_cast<std::size_t>(w) * sizeof(float));
  }
  interest.reset();
  if (op->inErrorState() || op->hasError() || op->aborted()) throw HostAcquireError(at + ": the Match mask has an upstream error after reading");
  mf.alphaDigest = alpha.finish();
  if (!plane) return mf;
  bool nonFinite = false;
  buildMaskPlane8(buf.data(), static_cast<int>(w), static_cast<int>(h), true, plane, nonFinite);
  if (nonFinite) throw HostAcquireError(at + ": the Match mask alpha is not finite");
  return mf;
}

AcquiredFrame HostFrameAcquirer::acquire(const HostFrameRequest& req, const NativeRowSink& sink) {
  bool representative = false;
  return read(req, sink, nullptr, representative);
}

AcquiredFrame HostFrameAcquirer::read(const HostFrameRequest& req, const NativeRowSink& sink,
                                      const FrameMeta* expected, bool& representative) {
  using namespace DD::Image;
  Op* op = nullptr;
  const Iop* validated = nullptr;
  auto diagnostic = [&](const std::string& reason) {
    return HostAcquireError(layout_ == Layout::Follow
        ? followAcquireDiagnostic(expected ? "publication reread" : "acquisition", req.isTarget, req.frame,
                                  req.view, op, validated, reason) : reason);
  };
  {
    const std::uint16_t one = 1;
    std::uint8_t first;
    std::memcpy(&first, &one, 1);
    if (first != 1) throw diagnostic("host acquisition: big-endian hosts are not supported");
  }
  try {
    checkRoleAndIndex(owner_, req.isTarget, req.opInput, layout_);
  } catch (const HostAcquireError& e) {
    if (layout_ != Layout::Follow) throw;
    throw diagnostic(e.what());
  }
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
  try {
    op = generate(req.opInput, req.frame, req.view);
  } catch (const HostAcquireError& e) {
    if (layout_ != Layout::Follow) throw;
    throw diagnostic(e.what());
  }
  if (tm) tm->generate += secondsBetween(tGen0, Clock::now());
  if (!op) throw diagnostic("host acquisition: generateOp returned no op for the requested input/frame/view");
  Iop* iop = op->iop();
  if (!iop) throw diagnostic("host acquisition: the generated op is not an image op");

  // Nuke can share a hashed Op across identical frames, for example the
  // first frame and a playhead before the clip. Repair compares the
  // evaluated pixels at each requested timeline position,
  // then verifies every capture again before publishing.
  const OutputContext& ctx = op->outputContext();
  representative = ctx.frame() != static_cast<double>(req.frame);
  if ((representative && !expected && layout_ == Layout::Follow) || ctx.view() != req.view || !std::isfinite(ctx.frame()) ||
      ctx.frame() != std::floor(ctx.frame())) {
    // Diagnostic only: values already held by the returned op; no extra frames, rows or graph changes.
    char v[160];
    std::snprintf(v, sizeof v, "%s: requested %.17g returned %.17g", ctx.view() != req.view ? "view" : "frame",
                  ctx.view() != req.view ? static_cast<double>(req.view) : static_cast<double>(req.frame), ctx.view() != req.view ? static_cast<double>(ctx.view()) : ctx.frame());
    throw diagnostic("host acquisition: generated context differs from the requested frame/view (" + contextDiagnostic(op, req.isTarget, req.opInput, req.frame, req.view, v) + ")");
  }

  const Clock::time_point tVal0 = Clock::now();
  op->validate(true);  // U-A
  if (tm) tm->validate += secondsBetween(tVal0, Clock::now());
  auto upstream = [&](const char* when) {
    stop();
    if (op->inErrorState() || op->hasError() || op->aborted()) {
      validated = nullptr;
      throw diagnostic(std::string("host acquisition: upstream op error ") + when + " (frame " + std::to_string(req.frame) + ")");
    }
  };
  upstream("after validate");
  validated = iop;
  const bool followExtentInspected = layout_ == Layout::Follow && inspect_;
  try {
    if (inspect_) inspect_(*iop, req.opInput, req.frame, req.view);
    refuseDirectRaw(op, req.isTarget ? "Target" : "Source");
#ifdef SHIFTLOOM_NUKE_FOLLOW
  } catch (const UnsettledWorker&) {
    throw;
#endif
  } catch (const std::exception& e) {
    if (layout_ != Layout::Follow) throw;
    throw diagnostic(e.what());
  }
  if (!op->haveHash()) throw diagnostic("host acquisition: generated op has no meaningful hash; frame not accepted");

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
  try {
    m.par = exactPositiveRational(fmt.pixel_aspect(), "pixel aspect");
    if (ctx.translate_x() != 0.0f || ctx.translate_y() != 0.0f)
      throw HostAcquireError("host acquisition: proxy translation is not representable in the canonical proxy scale");
    m.proxy[0] = exactPositiveRational(static_cast<double>(ctx.scale_x()), "proxy scale x");
    m.proxy[1] = exactPositiveRational(static_cast<double>(ctx.scale_y()), "proxy scale y");
  } catch (const HostAcquireError& e) {
    if (layout_ != Layout::Follow) throw;
    throw diagnostic(e.what());
  }
  m.view = OutputContext::viewname(ctx.view());

  const Iop::Info& info = iop->info();
  m.bbox[0] = info.x();
  m.bbox[1] = info.y();
  m.bbox[2] = info.r();
  m.bbox[3] = info.t();

  const ChannelSet present = iop->channels();
  if (!(present & Chan_Red) || !(present & Chan_Green) || !(present & Chan_Blue))
    throw diagnostic("host acquisition: the returned image lacks R, G or B");
  const bool hasAlpha = (present & Chan_Alpha);
  m.channels = hasAlpha ? "RGBA" : "RGB";
  ChannelSet want(Mask_RGB);
  if (hasAlpha) want += Chan_Alpha;

  try {
    validateMeta(m);
  } catch (const std::exception& e) {
    throw diagnostic(std::string("host acquisition: invalid frame context: ") + e.what());
  }

  // Check dimensions before allocating the scanline. The canonical digest
  // also covers bbox, channels, placement, view, pixel aspect and timing.
  if (expected) {
    if (!followExtentInspected &&
        (iop->first_frame() != req.timing.rangeFirst || iop->last_frame() != req.timing.rangeLast)) {
      if (layout_ == Layout::Follow)
        throw diagnostic("Observed extent differs from captured selected bounds " + std::to_string(req.timing.rangeFirst) +
                         ".." + std::to_string(req.timing.rangeLast) + ".");
      throw diagnostic("Input range, format or proxy changed during analysis.");
    }
    if (m.format[2] != expected->format[2] || m.format[3] != expected->format[3] ||
        m.proxy[0].num != 1 || m.proxy[0].den != 1 || m.proxy[1].num != 1 || m.proxy[1].den != 1) {
      if (layout_ == Layout::Follow) {
        const auto dimensions = [](const FrameMeta& meta) {
          return std::to_string(meta.format[2]) + " x " + std::to_string(meta.format[3]);
        };
        throw diagnostic("Input format or proxy no longer matches the capture (observed format " + dimensions(m) +
                         ", captured " + dimensions(*expected) + "; observed proxy " + std::to_string(m.proxy[0].num) +
                         "/" + std::to_string(m.proxy[0].den) + " x " + std::to_string(m.proxy[1].num) + "/" +
                         std::to_string(m.proxy[1].den) + ", required full scale).");
      }
      throw diagnostic("Input range, format or proxy changed during analysis.");
    }
  }
  if (layout_ == Layout::RepairSource) {
    if (!req.admit || fmt.x() || fmt.y() || ctx.scale_x() != 1 || ctx.scale_y() != 1 ||
        iop->first_frame() != m.rangeFirst || iop->last_frame() != m.rangeLast ||
        req.frame < m.rangeFirst || req.frame > m.rangeLast)
      throw diagnostic("Frame Repair requires a fixed Source range and full scale with zero format origin.");
    req.admit(m);
  }
  out.local.haveHash = true;
  out.local.hash = op->hash().value();
  out.local.opInput = req.opInput;
  out.local.frame = req.frame;
  if (layout_ == Layout::Follow && expected && representative) {
    // The publication verifier uses this value only for the refusal message.
    // The exact-context gate above already established an integral host frame.
    constexpr double limit = 0x1p63;
    if (ctx.frame() >= -limit && ctx.frame() < limit)
      out.local.frame = static_cast<std::int64_t>(ctx.frame());
  }
  out.local.view = req.view;
  out.local.viewName = m.view;
  if (req.identityOnly) return out;  // graph identity and metadata only: no buffer, Interest or row is touched

  const std::int64_t fx = m.format[0], fy = m.format[1], w = m.format[2], h = m.format[3];
  // Region actually read: bbox ∩ format. Everything else is +0 by the identity contract.
  const std::int64_t rl = std::max<std::int64_t>(m.bbox[0], fx), rb = std::max<std::int64_t>(m.bbox[1], fy);
  const std::int64_t rr = std::min<std::int64_t>(m.bbox[2], fx + w), rt = std::min<std::int64_t>(m.bbox[3], fy + h);
  const bool haveRegion = rl < rr && rb < rt;

  FrameIdentity id(m);
  const std::string backendAtStart = id.backendName();
  std::vector<float>* fb = req.q.q8 ? req.q.frameBuffer : nullptr;
  if (req.q.q8) {
    if (!fb) throw diagnostic("host acquisition: analysis capture needs a frame buffer");
    if (w > std::numeric_limits<int>::max() / 4 || h > std::numeric_limits<int>::max() / 4)
      throw diagnostic("host acquisition: frame extent exceeds the analysis conversion range");
    const std::uint64_t floats = checkedMul(checkedMul(static_cast<std::uint64_t>(w), static_cast<std::uint64_t>(h)), 4);
    try {
      if (floats > fb->capacity()) throw diagnostic("Frame exceeds the reserved analysis dimensions.");
      fb->resize(static_cast<std::size_t>(floats));  // admission: checked product, clean failure on allocation
    } catch (const std::bad_alloc&) {
      throw diagnostic("host acquisition: not enough memory for one native frame (" + std::to_string(checkedMul(floats, 4)) + " bytes)");
    }
  }
  std::vector<std::uint8_t> scratch(fb ? 0 : static_cast<std::size_t>(checkedMul(static_cast<std::uint64_t>(w), kBytesPerNativePixel)));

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
    if (nonFinite) throw diagnostic("host acquisition: non-finite RGB in frame " + std::to_string(req.frame) + "; analysis refused");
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

// ---- evaluated-input FrameReader (see MotionAlignNuke.h) -----------------------------------------------------------------------

EvaluatedReader::EvaluatedReader(HostFrameAcquirer& acq, int view, const Rational& fps, const HostRange& targetRange,
                                 const HostRange& sourceRange, perf::MaskChannel channel)
    : acq_(acq), view_(view), fps_(fps), range_{targetRange, sourceRange}, channel_(channel), thread_(std::this_thread::get_id()) {}

bool EvaluatedReader::read(perf::Role role, std::int64_t frame, perf::Picture& out, std::string&) {
  if (std::this_thread::get_id() != thread_ || pending_) throw HostAcquireError("Invalid evaluated read sequence.");
  const int slot = role == perf::Role::Source ? 1 : 0;
  const HostRange& range = range_[slot];
  if (frame < range.first || frame > range.last)
    throw HostAcquireError(std::string(role == perf::Role::Source ? "Source" : "Target") + " frame " + std::to_string(frame) +
                           " is outside the analysed range.");
  out = perf::Picture();
  if (role == perf::Role::Mask) {
    // The mask is read at the Target frame f it guides.
    const auto mf = acq_.acquireMaskNative(frame, view_, maskScratch_, channel_);
    if (channel_ == perf::MaskChannel::Alpha && !mf.hasAlpha)
      throw HostAcquireError("Custom Mask: the mask has no alpha. Choose Luma.");
    if (mf.width <= 0 || mf.height <= 0 || mf.width > std::numeric_limits<std::uint32_t>::max() ||
        mf.height > std::numeric_limits<std::uint32_t>::max())
      throw HostAcquireError("Custom Mask: the mask format is not usable.");
    const std::size_t w = static_cast<std::size_t>(mf.width), h = static_cast<std::size_t>(mf.height);
    if (maskScratch_.size() != checkedMul(w, h)) throw HostAcquireError("Custom Mask: the mask raster has an unexpected size.");
    const auto seen = masks_.find(frame);
    if (seen == masks_.end()) {
      masks_.emplace(frame, mf);
    } else if (!seen->second.haveHash || seen->second.hash != mf.hash || seen->second.alphaDigest != mf.alphaDigest ||
               seen->second.width != mf.width || seen->second.height != mf.height) {
      throw HostAcquireError("Match mask changed at Target frame " + std::to_string(frame) + " during analysis. Analyze again.");
    }
    try {
      out.rgba.assign(checkedMul(checkedMul(w, h), 4), 0.0f);
    } catch (const std::bad_alloc&) {
      throw HostAcquireError("Custom Mask: not enough memory for the mask raster.");
    }
    out.width = out.formatWidth = static_cast<std::uint32_t>(w);
    out.height = out.formatHeight = static_cast<std::uint32_t>(h);
    out.scalarMask = true;
    out.alpha = perf::Alpha::None;
    for (std::size_t y = 0; y < h; ++y)  // one vertical flip: Nuke rows are bottom-up
      for (std::size_t x = 0; x < w; ++x) out.rgba[4 * ((h - 1 - y) * w + x)] = maskScratch_[y * w + x];
  } else {
    const std::string name = slot ? "Source" : "Target";
    const auto probe = acq_.probe(slot, frame, view_);  // generate + validate + hash/range/format; no pixel read
    if (probe.range.first != range.first || probe.range.last != range.last)
      throw HostAcquireError("Input range, format or proxy changed during analysis.");
    if (probe.width <= 0 || probe.height <= 0 || probe.width > std::numeric_limits<std::uint32_t>::max() ||
        probe.height > std::numeric_limits<std::uint32_t>::max())
      throw HostAcquireError(name + " format is not usable.");
    const std::int64_t W = probe.width, H = probe.height;
    try {
      out.rgba.assign(checkedMul(checkedMul(static_cast<std::uint64_t>(W), static_cast<std::uint64_t>(H)), 4), 0.0f);
    } catch (const std::bad_alloc&) {
      throw HostAcquireError("not enough memory for one native frame (" + std::to_string(checkedMul(checkedMul(static_cast<std::uint64_t>(W), static_cast<std::uint64_t>(H)), 16)) + " bytes)");
    }
    HostFrameRequest req;
    req.isTarget = slot == 0;
    req.opInput = slot;
    req.frame = frame;
    req.view = view_;
    req.timing = makeTiming(range, frame, fps_);
    float* base = out.rgba.data();
    auto acquired = acq_.acquire(req, [&](std::int64_t y, std::int64_t x, const std::uint8_t* src, std::size_t count) {
      if (y < 0 || y >= H || x < 0 || x > W || count > static_cast<std::size_t>(W - x))
        throw HostAcquireError("host acquisition: row outside the native format");
      std::memcpy(base + 4 * ((H - 1 - y) * W + x), src, kBytesPerNativePixel * count);
    });
    if (acquired.meta.format[2] != W || acquired.meta.format[3] != H)
      throw HostAcquireError("Input range, format or proxy changed during analysis.");
    const auto seen = frames_[slot].find(frame);
    if (seen == frames_[slot].end()) {
      frames_[slot].emplace(frame, acquired);
    } else if (!seen->second.local.haveHash || seen->second.local.hash != acquired.local.hash ||
               seen->second.digest != acquired.digest || metaText(seen->second.meta) != metaText(acquired.meta)) {
      throw HostAcquireError(name + " changed at frame " + std::to_string(frame) + " during analysis. Analyze again.");
    }
    // Crop to the evaluated data window: bbox ∩ [0,W) x [0,H) (rows below the top-down flip are already placed).
    const auto& bb = acquired.meta.bbox;
    const std::int64_t rl = std::max<std::int64_t>(bb[0], 0), rb = std::max<std::int64_t>(bb[1], 0);
    const std::int64_t rr = std::min<std::int64_t>(bb[2], W), rt = std::min<std::int64_t>(bb[3], H);
    const bool whole = rl == 0 && rb == 0 && rr == W && rt == H;
    out.formatWidth = static_cast<std::uint32_t>(W);
    out.formatHeight = static_cast<std::uint32_t>(H);
    out.alpha = acquired.meta.channels == "RGBA" ? perf::Alpha::Premultiplied : perf::Alpha::None;
    if (whole) {
      out.width = static_cast<std::uint32_t>(W);
      out.height = static_cast<std::uint32_t>(H);
    } else if (rl < rr && rb < rt) {
      const std::int64_t w = rr - rl, h = rt - rb, top = H - rt;  // top-down first data row
      for (std::int64_t j = 0; j < h; ++j)  // source offset >= destination offset, so a forward move is safe
        std::memmove(base + 4 * (j * w), base + 4 * ((top + j) * W + rl), static_cast<std::size_t>(w) * 16);
      out.rgba.resize(static_cast<std::size_t>(w * h * 4));
      out.rgba.shrink_to_fit();
      out.width = static_cast<std::uint32_t>(w);
      out.height = static_cast<std::uint32_t>(h);
      out.originX = rl;
      out.originY = top;
    } else {
      out.rgba.assign(4, 0.0f);  // empty overlap: zero support
      out.rgba.shrink_to_fit();
      out.width = out.height = 1;
      out.alpha = perf::Alpha::Premultiplied;
    }
  }
  pending_ = out.rgba.data();
  pendingRole_ = role;
  pendingFrame_ = frame;
  return true;
}

bool EvaluatedReader::record(perf::Role role, std::int64_t frame, const perf::Picture& picture, std::string& error) {
  if (picture.rgba.data() != pending_ || role != pendingRole_ || frame != pendingFrame_) {
    error = "Evaluated identity does not match the acquired picture.";
    return false;
  }
  pending_ = nullptr;
  return true;
}

bool EvaluatedReader::verify(perf::Role role, std::int64_t frame, const perf::Picture& picture) {
  if (role != perf::Role::Source || picture.rgba.data() != pending_ || role != pendingRole_ || frame != pendingFrame_) return false;
  pending_ = nullptr;
  return true;
}

HostRoleCapture EvaluatedReader::capture(bool isTarget) const {
  HostRoleCapture out;
  out.role = isTarget ? "target" : "source";
  for (const auto& entry : frames_[isTarget ? 0 : 1]) out.add(entry.second);
  return out;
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

const char kRecordMagic[] = "shiftloom.motion_alignment.nuke_record v3";
const char kRecordMagicV6[] = "shiftloom.motion_alignment.nuke_record v6";  // v5 layout, Source framing
const char kRecordMagicV5[] = "shiftloom.motion_alignment.nuke_record v5";
const char kRecordMagicV4[] = "shiftloom.motion_alignment.nuke_record v4";  // v3 + one strict per-view timing line (tier + guided per Target frame)
const char kRecordMagicV2[] = "shiftloom.motion_alignment.nuke_record v2";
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

// Per Target frame one character: tier 1..6 -> '1'..'6' (frame not guided) or 'a'..'f' (frame guided). NotRun (0) is never written.
char timingChar(const FastTiming& t) {
  const int tier = static_cast<int>(t.tier);
  return static_cast<char>((t.guided ? 'a' : '1') + (tier - 1));
}
bool timingFromChar(char c, FastTiming& t) {
  int tier = 0;
  bool guided = false;
  if (c >= '1' && c <= '6') tier = c - '1' + 1;
  else if (c >= 'a' && c <= 'f') { tier = c - 'a' + 1; guided = true; }
  else return false;
  t.tier = static_cast<FastTimingTier>(tier);
  t.guided = guided;
  t.held = false;
  return true;
}

}  // namespace

bool ViewRecord::pin(std::int64_t t, std::int64_t s) {
  if (t < targetFirst || t > targetLast || s < sourceFirst || s > sourceLast) return false;
  const auto ordinal = static_cast<std::size_t>(t - targetFirst);
  if (ordinal >= result.recipes.size()) return false;
  const auto& original = result.recipes[ordinal];
  if (original.targetFrame != t || original.sourceShot >= result.sourceShots.size()) return false;
  const auto& shot = result.sourceShots[original.sourceShot];
  const auto donor = static_cast<std::uint32_t>(s - sourceFirst);
  if (donor < shot.begin || donor >= shot.end) return false;
  FastRecipe direct;
  direct.targetIndex = original.targetIndex;
  direct.targetFrame = t;
  direct.targetShot = original.targetShot;
  direct.sourceShot = original.sourceShot;
  direct.donorIndex[0] = direct.displayDonor = donor;
  direct.donorFrame[0] = direct.donorFrame[1] = s;
  return pins.emplace(t, direct).second;
}

std::string encodeRecord(AnalysisColor color, const std::string& colorIdentity, const Rational& fps, const std::vector<ViewRecord>& views) {
  std::ostringstream o;
  // One record per view: a movie (Face/Lips) record is a single view; evaluated-input (E) records may carry several views.
  bool follow = false;
  for (const auto& v : views) follow = follow || !v.followRecord.empty();
  if (follow) {
    for (const auto& v : views) {
      if (v.followRecord.empty() || (!v.evaluated && views.size() != 1)) throw HostAcquireError("Follow record views disagree.");
      if (colorIdentity.size()>4096 || v.viewName.size()>512) throw HostAcquireError("Follow record identity is too long.");
    }
  }
  for (const ViewRecord& v : views) {
    if (v.result.timing.empty()) continue;
    if (v.result.timing.size() != v.result.recipes.size()) throw std::runtime_error("record: timing data does not cover every Target frame");
    for (const FastTiming& t : v.result.timing)
      if (t.tier == FastTimingTier::NotRun) throw std::runtime_error("record: timing tier not set");
  }
  o << (follow ? "follow-evaluated-v1" : kRecordMagicV6) << "\n";
  o << "color " << static_cast<int>(color) << " " << pctEscape(colorIdentity) << "\n";
  o << "fps " << fps.num << " " << fps.den << "\n";
  o << "views " << views.size() << "\n";
  for (const ViewRecord& v : views) {
    const std::string text = follow ? v.followRecord : serializeFastRecipe(v.result);
    o << "view " << v.view << " " << pctEscape(v.viewName) << " " << v.targetFirst << " " << v.targetLast << " " << v.sourceFirst << " " << v.sourceLast << " "
      << v.targetFormat[0] << " " << v.targetFormat[1] << " " << v.sourceFormat[0] << " " << v.sourceFormat[1] << " " << text.size() << "\n";
    o << text << "\n";
    for (int role = 0; role < 2; ++role) {
      const std::vector<std::uint64_t>& hs = role == 0 ? v.targetHash : v.sourceHash;
      o << "hashes " << (role == 0 ? "target" : "source") << " " << hs.size();
      for (std::uint64_t h : hs) o << " " << std::hex << h << std::dec;
      o << "\n";
    }
    for (int role = 0; role < 2; ++role) {
      const std::vector<Digest>& ds = role == 0 ? v.targetDigest : v.sourceDigest;
      o << "digests " << (role == 0 ? "target" : "source") << " " << ds.size();
      for (const Digest& d : ds) o << " " << toHex(d);
      o << "\n";
    }
    o << "timing " << v.result.timing.size() << " ";
    if (v.result.timing.empty()) o << "-";
    for (const FastTiming& t : v.result.timing) o << timingChar(t);
    o << "\n";
    o << "pins " << v.pins.size();
    for (const auto& pin : v.pins) o << " " << pin.first << " " << pin.second.donorFrame[0];
    o << "\n";
  }
  return (follow ? "SLF1:" : "") + b64encode(o.str());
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
  const bool follow = text.compare(0,5,"SLF1:")==0;
  const std::string& cacheKey = text;  // Require exact content, even on a hash collision.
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
  if (!b64decode(follow ? text.substr(5) : text, raw)) {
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
  if (follow != (line=="follow-evaluated-v1")) return bad("Follow version");
  const bool v6 = line == kRecordMagicV6;
  const bool v5 = v6 || follow || line == kRecordMagicV5;
  const bool v4 = v5 || line == kRecordMagicV4;
  const bool v3 = v4 || line == kRecordMagic;  // v4 carries everything v3 does (fps, digests) plus the timing line
  if (!v3 && line != kRecordMagicV2) return bad("unsupported format");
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
  if (v3) {
    // Frame rate the identities were captured with: positive, reduced, bounded so every identity timing rebuilds without overflow.
    if (!std::getline(is, line)) return bad("fps line");
    std::istringstream ls(line);
    std::string tag, extra;
    std::int64_t num = 0, den = 0;
    if (!(ls >> tag >> num >> den) || tag != "fps" || (ls >> extra) || num <= 0 || den <= 0 || num > (std::int64_t(1) << 40) || den > (std::int64_t(1) << 31) || gcd64(num, den) != 1)
      return bad("fps line");
    st->fps = Rational{num, den};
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
    v.sourceFraming = v6;
    std::size_t bytes = 0;
    if (!(ls >> tag >> v.view >> vname >> v.targetFirst >> v.targetLast >> v.sourceFirst >> v.sourceLast >> v.targetFormat[0] >> v.targetFormat[1] >> v.sourceFormat[0] >>
          v.sourceFormat[1] >> bytes) ||
        tag != "view" || !pctUnescape(vname, v.viewName) || bytes == 0 || bytes > raw.size())
      return bad("view line");
    {
      // Range endpoints must fit the host's signed 32-bit frame domain before any subtraction or timing rebuild.
      const std::int64_t lim = std::int64_t(1) << 31;
      for (std::int64_t e : {v.targetFirst, v.targetLast, v.sourceFirst, v.sourceLast})
        if (e < -lim || e >= lim) return bad("frame range");
    }
    std::string recipeText(bytes, '\0');
    is.read(&recipeText[0], static_cast<std::streamsize>(bytes));
    if (static_cast<std::size_t>(is.gcount()) != bytes) return bad("truncated recipe");
    std::getline(is, line);  // the separating newline
    std::string err;
    if (follow) {
#ifdef SHIFTLOOM_NUKE_FOLLOW
      v.followRecord=std::move(recipeText);
      // Dispatch by header: an E record restores without any movie identity; movie headers keep their single-view restore.
      try {
        if (isEvaluatedFastRecord(v.followRecord)) restoreFast(v,st->fps);
        else {
          if (nviews!=1) return bad("Follow view count");
          restoreFollow(v,st->fps);
        }
      } catch (const std::exception& e) {return bad(e.what());}
#else
      return bad("Follow unavailable in this build");
#endif
    } else if (!parseFastRecipe(recipeText, v.result, err)) return bad(err);
    for (int role = 0; role < 2; ++role) {
      if (!std::getline(is, line)) return bad("hash line");
      std::istringstream hs(line);
      std::string tag, who;
      std::size_t n = 0;
      std::vector<std::uint64_t>& dst = role == 0 ? v.targetHash : v.sourceHash;
      const std::int64_t expect = role == 0 ? v.targetLast - v.targetFirst + 1 : v.sourceLast - v.sourceFirst + 1;
      if (!(hs >> tag >> who >> n) || tag != "hashes" || who != (role == 0 ? "target" : "source") || expect <= 0 || n != static_cast<std::size_t>(expect) || n > line.size() / 2) return bad("hash line");
      dst.resize(n);
      for (std::size_t q = 0; q < n; ++q)
        if (!(hs >> std::hex >> dst[q] >> std::dec)) return bad("hash value");
      if (v3 && (hs >> std::ws, !hs.eof())) return bad("hash line");
    }
    if (v3) {
      for (int role = 0; role < 2; ++role) {
        if (!std::getline(is, line)) return bad("digest line");
        std::istringstream ds(line);
        std::string tag, who;
        std::size_t n = 0;
        std::vector<Digest>& dst = role == 0 ? v.targetDigest : v.sourceDigest;
        const std::int64_t expect = role == 0 ? v.targetLast - v.targetFirst + 1 : v.sourceLast - v.sourceFirst + 1;
        if (!(ds >> tag >> who >> n) || tag != "digests" || who != (role == 0 ? "target" : "source") || expect <= 0 || n != static_cast<std::size_t>(expect) || n > line.size() / 65)
          return bad("digest line");
        dst.resize(n);
        for (std::size_t q = 0; q < n; ++q) {
          std::string hex;
          if (!(ds >> hex) || hex.size() != 64) return bad("digest value");
          for (std::size_t c = 0; c < 64; ++c) {
            const char ch = hex[c];
            const int nib = (ch >= '0' && ch <= '9') ? ch - '0' : (ch >= 'a' && ch <= 'f') ? ch - 'a' + 10 : -1;
            if (nib < 0) return bad("digest value");
            if (c % 2 == 0) dst[q][c / 2] = static_cast<std::uint8_t>(nib << 4);
            else dst[q][c / 2] = static_cast<std::uint8_t>(dst[q][c / 2] | nib);
          }
        }
        if (ds >> std::ws, !ds.eof()) return bad("digest line");
      }
    }
    if (v4) {
      if (!std::getline(is, line)) return bad("timing line");
      std::istringstream ts(line);
      std::string tag, codes, extra;
      std::size_t n = 0;
      if (!(ts >> tag >> n >> codes) || tag != "timing" || (ts >> extra)) return bad("timing line");
      if (follow && n) return bad("unexpected Fast timing");
      if (n == 0) {
        if (codes != "-") return bad("timing line");
      } else {
        if (n != v.result.recipes.size() || codes.size() != n) return bad("timing line");
        v.result.timing.assign(n, FastTiming());
        for (std::size_t q = 0; q < n; ++q)
          if (!timingFromChar(codes[q], v.result.timing[q])) return bad("timing value");
        // held (API definition): not Accepted/Timed, not the first frame of its Target shot, and the same effective Source phase as the
        // previous ordinal: donorIndex[0] for direct/single warp, d0 + (d1 - d0) * (1 - blendWeight) for a blend (an advancing blend is not held).
        auto phase = [](const FastRecipe& r) {
          if (r.method != FastMethod::DoubleWarp) return static_cast<double>(r.donorIndex[0]);
          const int d0 = static_cast<int>(r.donorIndex[0]), d1 = static_cast<int>(r.donorIndex[1]);
          return d0 + static_cast<double>(d1 - d0) * (1.0 - r.blendWeight);
        };
        std::vector<char> shotBegin(n, 0);
        for (const ShotSpan& sp : v.result.targetShots)
          if (sp.begin < n) shotBegin[sp.begin] = 1;
        for (std::size_t q = 1; q < n; ++q) {
          FastTiming& ft = v.result.timing[q];
          ft.held = ft.tier != FastTimingTier::Accepted && ft.tier != FastTimingTier::Timed && !shotBegin[q] &&
                    phase(v.result.recipes[q - 1]) == phase(v.result.recipes[q]);
        }
      }
    }
    if (v5) {
      if (!std::getline(is, line)) return bad("missing manual matches");
      std::istringstream pairs(line);
      std::string tag;
      std::size_t count;
      if (!(pairs >> tag >> count) || tag != "pins" || count > v.result.recipes.size()) return bad("manual match count");
      for (std::size_t i = 0; i < count; ++i) {
        std::int64_t t, s;
        if (!(pairs >> t >> s) || !v.pin(t, s)) return bad("duplicate, out-of-range or cross-cut manual match");
      }
      if (!(pairs >> std::ws).eof()) return bad("extra manual match data");
    }
    if (st->views.count(v.view)) return bad("duplicate view");
    const int key = v.view;
    st->views.emplace(key, std::move(v));
  }
  if (v3 && is.peek() != std::char_traits<char>::eof()) return bad("trailing data");
  // Reopen / live policy binding: every view's saved policy must equal the current private policy.
  std::string perr;
  if (!follow && !ensureFastPolicy(perr)) {
    why = perr;
    return nullptr;
  }
  for (const auto& kv : st->views) {
    std::string diff;
    if (!follow && !fastPolicyMatches(kv.second.result.policy, diff)) {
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

namespace {

// "3, 40, 43-45" over ascending native frames; every range is listed.
std::string frameRanges(const std::vector<std::int64_t>& frames) {
  std::string out;
  for (std::size_t i = 0; i < frames.size();) {
    std::size_t j = i;
    while (j + 1 < frames.size() && frames[j + 1] == frames[j] + 1) ++j;
    if (!out.empty()) out += ", ";
    out += frames[i] == frames[j] ? std::to_string(frames[i]) : std::to_string(frames[i]) + "-" + std::to_string(frames[j]);
    i = j + 1;
  }
  return out;
}

}  // namespace

std::string describeRecord(const RecordState& st) {
  std::string all;
  for (const auto& kv : st.views) {
    const ViewRecord& v = kv.second;
    if (v.keyList) {
      // Two-pass record: the end line only, joined like the other views.
      if (!all.empty()) all += " | ";
      all += (st.views.size() > 1 ? v.viewName + ": " : std::string()) + std::to_string(v.kept) + " kept, " + std::to_string(v.filled) + " filled in";
      continue;
    }
    const std::vector<FastRecipe>& rc = v.result.recipes;
    std::uint64_t direct = 0, single = 0, blend = 0, flagged = 0;
    for (const FastRecipe& r : rc) {
      if (v.pins.count(r.targetFrame)) { ++direct; continue; }
      if (r.method == FastMethod::Direct) ++direct;
      else if (r.method == FastMethod::SingleWarp) ++single;
      else ++blend;
      if (r.flagged) ++flagged;
    }
    const std::vector<FastTiming>& tm = v.result.timing;
    const bool tiers = tm.size() == rc.size() && !rc.empty();
    std::string t = (st.views.size() > 1 ? v.viewName + ": " : std::string()) + "analysed " + std::to_string(rc.size()) + " Target / " +
                    std::to_string(v.sourceLast - v.sourceFirst + 1) + " Source frames: " + std::to_string(direct) + " direct, " + std::to_string(single) +
                    " single warp, " + std::to_string(blend) + " blend";
    if (!v.pins.empty()) t += "; manual matches " + std::to_string(v.pins.size());
    if (!v.followRecord.empty()) {
      if (v.sampled) {
        t = std::string(v.performance ? "Follow" : "Fast") + (v.backend == perf::RifeBackend::Ffmpeg ? " FFmpeg: " : v.backend == perf::RifeBackend::Gimm ? " GIMM-VFI: " : v.backend == perf::RifeBackend::Bim ? " BiM-VFI: " : " RIFE CUDA: ") + std::to_string(blend) +
            " interpolated, " + std::to_string(direct) + " direct, " + std::to_string(rc.size()) + " Target / " +
            std::to_string(v.sourceHash.size()) + " Source frames";
        if (!v.pins.empty()) t += "; manual matches " + std::to_string(v.pins.size());
      } else if (!v.evaluated) t = "Follow Performance: " + t;
      if (v.performance) t += "; unresolved " + std::to_string(v.unresolved) + "; held " + std::to_string(v.heldCount);
      all += t;
      continue;
    }
    if (!tiers) t += " (" + std::to_string(flagged) + " flagged)";  // legacy flag count only where there are no timing tiers
    if (tiers) {
      std::uint64_t reliable = 0, guidedCount = 0;
      std::vector<std::int64_t> approx, filled, held, unguided;
      for (std::size_t i = 0; i < tm.size(); ++i) {
        const std::int64_t f = rc[i].targetFrame;
        if (v.pins.count(f)) continue;
        switch (tm[i].tier) {
          case FastTimingTier::Accepted:
          case FastTimingTier::Timed: ++reliable; break;
          case FastTimingTier::Approximate: approx.push_back(f); break;
          default: filled.push_back(f); break;
        }
        if (tm[i].held) held.push_back(f);
        if (tm[i].guided) ++guidedCount;
        else unguided.push_back(f);
      }
      t += "; reliable (clean direct) " + std::to_string(reliable) + "/" + std::to_string(rc.size());
      if (!approx.empty()) t += "; approximate " + frameRanges(approx);
      if (!filled.empty()) t += "; no match, filled " + frameRanges(filled);
      if (!held.empty()) t += "; held (previous Source moment repeats) " + frameRanges(held);
      if (guidedCount != 0 && !unguided.empty()) t += "; unguided by Match mask " + frameRanges(unguided);
      else if (guidedCount == 0) t += "; Match mask not used (no guided frames)";
    } else {
      t += "; no per-frame timing detail";
    }
    if (!all.empty()) all += " | ";
    all += t;
  }
  return all;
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

// The one native channel set read from an input: RGB, plus alpha whenever the input carries it. Requests and row reads both use it.
DD::Image::ChannelSet nativeReadChannels(DD::Image::Iop& iop) {
  DD::Image::ChannelSet want(DD::Image::Mask_RGB);
  if (iop.channels() & DD::Image::Chan_Alpha) want += DD::Image::Chan_Alpha;
  return want;
}

// Full-format RGBA32F (bottom-up, +0 outside bbox ∩ format, +0 alpha lane when absent) from an input Iop's requested rows.
void readInputFrame(DD::Image::Iop& iop, const char* role, const FrameMeta& m, bool hasAlpha, std::vector<float>& rgba, const std::function<bool()>& cancelled) {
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
  const ChannelSet want = nativeReadChannels(iop);
  {
    ChannelSet missing(want);
    missing -= ChannelSet(iop.requested_channels());
    if (missing)
      throw HostAcquireError(std::string("render: the ") + role + " input at frame " + std::to_string(m.frame) +
                             " was requested without every channel the native read needs (RGB" + ((want & Chan_Alpha) ? "+alpha" : "") + "); run Render again");
  }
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

// Include frames still in use after eviction, across views and nodes.
// Reserve before allocating pixels. Never wait for another render to finish.
std::atomic<std::uint64_t> renderBytes{0};


struct FrameEntry {
  PixelReservation pixels;  // destroyed after the pictures
  std::exception_ptr failure;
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

void reservePixels(PixelReservation& reservation, std::uint64_t bytes) {
  using DD::Image::Memory;
  const std::uint64_t cap = Memory::max_usage(), used = Memory::current_usage();
  const auto limit = std::min<std::uint64_t>({Memory::total_ram_64() / 8, 1024ULL * 1024 * 1024,
                                              cap > used ? (cap - used) / 2 : 0});
  std::lock_guard<std::mutex> lk(g_frameMu);
  auto fits = [&] { return bytes <= limit && renderBytes.load() <= limit - bytes; };
  for (auto it = g_frames.end(); !fits() && it != g_frames.begin();) {
    --it;
    if (it->second.use_count() == 1) it = g_frames.erase(it);
  }
  if (!fits()) throw HostAcquireError("Insufficient Nuke cache headroom for the requested motion frames.");
  renderBytes.fetch_add(bytes);
  reservation.bytes = bytes;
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

// Canonical MA1E identity of a full native buffer (bottom-up rows, +0 outside bbox, native alpha lane) with the live geometry of the
// input, the requested frame, the saved role range and the saved capture fps/time/origin: the same FrameMeta and traversal as Analyze.
Digest frameDigestOf(const FrameMeta& live, std::int64_t frame, const HostRange& range, const Rational& fps, const std::vector<float>& rgba,
                     const std::function<bool()>& cancelled) {
  {
    const std::uint16_t one = 1;
    std::uint8_t first;
    std::memcpy(&first, &one, 1);
    if (first != 1) throw HostAcquireError("render: big-endian hosts are not supported");
  }
  FrameMeta m = live;
  m.frame = frame;
  const FrameTiming t = makeTiming(range, frame, fps);
  m.rangeFirst = t.rangeFirst;
  m.rangeLast = t.rangeLast;
  m.time = t.time;
  m.timeOrigin = t.timeOrigin;
  m.fps = t.fps;
  validateMeta(m);
  const std::int64_t w = m.format[2], h = m.format[3];
  if (rgba.size() != checkedMul(checkedMul(static_cast<std::uint64_t>(w), static_cast<std::uint64_t>(h)), 4)) throw HostAcquireError("render: the native buffer is not the format size");
  FrameIdentity id(m);
  const std::uint8_t* base = reinterpret_cast<const std::uint8_t*>(rgba.data());
  for (std::int64_t y = 0; y < h; ++y) {
    if (cancelled && cancelled()) throw Cancelled{};
    id.addPixels(base + static_cast<std::size_t>(y * w) * kBytesPerNativePixel, static_cast<std::size_t>(w));
  }
  if (cancelled && cancelled()) throw Cancelled{};
  return id.finish();
}

// Graph hash of this role/frame changed but the saved record carries a pixel identity: the live pixels must reproduce it.
void verifyFlaggedPixels(const RenderJob& job, bool isTarget, DD::Image::Iop* iop, const FrameMeta& live, std::int64_t frame, const std::vector<float>& rgba,
                         const std::function<bool()>& cancelled) {
  const ViewRecord& v = *job.view;
  HostRange range;
  range.first = isTarget ? v.targetFirst : v.sourceFirst;
  range.last = isTarget ? v.targetLast : v.sourceLast;
  const std::vector<std::uint64_t>& hashes = isTarget ? v.targetHash : v.sourceHash;
  const std::vector<Digest>& digests = isTarget ? v.targetDigest : v.sourceDigest;
  const std::int64_t idx = frame - range.first;
  if (idx < 0 || idx >= static_cast<std::int64_t>(digests.size()) || digests.size() != hashes.size())
    throw HostAcquireError(std::string("render: the ") + (isTarget ? "Target" : "Source") + " frame " + std::to_string(frame) + " has no saved pixel identity; run Analyze again");
  const Digest got = frameDigestOf(live, frame, range, job.record->fps, rgba, cancelled);
  if (got != digests[static_cast<std::size_t>(idx)]) {
    char b[96];
    std::snprintf(b, sizeof b, "saved graph hash 0x%016" PRIx64 ", live 0x%016" PRIx64, hashes[static_cast<std::size_t>(idx)], static_cast<std::uint64_t>(iop->hash().value()));
    throw HostAcquireError(std::string(isTarget ? "Target" : "Source") + " frame " + std::to_string(frame) + " (host frame " + std::to_string(live.frame) + "; " + b + "; saved pixel identity " + toHex(digests[static_cast<std::size_t>(idx)]) +
                           ", live " + toHex(got) + "): pixels or geometry changed since the analysis; run Analyze again");
  }
  if (!job.record->fallbackLogged.exchange(true))
    std::fprintf(stderr, "ShiftloomMotionAlign: the input graph changed since Analyze but the %s pixels reproduce the saved identity (frame %lld); the saved analysis is used\n",
                 isTarget ? "Target" : "Source", static_cast<long long>(frame));
}

OptionKind toKind(FastMethod m) { return m == FastMethod::Direct ? OptionKind::Direct : m == FastMethod::SingleWarp ? OptionKind::SingleWarp : OptionKind::DoubleWarp; }

void prepareEntry(FrameEntry& e, const RenderJob& job, unsigned mismatch, const std::function<bool()>& cancelled) {
  const FastRecipe& rc = *job.recipe;
  e.kind = toKind(rc.method);
  e.nd = rc.method == FastMethod::DoubleWarp ? 2u : 1u;
  e.u = static_cast<float>(1.0 - rc.blendWeight);  // renderDecision: out = (1-u)*donor[0] + u*donor[1]
  if (!job.target) throw HostAcquireError("render: the Target input is unavailable");
  bool alpha[2] = {false, false};
  for (unsigned k = 0; k < e.nd; ++k) {
    if (!job.donor[k]) throw HostAcquireError("render: a Source donor input is unavailable");
    describeInput(job.donor[k], "source", e.donor[k].meta, alpha[k]);
    if (e.donor[k].meta.frame != rc.donorFrame[k] && !(mismatch & (2u << k)))
      throw HostAcquireError("Source context changed during render");
  }
  if (e.nd == 2 && e.donor[0].meta.channels != e.donor[1].meta.channels)
    throw HostAcquireError("render: the two Source donors have different channel sets (RGB vs RGBA); mixed donors are refused");
  bool tAlpha = false;
  describeInput(job.target, "target", e.targetMeta, tAlpha);
  // Fail on unsupported geometry before any pixel is read.
  for (unsigned k = 0; k < e.nd; ++k)
    makeGeometry(job.view->sourceFraming ? e.donor[k].meta : e.targetMeta, e.donor[k].meta);
  const auto rgbaBytes = [](const FrameMeta& m) { return checkedMul(checkedMul(m.format[2], m.format[3]), 16); };
  std::uint64_t keep = 0;
  for (unsigned k = 0; k < e.nd; ++k) {
    keep = checkedAdd(keep, rgbaBytes(e.donor[k].meta));
    if (e.kind != OptionKind::Direct) keep = checkedAdd(keep, kFieldFloats * sizeof(float));
  }
  reservePixels(e.pixels, keep);
  PixelReservation scratch;
  if (e.kind != OptionKind::Direct || (mismatch & 1u))
    reservePixels(scratch, checkedAdd(rgbaBytes(e.targetMeta), 2ULL * kProxyWidth * kProxyHeight));
  for (unsigned k = 0; k < e.nd; ++k) {
    readInputFrame(*job.donor[k], "Source donor", e.donor[k].meta, alpha[k], e.donor[k].rgba, cancelled);
    if (mismatch & (2u << k)) verifyFlaggedPixels(job, false, job.donor[k], e.donor[k].meta, rc.donorFrame[k], e.donor[k].rgba, cancelled);
  }
  if (job.view->sampled && e.nd == 2) {
    // All live donor checks have completed. Reuse the first buffer for
    // the immutable, top-down RGBA sample, flipping it into Nuke row order.
    const auto &sample = job.view->samples.at(rc.targetFrame);
    const auto path = std::filesystem::u8path(sample.path);
    auto &pixels = e.donor[0].rgba;
    const auto stride = static_cast<std::size_t>(e.donor[0].meta.format[2]) * 4;
    const auto height = static_cast<std::size_t>(e.donor[0].meta.format[3]);
    if (pixels.size() != stride * height || !std::filesystem::is_regular_file(path) ||
        std::filesystem::file_size(path) != pixels.size() * sizeof(float))
      throw HostAcquireError("Missing or incomplete interpolation sample. Run Analyze again.");
    std::ifstream file(path, std::ios::binary);
    Sha256 sha;
    for (auto y = height; y > 0; --y) {
      if (cancelled && cancelled()) throw Cancelled{};
      auto *row = pixels.data() + (y - 1) * stride;
      if (!file.read(reinterpret_cast<char*>(row), stride * sizeof(float)))
        throw HostAcquireError("Cannot read interpolation sample. Run Analyze again.");
      sha.update(row, stride * sizeof(float));
    }
    if (toHex(sha.finish()) != sample.digest)
      throw HostAcquireError("Interpolation sample checksum failed. Run Analyze again.");
    e.kind = OptionKind::Direct;
    e.nd = 1;
  }
  if (e.kind == OptionKind::Direct) {
    if (mismatch & 1u) {
      std::vector<float> tf;  // flagged Target: one full native read, used only for the identity check
      readInputFrame(*job.target, "Target", e.targetMeta, tAlpha, tf, cancelled);
      verifyFlaggedPixels(job, true, job.target, e.targetMeta, job.outFrame, tf, cancelled);
    }
    if (cancelled && cancelled()) throw Cancelled{};  // an interrupted preparation is never promoted
    return;
  }

  // Warp / blend: regenerate each selected field from the exact Q conversion that solved the recipe, verify its digest.
  std::vector<std::uint8_t> targetQ(static_cast<std::size_t>(kProxyWidth) * kProxyHeight);
  {
    std::vector<float> tf;
    readInputFrame(*job.target, "Target", e.targetMeta, tAlpha, tf, cancelled);
    if (mismatch & 1u) verifyFlaggedPixels(job, true, job.target, e.targetMeta, job.outFrame, tf, cancelled);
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

std::size_t releaseRenderCaches() {
  std::scoped_lock lock(g_frameMu, g_recordMu);
  const auto count = g_frames.size() + g_records.size();
  g_frames.clear();
  g_records.clear();
  return count;
}

// The engine defines Direct on identical native extents as a bit copy.
// Use Nuke's row cache only when neither input requires a pixel witness,
// and no crop, translation, missing channel or format conversion is involved.
bool canReadDirectRows(const RenderJob& job) {
  if (job.recipe->method != FastMethod::Direct) return false;
  FrameMeta target, source;
  bool alpha;
  describeInput(job.target, "target", target, alpha);
  describeInput(job.donor[0], "source", source, alpha);
  makeGeometry(job.view->sourceFraming ? source : target, source);
  for (const auto* m : {&target, &source}) {
    if (m->bbox[0] != 0 || m->bbox[1] != 0 || m->bbox[2] != m->format[2] || m->bbox[3] != m->format[3]) return false;
  }
  return job.view->sourceFraming || (target.format[2] == source.format[2] && target.format[3] == source.format[3]);
}

void requestRenderInputs(const RenderJob& job, int count) {
  using namespace DD::Image;
  const unsigned mismatch = verifyLiveBindings(job);  // graph-hash comparison only (no pixel reads)
  const unsigned nd = job.recipe->method == FastMethod::DoubleWarp ? 2u : 1u;
  auto usable = [](Iop* i, const char* what) {
    if (!i) throw HostAcquireError(std::string("render: the ") + what + " input is not connected");
    i->validate(true);  // validated at its actual requested context before any info/channel/request-box read
    if (i->inErrorState() || i->hasError()) throw HostAcquireError(std::string("render: the ") + what + " input is in an error state");
  };
  for (unsigned k = 0; k < nd; ++k) {
    Iop* d = job.donor[k];
    usable(d, k == 0 ? "Source donor A" : "Source donor B");
    const ChannelSet want = nativeReadChannels(*d);
    const Iop::Info& i = d->info();
    d->request(i.x(), i.y(), i.r(), i.t(), want, count);
  }
  const bool flagged = (mismatch & 1u) != 0;
  if (job.recipe->method != FastMethod::Direct || flagged) {
    usable(job.target, "Target");
    const ChannelSet want = nativeReadChannels(*job.target);  // the native read and the pixel-identity check both consume alpha when present
    const Iop::Info& i = job.target->info();
    job.target->request(i.x(), i.y(), i.r(), i.t(), want, count);
  }
}

unsigned verifyLiveBindings(const RenderJob& job) {
  const ViewRecord& v = *job.view;
  const FastRecipe& rc = *job.recipe;
  if (v.targetHash.size() != static_cast<std::size_t>(v.targetLast - v.targetFirst + 1) || v.sourceHash.size() != static_cast<std::size_t>(v.sourceLast - v.sourceFirst + 1))
    throw HostAcquireError("the saved analysis has no input bindings; run Analyze again");
  unsigned mask = 0;
  auto check = [&](DD::Image::Iop* i, const std::vector<std::uint64_t>& saved, const std::vector<Digest>& digests, std::int64_t first, std::int64_t frame, const char* what, unsigned bit) {
    if (!i) throw HostAcquireError(std::string("render: the ") + what + " input is not connected");
    i->validate(true);
    const double actual = i->outputContext().frame();
    if (!std::isfinite(actual) || actual != std::floor(actual) || i->outputContext().view() != job.outView)
      throw HostAcquireError(std::string("Unexpected ") + what + " frame or view. Check the upstream timing.");
    const std::int64_t idx = frame - first;
    if (idx < 0 || idx >= static_cast<std::int64_t>(saved.size())) throw HostAcquireError(std::string("the ") + what + " frame " + std::to_string(frame) + " is outside the analysed range; run Analyze again");
    if (!i->haveHash()) throw HostAcquireError(std::string("the ") + what + " input has no usable hash; the analysis cannot be validated");
    // A representative Op can carry a different time even for identical
    // output. Require a full saved-frame digest before using those pixels.
    if (actual != static_cast<double>(frame) || i->hash().value() != saved[static_cast<std::size_t>(idx)]) {
      if (digests.size() != saved.size() || digests.empty())  // v2: no pixel identity to fall back on
        throw HostAcquireError(std::string("the ") + what + " changed since the analysis at frame " + std::to_string(frame) + "; run Analyze again");
      mask |= bit;  // v3: the render proves the live pixels equal the saved digest
    }
  };
  check(job.target, v.targetHash, v.targetDigest, v.targetFirst, job.outFrame, "Target", 1u);
  const unsigned nd = rc.method == FastMethod::DoubleWarp ? 2u : 1u;
  for (unsigned k = 0; k < nd; ++k) check(job.donor[k], v.sourceHash, v.sourceDigest, v.sourceFirst, rc.donorFrame[k], k == 0 ? "Source (donor A)" : "Source (donor B)", 2u << k);
  return mask;
}

void renderNativeRow(const RenderJob& job, int y, int x, int r, DD::Image::ChannelMask channels, DD::Image::Row& out, const std::function<bool()>& cancelled) {
  using namespace DD::Image;
  const unsigned mismatch = verifyLiveBindings(job);  // live validated hashes: a changed Target/Source never replays a stale recipe or cache
  const FastRecipe& rcp = *job.recipe;
  std::string key = job.nodeKey + "|" + job.record->id + "|" + std::to_string(job.outFrame) + "|" + std::to_string(job.outView) + "|t" + std::to_string(job.target->hash().value());
  for (unsigned k = 0; k < (rcp.method == FastMethod::DoubleWarp ? 2u : 1u); ++k) key += "|d" + std::to_string(rcp.donorFrame[k]) + ":" + std::to_string(job.donor[k]->hash().value());
  key += "|verify" + std::to_string(mismatch);
  std::shared_ptr<FrameEntry> entry;
  for (;;) {
    if (cancelled && cancelled()) throw Cancelled{};
    entry = frameEntry(key);
    std::unique_lock<std::mutex> lk(entry->m);
    if (entry->failure) {
      try {
        std::rethrow_exception(entry->failure);
      } catch (const Cancelled&) {
        // Only the producer was cancelled. A still-live consumer must
        // reacquire the replacement entry and produce its own row.
        lk.unlock();
        entry.reset();
        continue;
      }
    }
    if (!entry->ready) {
      try {
        prepareEntry(*entry, job, mismatch, cancelled);
        entry->ready = true;
      } catch (...) {
        // Waiting rows see the same failure. A new request may retry
        // using a new entry, never the partially populated one.
        entry->failure = std::current_exception();
        dropEntry(key, entry);
        throw;
      }
    }
    break;
  }
  out.erase(channels);
  const FrameMeta& tm = job.view->sourceFraming ? entry->donor[0].meta : entry->targetMeta;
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


PixelReservation::~PixelReservation() { renderBytes.fetch_sub(bytes); }
void PixelReservation::reserve(std::uint64_t n) {
  if (bytes) throw HostAcquireError("Duplicate pixel reservation.");
  reservePixels(*this, n);
}

FrameMeta repairInput(DD::Image::Iop& op, std::int64_t frame, Rational fps, int w, int h,
                      std::vector<float>& rgba, const std::function<bool()>& cancel, bool verifySavedPixels) {
  const double actual = op.outputContext().frame();
  if (actual != static_cast<double>(frame) &&
      (!verifySavedPixels || !op.haveHash() || !std::isfinite(actual) || actual != std::floor(actual)))
    throw HostAcquireError("Wrong repair input time.");
  FrameMeta m;
  bool alpha = false;
  describeInput(&op, "source", m, alpha);
  m.frame = frame;  // verifyForRender checks pixels against this requested timeline entry.
  if (op.format().x() || op.format().y() || m.format[2] != w || m.format[3] != h ||
      m.bbox[0] < 0 || m.bbox[1] < 0 || m.bbox[2] > w || m.bbox[3] > h ||
      op.outputContext().scale_x() != 1 || op.outputContext().scale_y() != 1 ||
      frame < op.first_frame() || frame > op.last_frame())
    throw HostAcquireError("Repair requires the original full scale Source format and range.");
  const auto t = makeTiming({op.first_frame(), op.last_frame()}, frame, fps);
  m.rangeFirst = t.rangeFirst;
  m.rangeLast = t.rangeLast;
  m.time = t.time;
  m.timeOrigin = t.timeOrigin;
  m.fps = t.fps;
  readInputFrame(op, "source", m, alpha, rgba, cancel);
  return m;
}
}  // namespace shiftloom::ma::nuke
