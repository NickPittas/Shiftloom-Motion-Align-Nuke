// Analyse (app src/comp/frame_repair.rs): exact duplicates and the cut series.
#include <cmath>

#include "framerepair/FrameRepair.h"
#include "framerepair/Internal.h"
#include "framerepair/Raster.h"

namespace shiftloom::fr {
namespace {

bool finitePixel(const std::array<float, 4>& p) {
  return std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]) && std::isfinite(p[3]);
}

// Same alpha state, size and every component finite and equal.
bool exactDuplicate(const Frame& prev, const Frame& frame) {
  if (prev.alpha != frame.alpha || prev.image.width != frame.image.width ||
      prev.image.height != frame.image.height || prev.image.data.size() != frame.image.data.size())
    return false;
  for (std::size_t i = 0; i < frame.image.data.size(); ++i) {
    const auto& p = prev.image.data[i];
    const auto& q = frame.image.data[i];
    if (!finitePixel(p) || !finitePixel(q) || p != q) return false;
  }
  return true;
}

// The frame as the cut series sees it: associated colour, downscaled.
Image analysisImage(const Frame& frame, std::uint32_t width) {
  const Image& img = frame.image;
  Image src(img.width, img.height);
  switch (frame.alpha) {
    case AlphaState::None:
      for (std::size_t i = 0; i < img.data.size(); ++i)
        src.data[i] = {img.data[i][0], img.data[i][1], img.data[i][2], 1.0f};
      break;
    case AlphaState::Straight:
      for (std::size_t i = 0; i < img.data.size(); ++i) {
        const auto& p = img.data[i];
        src.data[i] = {p[0] * p[3], p[1] * p[3], p[2] * p[3], p[3]};
      }
      break;
    case AlphaState::Premultiplied:
      src.data = img.data;
      break;
  }
  if (width == 0 || width >= img.width || img.width == 0) return src;
  const double scaled = std::round(static_cast<double>(width) * img.height / static_cast<double>(img.width));
  return raster::resample(src, width, scaled < 1.0 ? 1u : static_cast<std::uint32_t>(scaled));
}

}  // namespace

namespace detail {

void checkCancelled(Job& job) {
  if (job.cancelled()) throw Error(ErrorKind::Cancelled, "cancelled");
}

Frame readFrame(Source& source, std::size_t ordinal) {
  Frame frame = source.read(ordinal);
  if (frame.image.empty() ||
      frame.image.data.size() != static_cast<std::size_t>(frame.image.width) * frame.image.height)
    throw Error(ErrorKind::Input, "frame " + std::to_string(ordinal) + " has no full picture");
  return frame;
}

}  // namespace detail

Analysis analyse(Source& source, Job& job, const AnalyseOptions& options) {
  const std::size_t len = source.count();
  if (len == 0) throw Error(ErrorKind::Input, "the trimmed clip has no frames");
  Analysis out;
  out.count = len;
  Frame prev;
  raster::Signature prevSignature;
  std::uint32_t width = 0, height = 0;
  Placement placement;
  // Frame 0 sentinel plus one step per non-exact transition.
  std::vector<float> steps{0.0f};
  std::vector<std::size_t> ordinals{0};
  for (std::size_t ordinal = 0; ordinal < len; ++ordinal) {
    detail::checkCancelled(job);
    Frame frame = detail::readFrame(source, ordinal);
    if (ordinal == 0) {
      width = frame.image.width;
      height = frame.image.height;
      placement = frame.placement;
    } else if (frame.image.width != width || frame.image.height != height || frame.placement != placement) {
      throw Error(ErrorKind::Input, "frame " + std::to_string(ordinal) + " changes the picture geometry");
    }
    if (ordinal > 0 && exactDuplicate(prev, frame)) {
      out.duplicates.push_back(ordinal);  // the identical signature is reused
    } else {
      raster::Signature sig = raster::signature(analysisImage(frame, options.analysisWidth));
      if (ordinal > 0) {
        steps.push_back(raster::dissimilarity(prevSignature, sig));
        ordinals.push_back(ordinal);
      }
      prevSignature = std::move(sig);
    }
    prev = std::move(frame);
    job.progress("analysing", ordinal + 1, len);
  }
  if (ordinals.size() > 1)
    for (std::size_t index : raster::detectCuts(steps))
      if (index < ordinals.size()) out.cuts.push_back(ordinals[index]);
  return out;
}

}  // namespace shiftloom::fr
