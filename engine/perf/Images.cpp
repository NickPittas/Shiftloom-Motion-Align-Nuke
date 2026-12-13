#include "engine/perf/Images.h"

#include <cmath>

#include "engine/Proxy.h"

namespace shiftloom::ma::perf {
namespace {
template <class Fn>
void placed(const Picture& p, Fn&& fn) {
  for (std::int64_t y = 0; y < p.height; ++y) {
    const std::int64_t ty = y + p.originY;
    if (ty < 0 || ty >= static_cast<std::int64_t>(p.formatHeight)) continue;
    for (std::int64_t x = 0; x < p.width; ++x) {
      const std::int64_t tx = x + p.originX;
      if (tx < 0 || tx >= static_cast<std::int64_t>(p.formatWidth)) continue;
      fn(&p.rgba[static_cast<std::size_t>(y * p.width + x) * 4], static_cast<std::size_t>(ty * p.formatWidth + tx));
    }
  }
}
}  // namespace

Picture readFrame(FrameReader& reader, Role role, std::int64_t frame) {
  const char* what = role == Role::Target ? "Target" : role == Role::Source ? "Source" : "Match mask";
  Picture out;
  std::string error;
  if (!reader.read(role, frame, out, error)) refuse(std::string(what) + ": " + error);
  if (!out.wellFormed()) refuse(std::string(what) + ": frame " + std::to_string(frame) + " is not a complete picture");
  return out;
}

std::vector<float> formatFloats(const Picture& p) {
  std::vector<float> out(static_cast<std::size_t>(p.formatWidth) * p.formatHeight * 4, 0.0f);
  placed(p, [&](const float* px, std::size_t at) {
    const float k = p.alpha == Alpha::Straight ? px[3] : 1.0f;
    float* o = &out[at * 4];
    o[0] = px[0] * k;
    o[1] = px[1] * k;
    o[2] = px[2] * k;
    o[3] = px[3];
  });
  return out;
}

std::vector<float> maskPlane(const Picture& p) {
  std::vector<float> out(static_cast<std::size_t>(p.formatWidth) * p.formatHeight, 0.0f);
  placed(p, [&](const float* px, std::size_t at) {
    const float v = p.scalarMask ? px[0]
                    : p.alpha != Alpha::None ? px[3]
                                             : 0.2126f * px[0] + 0.7152f * px[1] + 0.0722f * px[2];
    out[at] = std::isfinite(v) ? std::fmin(std::fmax(v, 0.0f), 1.0f) : 0.0f;
  });
  return out;
}

std::vector<std::uint8_t> analysisQ(const Picture& picture, const std::string& what) {
  const std::vector<float> pixels = formatFloats(picture);
  std::vector<std::uint8_t> q(static_cast<std::size_t>(kProxyWidth) * kProxyHeight);
  bool nonFinite = false;
  buildAnalysisQ8(pixels.data(), 4, static_cast<int>(picture.formatWidth), static_cast<int>(picture.formatHeight), false,
                  AnalysisColor::LinearRec709, q.data(), nonFinite);
  if (nonFinite) refuse(what + " has non-finite RGB");
  return q;
}

}  // namespace shiftloom::ma::perf
