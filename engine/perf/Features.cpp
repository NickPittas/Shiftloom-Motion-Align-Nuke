#include "engine/perf/Features.h"

#include <algorithm>
#include <cmath>

namespace shiftloom::ma::perf {
namespace {

using Point = std::array<float, 2>;
using Point3 = std::array<float, 3>;

constexpr int kOval[36] = {10,  338, 297, 332, 284, 251, 389, 356, 454, 323, 361, 288, 397, 365, 379, 378, 400, 377,
                           152, 148, 176, 149, 150, 136, 172, 58,  132, 93,  234, 127, 162, 21,  54,  103, 67,  109};
constexpr float kEyeCanon = 60.0f;
constexpr float kEyeCenterX = 64.0f, kEyeCenterY = 52.0f;
constexpr float kEyeMin2d = 8.0f;
constexpr float kRatioMin = 0.5f, kRatioMax = 2.0f;
constexpr float kOvalInset = 2.0f;
constexpr int kGrid = 9;
constexpr float kSpacing[4] = {2.0f, 2.0f, 2.0f, 3.0f};
// Deterministic tie order: the first strictly lower cost wins.
constexpr float kShifts[9][2] = {{0, 0}, {0, -2}, {-2, 0}, {2, 0}, {0, 2}, {-2, -2}, {2, -2}, {-2, 2}, {2, 2}};
constexpr float kWeightMin = 20.25f, kStdMin = 3.0f;
// lip geometry (3), lip change, expression (2), head (5)
constexpr float kFloors[11] = {0.06f, 0.05f, 0.08f, 0.04f, 0.10f, 0.25f, 12.0f, 8.0f, 6.0f, 0.05f, 0.04f};

float dist3(const Point3& a, const Point3& b) {
  const float dx = b[0] - a[0], dy = b[1] - a[1], dz = b[2] - a[2];
  return std::sqrt(dx * dx + dy * dy + dz * dz);
}
float dist2(const Point& a, const Point& b) {
  const float dx = b[0] - a[0], dy = b[1] - a[1];
  return std::sqrt(dx * dx + dy * dy);
}
Point xy(const FaceObservation& f, int i) { return {f.xyz[i][0], f.xyz[i][1]}; }

struct FaceFrame {
  float dx = 0, dy = 0, span2 = 0, eye3 = 0;
  Point mid{};

  bool build(const FaceObservation& face) {
    const Point3 a = face.xyz[33], b = face.xyz[263];
    dx = b[0] - a[0];
    dy = b[1] - a[1];
    span2 = dx * dx + dy * dy;
    const float span = std::sqrt(span2);
    if (!std::isfinite(span2) || !std::isfinite(span) || span < kEyeMin2d) return false;
    const float d0 = b[0] - a[0], d1 = b[1] - a[1], d2 = b[2] - a[2];
    eye3 = std::sqrt(d0 * d0 + d1 * d1 + d2 * d2);
    if (!std::isfinite(eye3) || eye3 <= 0.0f) return false;
    mid = {(a[0] + b[0]) * 0.5f, (a[1] + b[1]) * 0.5f};
    return true;
  }
  Point toCanon(const Point& p) const {
    const float ox = p[0] - mid[0], oy = p[1] - mid[1];
    const float s = kEyeCanon / span2;
    return {s * (dx * ox + dy * oy) + kEyeCenterX, s * (-dy * ox + dx * oy) + kEyeCenterY};
  }
  Point toFormat(const Point& c) const {
    const float ox = c[0] - kEyeCenterX, oy = c[1] - kEyeCenterY;
    const float s = 1.0f / kEyeCanon;
    return {mid[0] + s * (dx * ox - dy * oy), mid[1] + s * (dy * ox + dx * oy)};
  }
  std::vector<Point> oval(const FaceObservation& face) const {
    std::vector<Point> points;
    for (const int i : kOval) points.push_back(toCanon(xy(face, i)));
    Point c{0.0f, 0.0f};
    for (const Point& p : points) c = {c[0] + p[0], c[1] + p[1]};
    const float n = static_cast<float>(points.size());
    c = {c[0] / n, c[1] / n};
    float radius = 0.0f;
    for (const Point& p : points) radius += dist2(p, c);
    radius /= n;
    const float factor = std::fmax(1.0f - kOvalInset / radius, 0.0f);
    for (Point& p : points) p = {c[0] + (p[0] - c[0]) * factor, c[1] + (p[1] - c[1]) * factor};
    return points;
  }
};

bool inside(const Point& point, const std::vector<Point>& poly) {
  bool result = false;
  const std::size_t n = poly.size();
  for (std::size_t i = 0; i < n; ++i) {
    const Point& a = poly[i];
    const Point& b = poly[(i + 1) % n];
    if ((a[1] > point[1]) != (b[1] > point[1])) {
      const float at = a[0] + (point[1] - a[1]) * (b[0] - a[0]) / (b[1] - a[1]);
      if (point[0] < at) result = !result;
    }
  }
  return result;
}

// Bilinear luma requiring every tap in bounds and supported.
std::optional<float> sampleLuma(const std::vector<float>& luma, const std::vector<std::uint8_t>& valid, std::int64_t w,
                                std::int64_t h, float x, float y) {
  x -= 0.5f;
  y -= 0.5f;
  const float x0 = std::floor(x), y0 = std::floor(y);
  const float fx = x - x0, fy = y - y0;
  if (!(x0 > -2e9f && x0 < 2e9f && y0 > -2e9f && y0 < 2e9f)) return std::nullopt;
  const std::int64_t xi = static_cast<std::int64_t>(x0), yi = static_cast<std::int64_t>(y0);
  float acc = 0.0f;
  for (int dx = 0; dx < 2; ++dx) {
    const float wx = dx ? fx : 1.0f - fx;
    for (int dy = 0; dy < 2; ++dy) {
      const float wy = dy ? fy : 1.0f - fy;
      const std::int64_t px = xi + dx, py = yi + dy;
      if (px < 0 || px >= w || py < 0 || py >= h) return std::nullopt;
      const std::size_t idx = static_cast<std::size_t>(py * w + px);
      if (valid[idx] == 0) return std::nullopt;
      acc += wx * wy * luma[idx];
    }
  }
  return acc;
}

float sampleMask(const std::vector<float>& mask, std::int64_t w, std::int64_t h, float x, float y) {
  x -= 0.5f;
  y -= 0.5f;
  const float x0 = std::floor(x), y0 = std::floor(y);
  const float fx = x - x0, fy = y - y0;
  if (!(x0 > -2e9f && x0 < 2e9f && y0 > -2e9f && y0 < 2e9f)) return 0.0f;
  const std::int64_t xi = static_cast<std::int64_t>(x0), yi = static_cast<std::int64_t>(y0);
  float acc = 0.0f;
  for (int dx = 0; dx < 2; ++dx) {
    const float wx = dx ? fx : 1.0f - fx;
    for (int dy = 0; dy < 2; ++dy) {
      const float wy = dy ? fy : 1.0f - fy;
      const std::int64_t px = xi + dx, py = yi + dy;
      if (px >= 0 && px < w && py >= 0 && py < h) {
        const float v = mask[static_cast<std::size_t>(py * w + px)];
        if (std::isfinite(v)) acc += wx * wy * v;
      }
    }
  }
  return acc;
}

float quantileF(const std::vector<float>& sorted, float p) {
  const std::size_t n = sorted.size();
  if (n == 0) return 0.0f;
  if (n == 1) return sorted[0];
  const float h = p * (static_cast<float>(n) - 1.0f);
  const std::size_t lo = static_cast<std::size_t>(std::floor(h));
  const std::size_t hi = std::min(lo + 1, n - 1);
  return sorted[lo] + (h - static_cast<float>(lo)) * (sorted[hi] - sorted[lo]);
}

std::array<Point, 4> gridCenters(const FaceFrame& frame, const FaceObservation& face) {
  const auto mid = [&](int a, int b) {
    const Point pa = frame.toCanon(xy(face, a)), pb = frame.toCanon(xy(face, b));
    return Point{(pa[0] + pb[0]) * 0.5f, (pa[1] + pb[1]) * 0.5f};
  };
  return {mid(33, 133), mid(362, 263), frame.toCanon(xy(face, 1)), mid(13, 14)};
}

Point tapAt(const Point& center, float spacing, int row, int col) {
  return {center[0] + (static_cast<float>(col) - 4.0f) * spacing, center[1] + (static_cast<float>(row) - 4.0f) * spacing};
}

Patch sampleGrid(const FaceFrame& frame, const std::vector<Point>& oval, const std::vector<float>& luma,
                 const std::vector<std::uint8_t>& valid, std::int64_t w, std::int64_t h, const Point& center, float spacing) {
  Patch out;
  for (int row = 0; row < kGrid; ++row) {
    for (int col = 0; col < kGrid; ++col) {
      const Point canon = tapAt(center, spacing, row, col);
      if (!inside(canon, oval)) continue;
      const Point format = frame.toFormat(canon);
      if (const auto v = sampleLuma(luma, valid, w, h, format[0], format[1])) {
        const std::size_t at = static_cast<std::size_t>(row * kGrid + col);
        out.luma[at] = *v;
        out.support[at] = true;
      }
    }
  }
  return out;
}

template <std::size_t N>
float groupDiff(const std::array<float, N>& a, const std::array<float, N>& b) {
  float sum = 0.0f;
  for (std::size_t i = 0; i < N; ++i) sum += std::fmin(std::fabs(a[i] - b[i]), 1.0f);
  return sum / static_cast<float>(N);
}

}  // namespace

Sample Sample::unavailable(const FaceKey& key) {
  Sample s;
  s.key = key;
  s.flags = kFlagMissing;
  s.derivativeBroken = true;
  return s;
}

Sample extractSample(const Measurement& m, const std::vector<float>* maskPlane) {
  const std::int64_t w = m.width, h = m.height;
  const std::size_t pixels = static_cast<std::size_t>(w * h);
  if (w == 0 || h == 0) refuse("the face measurement has no pixels");
  if (m.rgb.size() != pixels * 3 || m.valid.size() != pixels) refuse("the face measurement is internally inconsistent");
  const std::vector<float>* mask = m.key.stream == Stream::Target ? maskPlane : nullptr;
  if (mask && mask->size() != pixels) refuse("the match mask does not match the frame");

  Sample sample;
  sample.key = m.key;
  sample.candidates = static_cast<std::uint8_t>(std::min<std::size_t>(m.faces.size(), 255));
  if (m.faces.empty()) {
    sample.flags |= kFlagMissing;
    return sample;
  }
  if (m.faces.size() > 1) {
    sample.flags |= kFlagAmbiguous;
    return sample;
  }
  const FaceObservation& face = m.faces[0];
  if (face.xyz.size() != 478) refuse("the face observation has the wrong landmark count");
  FaceFrame frame;
  if (!frame.build(face)) return sample;

  std::vector<float> luma(pixels);
  for (std::size_t i = 0; i < pixels; ++i)
    luma[i] = 0.2126f * static_cast<float>(m.rgb[i * 3]) + 0.7152f * static_cast<float>(m.rgb[i * 3 + 1]) +
              0.0722f * static_cast<float>(m.rgb[i * 3 + 2]);
  const std::vector<Point> oval = frame.oval(face);
  const std::array<Point, 4> centers = gridCenters(frame, face);
  const bool isTarget = m.key.stream == Stream::Target;
  for (int g = 0; g < 4; ++g) {
    if (isTarget) {
      sample.grids.push_back(sampleGrid(frame, oval, luma, m.valid, w, h, centers[g], kSpacing[g]));
    } else {
      for (const auto& shift : kShifts)
        sample.grids.push_back(sampleGrid(frame, oval, luma, m.valid, w, h,
                                          {centers[g][0] + shift[0], centers[g][1] + shift[1]}, kSpacing[g]));
    }
  }
  if (mask) {
    sample.maskWeight.assign(4 * kGridCells, 0.0f);
    for (int g = 0; g < 4; ++g)
      for (int row = 0; row < kGrid; ++row)
        for (int col = 0; col < kGrid; ++col) {
          const Point format = frame.toFormat(tapAt(centers[g], kSpacing[g], row, col));
          sample.maskWeight[g * kGridCells + row * kGrid + col] = sampleMask(*mask, w, h, format[0], format[1]);
        }
  }

  const auto supported = [&](int i) {
    return sampleLuma(luma, m.valid, w, h, face.xyz[i][0], face.xyz[i][1]).has_value();
  };
  sample.mouthSupported = true;
  for (const int i : {13, 14, 61, 291, 82, 83, 84, 85, 86, 87, 312, 313, 314, 315, 316, 317})
    sample.mouthSupported = sample.mouthSupported && supported(i);
  bool eyesNose = true;
  for (const int i : {33, 133, 362, 263, 1}) eyesNose = eyesNose && supported(i);

  const Point a = xy(face, 33), b = xy(face, 263);
  const Point center{(a[0] + b[0]) * 0.5f, (a[1] + b[1]) * 0.5f};
  sample.center = center;
  sample.eye = dist2(a, b);
  sample.eye3 = frame.eye3;
  if (center[0] < 0.0f || center[0] >= static_cast<float>(w) || center[1] < 0.0f || center[1] >= static_cast<float>(h))
    sample.flags |= kFlagOutside;

  bool ovalSupported = true;
  if (mask) {
    float coverage = 0.0f;
    for (int g = 0; g < 4; ++g)
      for (std::size_t i = 0; i < kGridCells; ++i)
        if (sample.grids[g].support[i]) coverage += sample.maskWeight[g * kGridCells + i];
    ovalSupported = coverage > 0.0f;
  }
  sample.eligible = ovalSupported;

  Raw raw;
  if (sample.mouthSupported) {
    bool maskOk = true;
    if (mask)
      maskOk = sampleMask(*mask, w, h, face.xyz[13][0], face.xyz[13][1]) +
                   sampleMask(*mask, w, h, face.xyz[14][0], face.xyz[14][1]) >
               0.0f;
    if (maskOk) {
      float paired = 0.0f;
      for (int k = 0; k < 6; ++k) paired += dist3(face.xyz[82 + k], face.xyz[312 + k]);
      paired /= 6.0f;
      raw.lipGeom = std::array<float, 3>{dist3(face.xyz[13], face.xyz[14]) / frame.eye3, paired / frame.eye3,
                                         dist3(face.xyz[61], face.xyz[291]) / frame.eye3};
    }
  }
  const auto jaw = face.scores.find("jawOpen"), left = face.scores.find("mouthSmileLeft"),
             right = face.scores.find("mouthSmileRight");
  if (jaw != face.scores.end() && left != face.scores.end() && right != face.scores.end())
    raw.expression = std::array<float, 2>{jaw->second, (left->second + right->second) * 0.5f};
  if (eyesNose) {
    const auto& t = face.matrix;
    const auto degrees = [](float r) { return r * 180.0f / 3.14159265358979323846f; };
    const float yaw = degrees(std::asin(std::fmin(std::fmax(-t[2][0], -1.0f), 1.0f)));
    const float pitch = degrees(std::atan2(t[2][1], t[2][2]));
    const float roll = degrees(std::atan2(t[1][0], t[0][0]));
    raw.head = std::array<float, 5>{yaw, pitch, roll, center[0] / static_cast<float>(w), center[1] / static_cast<float>(h)};
  }
  if (sample.mouthSupported) {
    const float d = dist2(xy(face, 13), xy(face, 14));
    if (std::isfinite(d)) raw.mouth2 = d;
  }
  sample.raw = raw;
  return sample;
}

void selectSubject(Sample* samples, std::size_t count, const std::int64_t* native) {
  for (std::size_t i = 1; i < count; ++i)
    if (!(native[i] > native[i - 1] && native[i] - native[i - 1] == 1)) samples[i].derivativeBroken = true;
  bool tracked = false, broken = false, ambiguousSeen = false;
  Point lastCenter{0.0f, 0.0f};
  float lastEye = 0.0f;
  const auto lose = [&] {
    if (tracked) {
      tracked = false;
      broken = true;
    }
  };
  for (std::size_t i = 0; i < count; ++i) {
    Sample& s = samples[i];
    if (s.candidates == 0) {
      lose();
    } else if (s.candidates == 1) {
      if (!s.eligible) {
        lose();
        continue;
      }
      const Point center = s.center.value_or(Point{0.0f, 0.0f});
      if (broken) {
        s.flags |= kFlagUnassociated;
      } else if (tracked) {
        const float movement = dist2(center, lastCenter);
        const float ratio = s.eye.value_or(0.0f) / lastEye;
        if (movement > lastEye || !std::isfinite(ratio) || ratio < kRatioMin || ratio > kRatioMax) {
          s.flags |= kFlagDiscontinuity | kFlagUnassociated;
          tracked = false;
          broken = true;
        } else {
          lastCenter = center;
          lastEye = s.eye.value_or(0.0f);
        }
      } else if (ambiguousSeen) {
        s.flags |= kFlagUnassociated;
      } else {
        tracked = true;
        lastCenter = center;
        lastEye = s.eye.value_or(0.0f);
      }
    } else {
      s.flags |= kFlagAmbiguous;
      lose();
      ambiguousSeen = true;
    }
  }
}

void normalizeSamples(Sample* samples, std::size_t count, const std::int64_t* native, const Rate& fps) {
  const float rate = fps.den != 0 ? static_cast<float>(fps.num) / static_cast<float>(fps.den) : 0.0f;
  std::vector<std::optional<float>> change(count);
  for (std::size_t i = 1; i < count; ++i) {
    if (!(native[i] > native[i - 1] && native[i] - native[i - 1] == 1) || samples[i].derivativeBroken) continue;
    const Sample& p = samples[i - 1];
    const Sample& c = samples[i];
    if (!p.raw || !p.raw->mouth2 || !p.eye3 || !c.raw || !c.raw->mouth2 || !c.eye3) continue;
    const float m0 = *p.raw->mouth2, e0 = *p.eye3, m1 = *c.raw->mouth2, e1 = *c.eye3;
    if (e0 <= 0.0f || e1 <= 0.0f || !std::isfinite(m0) || !std::isfinite(m1) || !std::isfinite(e0) || !std::isfinite(e1))
      continue;
    const float v = (m1 / e1 - m0 / e0) * rate / 25.0f;
    if (std::isfinite(v)) change[i] = v;
  }
  std::array<std::vector<float>, 11> columns;
  for (std::size_t i = 0; i < count; ++i) {
    if (!samples[i].raw) continue;
    const Raw& raw = *samples[i].raw;
    if (raw.lipGeom)
      for (int k = 0; k < 3; ++k) columns[k].push_back((*raw.lipGeom)[k]);
    if (change[i]) columns[3].push_back(*change[i]);
    if (raw.expression)
      for (int k = 0; k < 2; ++k) columns[4 + k].push_back((*raw.expression)[k]);
    if (raw.head)
      for (int k = 0; k < 5; ++k) columns[6 + k].push_back((*raw.head)[k]);
  }
  std::array<std::optional<std::pair<float, float>>, 11> stats;
  for (int c = 0; c < 11; ++c) {
    std::vector<float> sorted;
    for (const float v : columns[c])
      if (std::isfinite(v)) sorted.push_back(v);
    if (sorted.empty()) continue;
    std::stable_sort(sorted.begin(), sorted.end());
    const float median = quantileF(sorted, 0.5f);
    const float scale = std::fmax(quantileF(sorted, 0.95f) - quantileF(sorted, 0.05f), kFloors[c]);
    if (std::isfinite(scale) && scale > 0.0f) stats[c] = std::make_pair(median, scale);
  }
  const auto nz = [&](float v, int c) -> std::optional<float> {
    if (!stats[c]) return std::nullopt;
    const float out = (v - stats[c]->first) / stats[c]->second;
    if (!std::isfinite(out)) return std::nullopt;
    return out;
  };
  for (std::size_t i = 0; i < count; ++i) {
    Sample& s = samples[i];
    if (!s.raw) {
      s.norm.reset();
      continue;
    }
    const Raw& raw = *s.raw;
    Norm norm;
    if (raw.lipGeom) {
      const auto a = nz((*raw.lipGeom)[0], 0), b = nz((*raw.lipGeom)[1], 1), c = nz((*raw.lipGeom)[2], 2);
      if (a && b && c) norm.lipGeom = std::array<float, 3>{*a, *b, *c};
    }
    if (change[i]) norm.change = nz(*change[i], 3);
    if (raw.expression) {
      const auto a = nz((*raw.expression)[0], 4), b = nz((*raw.expression)[1], 5);
      if (a && b) norm.expression = std::array<float, 2>{*a, *b};
    }
    if (raw.head) {
      std::array<float, 5> out{};
      bool all = true;
      for (int k = 0; k < 5; ++k) {
        const auto v = nz((*raw.head)[k], 6 + k);
        all = all && v.has_value();
        out[k] = v.value_or(0.0f);
      }
      if (all) norm.head = out;
    }
    s.norm = norm;
  }
}

PairCost scorePair(const Sample& t, const Sample& s, Priority priority) {
  PairCost out;
  out.flags = static_cast<std::uint16_t>(t.flags | s.flags);
  if (!t.eligible || !s.eligible) {
    out.flags |= kFlagMissing;
    return out;
  }
  const bool face = priority == Priority::Face;
  const float pw[4] = {face ? 0.20f : 0.10f, face ? 0.20f : 0.10f, face ? 0.20f : 0.10f, face ? 0.40f : 0.70f};
  const float gw[4] = {face ? 0.30f : 0.40f, face ? 0.10f : 0.20f, face ? 0.25f : 0.30f, face ? 0.35f : 0.10f};

  float costs[4] = {0, 0, 0, 0};
  bool valid[4] = {false, false, false, false};
  std::array<std::optional<std::array<float, 2>>, 4> offsets;
  bool lowDetail = false;
  for (int g = 0; g < 4; ++g) {
    if (static_cast<std::size_t>(g) >= t.grids.size()) continue;
    const Patch& tg = t.grids[g];
    bool have = false;
    float bestCost = 0, bestWeight = 0;
    int bestShift = 0;
    for (int si = 0; si < 9; ++si) {
      const std::size_t at = static_cast<std::size_t>(g * 9 + si);
      if (at >= s.grids.size()) continue;
      const Patch& sg = s.grids[at];
      const auto weight = [&](std::size_t i) {
        if (!(tg.support[i] && sg.support[i])) return 0.0f;
        return t.maskWeight.empty() ? 1.0f : t.maskWeight[g * kGridCells + i];
      };
      float w = 0, tw = 0, sw = 0;
      for (std::size_t i = 0; i < kGridCells; ++i) {
        const float wi = weight(i);
        if (wi > 0.0f) {
          w += wi;
          tw += wi * tg.luma[i];
          sw += wi * sg.luma[i];
        }
      }
      if (w < kWeightMin) continue;
      const float mt = tw / w, ms = sw / w;
      float vt = 0, vs = 0, cov = 0;
      for (std::size_t i = 0; i < kGridCells; ++i) {
        const float wi = weight(i);
        if (wi > 0.0f) {
          const float dt = tg.luma[i] - mt, ds = sg.luma[i] - ms;
          vt += wi * dt * dt;
          vs += wi * ds * ds;
          cov += wi * dt * ds;
        }
      }
      const float stdT = std::sqrt(vt / w), stdS = std::sqrt(vs / w);
      if (!std::isfinite(stdT) || !std::isfinite(stdS) || stdT < kStdMin || stdS < kStdMin) {
        lowDetail = true;
        continue;
      }
      const float ncc = cov / (std::sqrt(vt) * std::sqrt(vs));
      const float cost = (1.0f - std::fmin(std::fmax(ncc, -1.0f), 1.0f)) * 0.5f;
      if (!std::isfinite(ncc) || !std::isfinite(cost)) continue;
      if (!have || cost < bestCost) {
        have = true;
        bestCost = cost;
        bestWeight = w;
        bestShift = si;
      }
    }
    if (have) {
      valid[g] = true;
      costs[g] = bestCost;
      out.support[g] = bestWeight / static_cast<float>(kGridCells);
      offsets[g] = std::array<float, 2>{kShifts[bestShift][0], kShifts[bestShift][1]};
    }
  }
  if (lowDetail) out.flags |= kFlagLowDetail;
  float pSum = 0, pW = 0;
  for (int g = 0; g < 4; ++g)
    if (valid[g]) {
      pSum += pw[g] * costs[g];
      pW += pw[g];
    }
  if (pW > 0.0f && std::isfinite(pSum / pW)) out.patch = pSum / pW;
  if (!out.patch) out.flags |= kFlagMissingCue;
  out.offsets = offsets;
  if (!t.norm || !s.norm) {
    out.flags |= kFlagMissingCue;
    return out;
  }
  const Norm &tn = *t.norm, &sn = *s.norm;
  const bool speechMissing = priority == Priority::Lips && !(t.mouthSupported && s.mouthSupported);
  if (speechMissing) out.flags |= kFlagMissingCue;
  float acc[4] = {0, 0, 0, 0};
  bool avail[4] = {false, false, false, false};
  if (!speechMissing) {
    if (tn.lipGeom && sn.lipGeom) {
      avail[0] = true;
      acc[0] = groupDiff(*tn.lipGeom, *sn.lipGeom);
    }
    if (tn.change && sn.change) {
      avail[1] = true;
      acc[1] = std::fmin(std::fabs(*tn.change - *sn.change), 1.0f);
    }
    if (tn.expression && sn.expression) {
      avail[2] = true;
      acc[2] = groupDiff(*tn.expression, *sn.expression);
    }
  }
  if (tn.head && sn.head) {
    avail[3] = true;
    acc[3] = groupDiff(*tn.head, *sn.head);
  }
  float lSum = 0, lW = 0;
  for (int g = 0; g < 4; ++g)
    if (avail[g]) {
      lSum += gw[g] * acc[g];
      lW += gw[g];
    }
  if (lW > 0.0f && std::isfinite(lSum / lW)) out.landmark = lSum / lW;
  if (!out.landmark) out.flags |= kFlagMissingCue;
  return out;
}

}  // namespace shiftloom::ma::perf
