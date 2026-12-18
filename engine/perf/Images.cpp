#include "engine/perf/Images.h"

#include <algorithm>
#include <cmath>
#include <cstring>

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

constexpr float kAlphaFloor = 1e-6f;

float linearToSrgb(float v) { return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f; }
}  // namespace

Picture readFrame(FrameReader& reader, Role role, std::int64_t frame, Picture reuse) {
  const char* what = role == Role::Target ? "Target" : role == Role::Source ? "Source" : "Match mask";
  Picture out;
  out.rgba = std::move(reuse.rgba);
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

void encode8Rows(const Picture& p, bool linear, std::uint32_t y0, std::uint32_t y1, std::uint8_t* rgb) {
  const std::size_t w = p.formatWidth;
  y1 = std::min(y1, p.formatHeight);
  if (y0 >= y1) return;
  std::memset(rgb + static_cast<std::size_t>(y0) * w * 3, 0, static_cast<std::size_t>(y1 - y0) * w * 3);
  for (std::int64_t ty = y0; ty < static_cast<std::int64_t>(y1); ++ty) {
    const std::int64_t y = ty - p.originY;
    if (y < 0 || y >= static_cast<std::int64_t>(p.height)) continue;
    for (std::int64_t x = 0; x < static_cast<std::int64_t>(p.width); ++x) {
      const std::int64_t tx = x + p.originX;
      if (tx < 0 || tx >= static_cast<std::int64_t>(w)) continue;
      const float* px = &p.rgba[(static_cast<std::size_t>(y) * p.width + static_cast<std::size_t>(x)) * 4];
      float v[3] = {px[0], px[1], px[2]};
      if (p.alpha != Alpha::None) {
        const float a = px[3];
        if (!std::isfinite(a) || a <= kAlphaFloor) continue;
        if (p.alpha == Alpha::Premultiplied)
          for (float& c : v) c /= a;
      }
      if (!std::isfinite(v[0]) || !std::isfinite(v[1]) || !std::isfinite(v[2])) continue;
      std::uint8_t* o = rgb + (static_cast<std::size_t>(ty) * w + static_cast<std::size_t>(tx)) * 3;
      for (int c = 0; c < 3; ++c) {
        const float clamped = std::fmin(std::fmax(v[c], 0.0f), 1.0f);
        o[c] = static_cast<std::uint8_t>((linear ? linearToSrgb(clamped) : clamped) * 255.0f + 0.5f);
      }
    }
  }
}

}  // namespace shiftloom::ma::perf
