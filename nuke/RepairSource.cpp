#include "nuke/RepairSource.h"
#include "engine/NativeInput.h"
#include "nuke/NativeJob.h"
#include <cmath>
#include <cstring>

namespace shiftloom::ma::nuke {
namespace {
fr::RepairMemory allowance(std::size_t frames) {
  fr::RepairMemory budget(frames, analysisAllowance(), analysisAllowance);
  budget.retain((16ull << 20) + 4096ull * frames);
  return budget;
}

std::uint64_t overhead(std::uint64_t w, std::uint64_t h) {
  return checkedAdd(checkedMul(checkedMul(w, h), 16), checkedMul(w, 64));
}
} // namespace

RepairSource::RepairSource(DD::Image::Op *owner, int view, int first, Rational fps, std::uint64_t revision,
                           fr::Job &job)
    : job_(job), reader_(
                     owner, [&job] { return job.cancelled(); }, HostFrameAcquirer::Layout::RepairSource),
      view_(view), fps_(fps), revision_(revision), probe_(reader_.probe(0, first, view)) {
  const auto frames = probe_.range.count();
  if (first != probe_.range.first || frames < 1 || frames > 4096)
    throw HostAcquireError("Analyse requires the first Source frame and a "
                           "range of 1 to 4096 frames.");
  budget_ = std::make_unique<fr::RepairMemory>(allowance(frames));
  evidence_.resize(frames);
}

void RepairSource::check(const FrameMeta &m) {
  if (job_.cancelled())
    throw Cancelled{};
  const auto w = m.format[2], h = m.format[3];
  if (w != probe_.width || h != probe_.height || w <= 0 || h <= 0 || m.par.num != probe_.par.num ||
      m.par.den != probe_.par.den || (!channels_.empty() && m.channels != channels_) || m.view.empty() ||
      m.view.size() > 64 || m.bbox[0] < 0 || m.bbox[1] < 0 || m.bbox[2] > w || m.bbox[3] > h)
    throw HostAcquireError("Source format, pixel aspect or channels changed during Analyse.");
  if (w > 16777216 || h > 16777216)
    throw HostAcquireError("Unsupported Source dimensions.");
  channels_ = m.channels;
  const auto extra = overhead(w, h);
  budget_->admit(static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h), 480, false, false, 0, extra);
}

HostFrameRequest RepairSource::request(std::size_t ordinal) {
  if (ordinal >= count())
    throw HostAcquireError("Requested frame outside Source.");
  HostFrameRequest req;
  req.isTarget = false;
  req.frame = probe_.range.first + static_cast<std::int64_t>(ordinal);
  req.view = view_;
  req.timing = makeTiming(probe_.range, req.frame, fps_);
  req.admit = [this](const FrameMeta &m) { check(m); };
  return req;
}

fr::Frame RepairSource::read(std::size_t ordinal, const fr::Admit &admit) {
  auto req = request(ordinal);
  fr::Frame frame;
  req.admit = [&](const FrameMeta &m) {
    check(m);
    const auto w = static_cast<std::uint32_t>(m.format[2]);
    const auto h = static_cast<std::uint32_t>(m.format[3]);
    // The bridge already budgets one image and subtracts it from storage.
    admit(w, h, 16ull * w * h + overhead(w, h));
    frame.placement = {w, h, 0, 0};
    frame.alpha = m.channels == "RGBA" ? fr::AlphaState::Premultiplied : fr::AlphaState::None;
    frame.image = fr::Image(w, h);
  };
  auto current = reader_.acquire(req, [&](std::int64_t y, std::int64_t x, const std::uint8_t *src, std::size_t n) {
    const auto w = frame.image.width, h = frame.image.height;
    if (y < 0 || y >= h || x < 0 || x >= w || n > static_cast<std::size_t>(w - x))
      throw HostAcquireError("Source row outside the admitted format.");
    auto *out = frame.image.data.data() + (h - 1 - y) * w + x;
    static_assert(sizeof(*out) == 16);
    std::memcpy(out, src, n * 16);
    for (std::size_t i = 0; i < n; ++i)
      for (float v : out[i])
        if (!std::isfinite(v))
          throw HostAcquireError("Non-finite Source pixel at frame " + std::to_string(req.frame));
  });
  auto &previous = evidence_[ordinal];
  if (previous.local.haveHash && (previous.digest != current.digest || previous.local.hash != current.local.hash))
    throw HostAcquireError("Source changed during Analyse.");
  previous = std::move(current);
  return frame;
}

Digest RepairSource::digest(std::size_t ordinal, const fr::Frame &) {
  const auto &frame = evidence_.at(ordinal);
  if (!frame.local.haveHash)
    throw HostAcquireError("Missing Source identity.");
  return frame.digest;
}

void RepairSource::verify() {
  for (std::size_t i = 0; i < count(); ++i) {
    const auto &f = evidence_[i];
    if (!f.local.haveHash)
      throw HostAcquireError("Incomplete Source capture.");
    reader_.verifyFrame(request(i), f.meta, f.local, f.digest);
    job_.progress("verifying", i + 1, count());
  }
}
} // namespace shiftloom::ma::nuke
