#include "framerepair/Raster.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

namespace shiftloom::fr::raster {
namespace {

using Px = std::array<float, 4>;

Px getClamped(const Image& img, std::int64_t x, std::int64_t y) {
  x = std::clamp<std::int64_t>(x, 0, static_cast<std::int64_t>(img.width) - 1);
  y = std::clamp<std::int64_t>(y, 0, static_cast<std::int64_t>(img.height) - 1);
  return img.data[static_cast<std::size_t>(y) * img.width + static_cast<std::size_t>(x)];
}

Px getTransparent(const Image& img, std::int64_t x, std::int64_t y) {
  if (x < 0 || y < 0 || x >= static_cast<std::int64_t>(img.width) || y >= static_cast<std::int64_t>(img.height))
    return Px{0.f, 0.f, 0.f, 0.f};
  return img.data[static_cast<std::size_t>(y) * img.width + static_cast<std::size_t>(x)];
}

// Pixel centres at +0.5; `clamped` repeats edge pixels, else transparent.
Px sampleBilinear(const Image& img, double x, double y, bool clamped) {
  const double fx = x - 0.5, fy = y - 0.5;
  const double x0 = std::floor(fx), y0 = std::floor(fy);
  const float tx = static_cast<float>(fx - x0), ty = static_cast<float>(fy - y0);
  const auto xi = static_cast<std::int64_t>(x0), yi = static_cast<std::int64_t>(y0);
  auto get = clamped ? getClamped : getTransparent;
  const Px a = get(img, xi, yi), b = get(img, xi + 1, yi), c = get(img, xi, yi + 1), d = get(img, xi + 1, yi + 1);
  Px o{};
  for (int i = 0; i < 4; ++i) {
    const float top = a[i] + (b[i] - a[i]) * tx;
    const float bot = c[i] + (d[i] - c[i]) * tx;
    o[i] = top + (bot - top) * ty;
  }
  return o;
}

Image half(const Image& src) {
  Image out(std::max<std::uint32_t>(src.width / 2 + src.width % 2, 1),
            std::max<std::uint32_t>(src.height / 2 + src.height % 2, 1));
  for (std::uint32_t y = 0; y < out.height; ++y) {
    for (std::uint32_t x = 0; x < out.width; ++x) {
      const std::int64_t sx = 2 * static_cast<std::int64_t>(x), sy = 2 * static_cast<std::int64_t>(y);
      float acc[4] = {0.f, 0.f, 0.f, 0.f};
      const std::int64_t taps[4][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};
      for (const auto& t : taps) {
        const Px p = getClamped(src, sx + t[0], sy + t[1]);
        for (int c = 0; c < 4; ++c) acc[c] += p[c];
      }
      Px& px = out.data[static_cast<std::size_t>(y) * out.width + x];
      for (int c = 0; c < 4; ++c) px[c] = acc[c] * 0.25f;
    }
  }
  return out;
}

float luma3(const Px& p) { return 0.2126f * p[0] + 0.7152f * p[1] + 0.0722f * p[2]; }

// f32::total_cmp order.
bool totalLess(float a, float b) {
  std::int32_t x, y;
  std::memcpy(&x, &a, 4);
  std::memcpy(&y, &b, 4);
  x ^= static_cast<std::int32_t>(static_cast<std::uint32_t>(x >> 31) >> 1);
  y ^= static_cast<std::int32_t>(static_cast<std::uint32_t>(y >> 31) >> 1);
  return x < y;
}

// ------------------------------------------------------------- block flow

struct Plane {
  std::int64_t w = 0, h = 0;
  std::vector<float> d;

  static Plane luma(const Image& img) {
    Plane p{static_cast<std::int64_t>(img.width), static_cast<std::int64_t>(img.height), {}};
    p.d.reserve(img.data.size());
    for (const Px& q : img.data) p.d.push_back(0.2126f * q[0] + 0.7152f * q[1] + 0.0722f * q[2] + 0.25f * q[3]);
    return p;
  }
  Plane half() const {
    Plane p{std::max<std::int64_t>(w / 2, 1), std::max<std::int64_t>(h / 2, 1), {}};
    p.d.resize(static_cast<std::size_t>(p.w * p.h));
    for (std::int64_t i = 0; i < p.w * p.h; ++i) {
      const std::int64_t x = i % p.w * 2, y = i / p.w * 2;
      auto g = [&](std::int64_t dx, std::int64_t dy) {
        return d[static_cast<std::size_t>(std::min(y + dy, h - 1) * w + std::min(x + dx, w - 1))];
      };
      p.d[static_cast<std::size_t>(i)] = (g(0, 0) + g(1, 0) + g(0, 1) + g(1, 1)) * 0.25f;
    }
    return p;
  }
  float get(std::int64_t x, std::int64_t y) const {
    return d[static_cast<std::size_t>(std::clamp<std::int64_t>(y, 0, h - 1) * w +
                                      std::clamp<std::int64_t>(x, 0, w - 1))];
  }
};

float sad(const Plane& a, const Plane& b, std::int64_t bx, std::int64_t by, std::int64_t bs, std::int64_t dx,
          std::int64_t dy) {
  float s = 0.f;
  for (std::int64_t y = by; y < by + bs; ++y)
    for (std::int64_t x = bx; x < bx + bs; ++x) s += std::fabs(a.get(x, y) - b.get(x + dx, y + dy));
  return s;
}

struct Flow {
  std::int64_t block = 8, cols = 0, rows = 0;
  std::vector<std::array<float, 2>> v;

  std::array<float, 2> at(double x, double y) const {
    if (v.empty()) return {0.f, 0.f};
    const double b = static_cast<double>(block);
    const double fx = std::clamp(x / b - 0.5, 0.0, static_cast<double>(cols - 1));
    const double fy = std::clamp(y / b - 0.5, 0.0, static_cast<double>(rows - 1));
    const auto x0 = static_cast<std::int64_t>(std::floor(fx)), y0 = static_cast<std::int64_t>(std::floor(fy));
    const std::int64_t x1 = std::min(x0 + 1, cols - 1), y1 = std::min(y0 + 1, rows - 1);
    const float tx = static_cast<float>(fx - static_cast<double>(x0));
    const float ty = static_cast<float>(fy - static_cast<double>(y0));
    auto g = [&](std::int64_t c, std::int64_t r) { return v[static_cast<std::size_t>(r * cols + c)]; };
    std::array<float, 2> o{};
    for (int i = 0; i < 2; ++i) {
      const float top = g(x0, y0)[i] + (g(x1, y0)[i] - g(x0, y0)[i]) * tx;
      const float bot = g(x0, y1)[i] + (g(x1, y1)[i] - g(x0, y1)[i]) * tx;
      o[i] = top + (bot - top) * ty;
    }
    return o;
  }
};

// block_flow(a, b, 8, 4). The inputs are thumbnails of at most 96 px, far
// below the app's search-work ceiling, so its grid is never coarsened.
Flow blockFlow(const Image& a, const Image& b) {
  constexpr std::int64_t win = 8, fine = 8, radius = 4;
  const std::int64_t w = a.width, h = a.height;
  Flow flow;
  flow.block = fine;
  flow.cols = std::max<std::int64_t>((w + fine - 1) / fine, 1);
  flow.rows = std::max<std::int64_t>((h + fine - 1) / fine, 1);
  const std::int64_t cols = flow.cols, rows = flow.rows, n = cols * rows;
  flow.v.assign(static_cast<std::size_t>(n), {0.f, 0.f});
  if (a.width != b.width || a.height != b.height || w < fine || h < fine) return flow;
  std::vector<Plane> pa{Plane::luma(a)}, pb{Plane::luma(b)};
  while (pa.size() < 4 && pa.back().w / 2 >= std::max(fine, win) * 2 && pa.back().h / 2 >= std::max(fine, win) * 2) {
    Plane na = pa.back().half(), nb = pb.back().half();
    pa.push_back(std::move(na));
    pb.push_back(std::move(nb));
  }
  const std::size_t top = pa.size() - 1;
  using Vec = std::array<std::int64_t, 2>;
  std::vector<Vec> cur(static_cast<std::size_t>(n), Vec{0, 0});
  for (std::size_t level = top + 1; level-- > 0;) {
    const Plane& la = pa[level];
    const Plane& lb = pb[level];
    const std::int64_t k = std::int64_t{1} << level;
    const std::int64_t lbs = std::max<std::int64_t>(win / k, 4);
    const std::int64_t r = level == top ? radius : 1;
    const std::vector<Vec> prev = cur;
    for (std::int64_t i = 0; i < n; ++i) {
      const std::int64_t c = i % cols, rr = i / cols;
      const std::int64_t bx = c * fine / k, by = rr * fine / k;
      std::vector<Vec> seeds{Vec{0, 0}};
      if (level != top) {
        const std::int64_t around[5][2] = {{0, 0}, {-1, 0}, {1, 0}, {0, -1}, {0, 1}};
        for (const auto& d : around) {
          const std::int64_t nc = c + d[0], nr = rr + d[1];
          if (nc >= 0 && nr >= 0 && nc < cols && nr < rows) {
            const Vec v = prev[static_cast<std::size_t>(nr * cols + nc)];
            seeds.push_back(Vec{v[0] * 2, v[1] * 2});
          }
        }
      }
      std::sort(seeds.begin(), seeds.end());
      seeds.erase(std::unique(seeds.begin(), seeds.end()), seeds.end());
      Vec best{0, 0};
      float bestScore = std::numeric_limits<float>::infinity();
      for (const Vec& s : seeds) {
        for (std::int64_t dy = -r; dy <= r; ++dy) {
          for (std::int64_t dx = -r; dx <= r; ++dx) {
            const Vec d{s[0] + dx, s[1] + dy};
            const float e = sad(la, lb, bx, by, lbs, d[0], d[1]) +
                            1e-4f * static_cast<float>(std::llabs(d[0]) + std::llabs(d[1]));
            if (e < bestScore) {
              best = d;
              bestScore = e;
            }
          }
        }
      }
      cur[static_cast<std::size_t>(i)] = best;
    }
  }
  const Plane& la = pa[0];
  const Plane& lb = pb[0];
  std::vector<std::array<float, 2>> sub(static_cast<std::size_t>(n));
  for (std::int64_t i = 0; i < n; ++i) {
    const std::int64_t bx = i % cols * fine, by = i / cols * fine;
    const Vec d = cur[static_cast<std::size_t>(i)];
    const float e0 = sad(la, lb, bx, by, win, d[0], d[1]);
    auto fit = [&](float em, float ep) {
      const float den = em - 2.0f * e0 + ep;
      return den > 1e-6f ? std::clamp(0.5f * (em - ep) / den, -0.5f, 0.5f) : 0.0f;
    };
    const float sx = fit(sad(la, lb, bx, by, win, d[0] - 1, d[1]), sad(la, lb, bx, by, win, d[0] + 1, d[1]));
    const float sy = fit(sad(la, lb, bx, by, win, d[0], d[1] - 1), sad(la, lb, bx, by, win, d[0], d[1] + 1));
    sub[static_cast<std::size_t>(i)] = {static_cast<float>(d[0]) + sx, static_cast<float>(d[1]) + sy};
  }
  for (std::int64_t i = 0; i < n; ++i) {
    const std::int64_t c = i % cols, r = i / cols;
    std::vector<float> xs, ys;
    for (std::int64_t dr = -1; dr <= 1; ++dr) {
      for (std::int64_t dc = -1; dc <= 1; ++dc) {
        const std::int64_t nc = c + dc, nr = r + dr;
        if (nc >= 0 && nr >= 0 && nc < cols && nr < rows) {
          const auto v = sub[static_cast<std::size_t>(nr * cols + nc)];
          xs.push_back(v[0]);
          ys.push_back(v[1]);
        }
      }
    }
    std::sort(xs.begin(), xs.end(), totalLess);
    std::sort(ys.begin(), ys.end(), totalLess);
    flow.v[static_cast<std::size_t>(i)] = {xs[xs.size() / 2], ys[ys.size() / 2]};
  }
  return flow;
}

}  // namespace

Image resample(const Image& src, std::uint32_t w, std::uint32_t h) {
  Image out(w, h);
  if (src.empty() || w == 0 || h == 0) return out;
  const double sx = static_cast<double>(w) / static_cast<double>(src.width);
  const double sy = static_cast<double>(h) / static_cast<double>(src.height);
  const double det = sx * sy;
  if (std::fabs(det) < 1e-300 || !std::isfinite(det)) return out;
  double m00 = sy / det, m11 = sx / det;  // inverse map, destination to source
  const double scale = std::sqrt(std::fabs(det));
  Image level;
  const Image* img = &src;
  if (scale < 0.5) {
    double s = scale, f = 1.0;
    level = half(src);
    f *= 0.5;
    s *= 2.0;
    while (s < 0.5 && level.width > 1 && level.height > 1) {
      level = half(level);
      f *= 0.5;
      s *= 2.0;
    }
    img = &level;
    m00 = f * m00;
    m11 = f * m11;
  }
  const double iw = img->width, ih = img->height;
  const double p0x = m00 * 0.5;
  for (std::uint32_t y = 0; y < h; ++y) {
    const double py = m11 * (static_cast<double>(y) + 0.5);
    for (std::uint32_t x = 0; x < w; ++x) {
      const double px = p0x + m00 * static_cast<double>(x);
      if (px < -1.0 || py < -1.0 || px > iw + 1.0 || py > ih + 1.0) continue;
      const Px s = sampleBilinear(*img, px, py, false);
      if (s[3] <= 0.0f) continue;
      // Normal blending onto the transparent destination leaves the sample.
      out.data[static_cast<std::size_t>(y) * w + x] = s;
    }
  }
  return out;
}

Signature signature(const Image& img) {
  static constexpr std::size_t bins = 4;
  constexpr std::uint32_t thumbSide = 96;
  Signature out;
  out.hist.assign(bins * bins * bins, 0.f);
  float n = 0.f;
  for (const Px& p : img.data) {
    const float a = p[3];
    float c[3] = {0.f, 0.f, 0.f};
    if (a > 1e-6f)
      for (int k = 0; k < 3; ++k) c[k] = p[k] / a * std::fmin(a, 1.0f);
    auto bin = [](float v) -> std::size_t {
      if (std::isnan(v)) return 0;
      return std::min<std::size_t>(static_cast<std::size_t>(std::clamp(v, 0.0f, 1.0f) * 4.0f), bins - 1);
    };
    out.hist[bin(c[0]) * bins * bins + bin(c[1]) * bins + bin(c[2])] += 1.0f;
    n += 1.0f;
  }
  if (n > 0.f)
    for (float& h : out.hist) h /= n;
  const std::uint32_t longest = std::max({img.width, img.height, 1u});
  if (longest > thumbSide) {
    const double s = static_cast<double>(thumbSide) / static_cast<double>(longest);
    auto side = [s](std::uint32_t v) {
      return std::max<std::uint32_t>(static_cast<std::uint32_t>(std::round(static_cast<double>(v) * s)), 8);
    };
    out.thumb = resample(img, side(img.width), side(img.height));
  } else {
    out.thumb = img;
  }
  return out;
}

float dissimilarity(const Signature& a, const Signature& b) {
  float hist = 0.f;
  for (std::size_t i = 0; i < a.hist.size() && i < b.hist.size(); ++i) hist += std::fabs(a.hist[i] - b.hist[i]);
  hist *= 0.5f;
  const Image& ta = a.thumb;
  const Image& tb = b.thumb;
  float motion = 1.0f;
  if (ta.width == tb.width && ta.height == tb.height && !ta.empty()) {
    const Flow f = blockFlow(tb, ta);
    float err = 0.f, n = 0.f;
    for (std::uint32_t y = 0; y < tb.height; ++y) {
      for (std::uint32_t x = 0; x < tb.width; ++x) {
        const auto v = f.at(x + 0.5, y + 0.5);
        const Px pa = sampleBilinear(ta, x + 0.5 + static_cast<double>(v[0]), y + 0.5 + static_cast<double>(v[1]), true);
        err += std::fabs(luma3(pa) - luma3(tb.data[static_cast<std::size_t>(y) * tb.width + x]));
        n += 1.0f;
      }
    }
    motion = std::fmin(err / std::fmax(n, 1.0f) * 4.0f, 1.0f);
  }
  return std::sqrt(hist * motion);
}

std::vector<std::size_t> detectCuts(const std::vector<float>& scores) {
  constexpr float threshold = 0.25f, peakRatio = 3.0f;
  constexpr std::size_t window = 4, minShot = 2;
  std::vector<std::size_t> cuts;
  for (std::size_t i = 1; i < scores.size(); ++i) {
    const float s = scores[i];
    if (s < threshold) continue;
    const std::size_t lo = std::max<std::size_t>(i > window ? i - window : 0, 1);
    const std::size_t hi = std::min(i + window, scores.size() - 1);
    std::vector<float> nb;
    for (std::size_t j = lo; j <= hi; ++j)
      if (j != i) nb.push_back(scores[j]);
    std::sort(nb.begin(), nb.end(), totalLess);
    const float med = nb.empty() ? 0.f : nb[nb.size() / 2];
    if (s < peakRatio * std::fmax(med, 0.02f)) continue;
    if (!cuts.empty() && i - cuts.back() < minShot) {
      if (s > scores[cuts.back()]) cuts.back() = i;  // keep the stronger of two close candidates
    } else {
      cuts.push_back(i);
    }
  }
  return cuts;
}

}  // namespace shiftloom::fr::raster
