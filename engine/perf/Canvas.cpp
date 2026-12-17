// Analysis canvas projection, coverage and channel planes (plan R4 C2, C7, D1, D8). Analysis only: nothing here reaches an
// output pixel, donor proof or staged slot. Declarations live in Canvas.h.
#include "engine/perf/Canvas.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>

#include "engine/NativeInput.h"
#include "engine/Proxy.h"

namespace shiftloom::ma::perf {
namespace {

constexpr double kMinScale = 1e-4;
constexpr double kMinDeterminant = 1e-8;
constexpr double kMaxPrefilterTaps = 64;
constexpr std::uint8_t kMaxClipVertices = 8;

// Projection planes of a native picture, interleaved per native pixel: channels 0..2 premultiplied RGB (formatFloats order),
// channel 3 the raw alpha (formatFloats order), channel 4 the coverage alpha (None = 1, otherwise clamped alpha).
constexpr int kProjectionChannels = 5;

// Interleaved plane on the native grid. Pixel (x, y) of the picture sits at native grid (originX + x, originY + y).
struct CanvasPlane {
  const float* data = nullptr;
  int channels = 0;
  std::int64_t width = 0, height = 0;
  std::int64_t originX = 0, originY = 0;
};

// Canvas-to-native inverse map of one placement with its per-axis prefilter taps (C2). `zero` means the row has no support.
struct CanvasMap {
  bool zero = true;
  double a = 1, b = 0, c = 0, d = 1, det = 1, tx = 0, ty = 0;
  std::int64_t taps[2] = {1, 1};  // along canvas x and y
  bool clipped = false;
  double clipSign = 1;
  ClipPoly clip;
};

std::uint64_t pixelsOf(std::uint32_t width, std::uint32_t height) {
  return checkedMul(width, height);
}

std::size_t elementsOf(std::uint64_t pixels, std::uint64_t perPixel) {
  return static_cast<std::size_t>(checkedMul(pixels, perPixel));
}

void requireCanvas(std::uint32_t width, std::uint32_t height) {
  if (width == 0 || height == 0) refuse("the analysis canvas has no size");
}

void requireWellFormed(const Picture& picture, const std::string& what) {
  if (!picture.wellFormed()) refuse(what + " is not a complete picture");
}

double unitOrZero(float v) {
  return std::isfinite(v) ? std::clamp(static_cast<double>(v), 0.0, 1.0) : 0.0;
}

// formatFloats (Images.cpp:32–43) on the native grid, plus the coverage alpha.
std::vector<float> projectionPlanes(const Picture& picture) {
  const std::size_t pixels = static_cast<std::size_t>(checkedMul(picture.width, picture.height));
  std::vector<float> out(elementsOf(pixels, kProjectionChannels), 0.0f);
  for (std::size_t i = 0; i < pixels; ++i) {
    const float* px = &picture.rgba[i * 4];
    const float k = picture.alpha == Alpha::Straight ? px[3] : 1.0f;
    float* o = &out[i * kProjectionChannels];
    o[0] = px[0] * k;
    o[1] = px[1] * k;
    o[2] = px[2] * k;
    o[3] = px[3];
    o[4] = picture.alpha == Alpha::None ? 1.0f : static_cast<float>(unitOrZero(px[3]));
  }
  return out;
}

// C7 channel of a native mask picture: scalar value; else alpha (Alpha) or Rec.709 luma of the delivered RGB (Luma).
// Clamped to [0,1]; non-finite values are 0.
std::vector<float> maskValues(const Picture& picture, MaskChannel channel) {
  if (!picture.scalarMask && channel == MaskChannel::Alpha && picture.alpha == Alpha::None)
    refuse("Custom Mask: the mask has no alpha. Choose Luma.");
  const std::size_t pixels = static_cast<std::size_t>(checkedMul(picture.width, picture.height));
  std::vector<float> out(pixels, 0.0f);
  for (std::size_t i = 0; i < pixels; ++i) {
    const float* px = &picture.rgba[i * 4];
    const float v = picture.scalarMask                    ? px[0]
                    : channel == MaskChannel::Alpha       ? px[3]
                                                          : 0.2126f * px[0] + 0.7152f * px[1] + 0.0722f * px[2];
    out[i] = std::isfinite(v) ? std::clamp(v, 0.0f, 1.0f) : 0.0f;
  }
  return out;
}

// Box prefilter taps along one axis: min(64, ceil(1/s)), at least one (C2).
std::int64_t prefilterTaps(double scale) {
  return static_cast<std::int64_t>(std::clamp(std::ceil(1.0 / scale - 1e-9), 1.0, kMaxPrefilterTaps));
}

CanvasMap makeMap(const Placement& placement) {
  CanvasMap map;
  const Affine2& m = placement.m;
  const ClipPoly& clip = placement.clip;
  if (clip.n > kMaxClipVertices) refuse("the canvas clip has more than 8 vertices");
  const double det = m.a * m.d - m.b * m.c;
  const bool finite = std::isfinite(m.a) && std::isfinite(m.b) && std::isfinite(m.c) && std::isfinite(m.d) &&
                      std::isfinite(m.tx) && std::isfinite(m.ty) && std::isfinite(det);
  if (!finite) return map;
  // Axis scales: the canvas length of one native unit along x (column 0) and y (column 1).
  const double sx = std::hypot(m.a, m.c), sy = std::hypot(m.b, m.d);
  if (!(std::fabs(det) >= kMinDeterminant) || !(sx >= kMinScale) || !(sy >= kMinScale)) return map;
  if (clip.n > 0) {
    double area2 = 0;
    for (std::uint8_t i = 0; i < clip.n; ++i) {
      const std::uint8_t j = static_cast<std::uint8_t>((i + 1) % clip.n);
      if (!std::isfinite(clip.x[i]) || !std::isfinite(clip.y[i])) return map;
      area2 += clip.x[i] * clip.y[j] - clip.x[j] * clip.y[i];
    }
    // Fewer than three vertices or zero area clip everything.
    if (clip.n < 3 || area2 == 0 || !std::isfinite(area2)) return map;
    map.clipped = true;
    map.clipSign = area2 < 0 ? -1.0 : 1.0;
    map.clip = clip;
  }
  map.zero = false;
  map.a = m.a;
  map.b = m.b;
  map.c = m.c;
  map.d = m.d;
  map.det = det;
  map.tx = m.tx;
  map.ty = m.ty;
  map.taps[0] = prefilterTaps(sx);
  map.taps[1] = prefilterTaps(sy);
  return map;
}

// Convex clip membership of a canvas point: every edge keeps the point on the same side as the interior.
bool insideClip(const CanvasMap& map, double x, double y) {
  if (!map.clipped) return true;
  const int n = map.clip.n;
  for (int i = 0; i < n; ++i) {
    const int j = (i + 1) % n;
    const double cross = (map.clip.x[j] - map.clip.x[i]) * (y - map.clip.y[i]) -
                         (map.clip.y[j] - map.clip.y[i]) * (x - map.clip.x[i]);
    if (cross * map.clipSign < 0) return false;
  }
  return true;
}

// Sample position of prefilter tap j of n, relative to the canvas pixel centre.
double tapOffset(std::int64_t j, std::int64_t n) {
  return (static_cast<double>(j) + 0.5) / static_cast<double>(n) - 0.5;
}

// Bilinear read at local continuous coordinates (pixel centres at index + 0.5). Neighbours outside the picture are zero.
void accumulate(const CanvasPlane& plane, double ux, double uy, double* acc) {
  const double ix = ux - 0.5, iy = uy - 0.5;
  const std::int64_t x0 = static_cast<std::int64_t>(std::floor(ix));
  const std::int64_t y0 = static_cast<std::int64_t>(std::floor(iy));
  const double fx = ix - static_cast<double>(x0), fy = iy - static_cast<double>(y0);
  const double wx[2] = {1.0 - fx, fx}, wy[2] = {1.0 - fy, fy};
  for (int j = 0; j < 2; ++j) {
    const std::int64_t yy = y0 + j;
    if (wy[j] == 0.0 || yy < 0 || yy >= plane.height) continue;
    for (int i = 0; i < 2; ++i) {
      const std::int64_t xx = x0 + i;
      const double weight = wx[i] * wy[j];
      if (weight == 0.0 || xx < 0 || xx >= plane.width) continue;
      const float* px = plane.data + (static_cast<std::size_t>(yy) * static_cast<std::size_t>(plane.width) +
                                      static_cast<std::size_t>(xx)) * static_cast<std::size_t>(plane.channels);
      for (int k = 0; k < plane.channels; ++k) acc[k] += weight * static_cast<double>(px[k]);
    }
  }
}

// Canvas resampling shared by project and maskPlaneCanvas: for each canvas pixel, the mean over its prefilter taps of the
// interpolated plane, where a tap counts only inside the clip and the native data window. `write(index, acc)` receives the
// mean per channel. Cancel is checked every 8 canvas rows.
template <class Write>
void resampleCanvas(const CanvasPlane& plane, const Placement& placement, std::uint32_t width, std::uint32_t height,
                    const CancelFn& cancelled, Write&& write) {
  const CanvasMap map = makeMap(placement);
  const std::size_t channels = static_cast<std::size_t>(plane.channels);
  std::vector<double> acc(channels, 0.0);
  const double count = static_cast<double>(map.taps[0] * map.taps[1]);
  for (std::uint32_t y = 0; y < height; ++y) {
    if ((y & 7u) == 0) checkCancel(cancelled);  // every 8 rows: the host callback is time-throttled, never per scanline
    for (std::uint32_t x = 0; x < width; ++x) {
      std::fill(acc.begin(), acc.end(), 0.0);
      if (!map.zero) {
        for (std::int64_t jy = 0; jy < map.taps[1]; ++jy) {
          const double qy = static_cast<double>(y) + 0.5 + tapOffset(jy, map.taps[1]);
          for (std::int64_t jx = 0; jx < map.taps[0]; ++jx) {
            const double qx = static_cast<double>(x) + 0.5 + tapOffset(jx, map.taps[0]);
            if (!insideClip(map, qx, qy)) continue;
            // Canvas to native grid: p = inverse(M) * (q - t); then to picture-local coordinates.
            const double dx = qx - map.tx, dy = qy - map.ty;
            const double px = (map.d * dx - map.b * dy) / map.det;
            const double py = (map.a * dy - map.c * dx) / map.det;
            const double ux = px - static_cast<double>(plane.originX);
            const double uy = py - static_cast<double>(plane.originY);
            if (ux < 0 || uy < 0 || ux > static_cast<double>(plane.width) || uy > static_cast<double>(plane.height))
              continue;
            accumulate(plane, ux, uy, acc.data());
          }
        }
        for (double& v : acc) v /= count;
      }
      write(static_cast<std::size_t>(y) * width + x, acc.data());
    }
  }
}

}  // namespace

Placement identityPlacement() { return Placement{}; }

bool isIdentityPlacement(const Placement& placement) {
  const Affine2& m = placement.m;
  return placement.clip.n == 0 && m.a == 1.0 && m.b == 0.0 && m.c == 0.0 && m.d == 1.0 && std::isfinite(m.tx) &&
         std::isfinite(m.ty) && m.tx == std::floor(m.tx) && m.ty == std::floor(m.ty);
}

CanvasPicture project(const Picture& native, const Placement& placement, std::uint32_t width, std::uint32_t height,
                      const CancelFn& cancelled) {
  requireCanvas(width, height);
  requireWellFormed(native, "Canvas picture");
  const std::vector<float> planes = projectionPlanes(native);
  const CanvasPlane plane{planes.data(), kProjectionChannels, native.width, native.height, native.originX, native.originY};
  const std::uint64_t pixels = pixelsOf(width, height);
  CanvasPicture out;
  out.width = width;
  out.height = height;
  out.rgba.assign(elementsOf(pixels, 4), 0.0f);
  out.cov.assign(static_cast<std::size_t>(pixels), 0.0f);
  resampleCanvas(plane, placement, width, height, cancelled, [&](std::size_t index, const double* acc) {
    for (std::size_t k = 0; k < 4; ++k) out.rgba[index * 4 + k] = static_cast<float>(acc[k]);
    out.cov[index] = static_cast<float>(std::clamp(acc[4], 0.0, 1.0));
  });
  return out;
}

std::vector<std::uint8_t> canvasQ(const CanvasPicture& picture, const std::string& what) {
  requireCanvas(picture.width, picture.height);
  if (picture.width > static_cast<std::uint32_t>(std::numeric_limits<int>::max()) ||
      picture.height > static_cast<std::uint32_t>(std::numeric_limits<int>::max()))
    refuse(what + " is too large for the analysis reduction");
  if (picture.rgba.size() != elementsOf(pixelsOf(picture.width, picture.height), 4))
    refuse(what + " is not a complete canvas picture");
  std::vector<std::uint8_t> q(static_cast<std::size_t>(kProxyWidth) * kProxyHeight);
  bool nonFinite = false;
  buildAnalysisQ8(picture.rgba.data(), 4, static_cast<int>(picture.width), static_cast<int>(picture.height), false,
                  AnalysisColor::LinearRec709, q.data(), nonFinite);
  if (nonFinite) refuse(what + " has non-finite RGB");
  return q;
}

std::vector<std::uint8_t> coverageQ(const CanvasPicture& picture) {
  requireCanvas(picture.width, picture.height);
  if (picture.width > static_cast<std::uint32_t>(std::numeric_limits<int>::max()) ||
      picture.height > static_cast<std::uint32_t>(std::numeric_limits<int>::max()))
    refuse("the canvas coverage is too large for the analysis reduction");
  if (picture.cov.size() != static_cast<std::size_t>(pixelsOf(picture.width, picture.height)))
    refuse("the canvas coverage is not a complete plane");
  std::vector<std::uint8_t> q(static_cast<std::size_t>(kProxyWidth) * kProxyHeight);
  bool nonFinite = false;
  buildMaskPlane8(picture.cov.data(), static_cast<int>(picture.width), static_cast<int>(picture.height), false, q.data(),
                  nonFinite);
  if (nonFinite) refuse("the canvas coverage has non-finite values");
  return q;
}

std::vector<float> maskPlaneCanvas(const Picture& nativeMask, MaskChannel channel, const Placement& placement,
                                   std::uint32_t width, std::uint32_t height, const CancelFn& cancelled) {
  requireCanvas(width, height);
  requireWellFormed(nativeMask, "Custom Mask");
  const std::vector<float> values = maskValues(nativeMask, channel);
  const CanvasPlane plane{values.data(), 1, nativeMask.width, nativeMask.height, nativeMask.originX, nativeMask.originY};
  std::vector<float> out(static_cast<std::size_t>(pixelsOf(width, height)), 0.0f);
  resampleCanvas(plane, placement, width, height, cancelled, [&](std::size_t index, const double* acc) {
    out[index] = static_cast<float>(std::clamp(acc[0], 0.0, 1.0));
  });
  return out;
}

void supportProduct(const float* coverageTarget, const float* coverageSource, std::size_t count, float* out) {
  for (std::size_t i = 0; i < count; ++i) out[i] = coverageTarget[i] * coverageSource[i];
}

bool initialSupportPlane(const float* coverageTarget, const float* coverageSourceNominal, std::size_t count,
                         std::vector<std::uint8_t>& out) {
  out.clear();
  std::vector<std::uint8_t> plane(count);
  bool full = true;
  for (std::size_t i = 0; i < count; ++i) {
    const float product = coverageTarget[i] * coverageSourceNominal[i];
    const double v = std::isfinite(product) ? std::clamp(static_cast<double>(product), 0.0, 1.0) : 0.0;
    plane[i] = static_cast<std::uint8_t>(std::round(v * 255.0));
    if (plane[i] != 255) full = false;
  }
  if (full) return false;
  out = std::move(plane);
  return true;
}

}  // namespace shiftloom::ma::perf
