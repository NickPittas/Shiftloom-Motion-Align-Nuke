#include "engine/Proxy.h"

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <climits>
#include <cstring>
#include <vector>
#include <cmath>
#include <stdexcept>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

namespace shiftloom::ma {

namespace {
std::atomic<bool> g_fastPolicyActive{false};
}

bool fastPolicyActive() { return g_fastPolicyActive.load(std::memory_order_acquire); }
void markFastPolicyActive() { g_fastPolicyActive.store(true, std::memory_order_release); }
void applyLegacyThreadPolicy() {
  if (!fastPolicyActive()) cv::setNumThreads(1);
}
void initializeProxyBackend() { applyLegacyThreadPolicy(); }

float lumaYf(float r, float g, float b) {
  const float rw = 0.2126f * r;
  const float gw = 0.7152f * g;
  const float bw = 0.0722f * b;
  float sum = rw + gw;
  sum = sum + bw;
  return sum * 255.0f;
}

std::uint8_t quantizeYf(float yf) {
  float c = yf;
  if (c < 0.0f) c = 0.0f;
  if (c > 255.0f) c = 255.0f;
  return cv::saturate_cast<uchar>(cvRound(c));
}

void buildProxy(const float* rgba, int width, int height, int outWidth, int outHeight, ProxyPlanes& out) {
  if (rgba == nullptr || width <= 0 || height <= 0 || outWidth <= 0 || outHeight <= 0) throw std::runtime_error("proxy: invalid source frame");
  const std::size_t cells = static_cast<std::size_t>(outWidth) * static_cast<std::size_t>(outHeight);
  out.rgba.assign(cells * 4, 0.0f);
  out.yf.assign(cells, 0.0f);
  out.y8.assign(cells, 0);
  out.nonFinite = false;

  cv::Mat src(height, width, CV_32FC4, const_cast<float*>(rgba));
  cv::Mat dst(outHeight, outWidth, CV_32FC4, out.rgba.data());
  cv::resize(src, dst, dst.size(), 0.0, 0.0, cv::INTER_AREA);

  for (std::size_t i = 0; i < cells; ++i) {
    const float r = out.rgba[4 * i], g = out.rgba[4 * i + 1], b = out.rgba[4 * i + 2];
    const float y = lumaYf(r, g, b);
    out.yf[i] = y;
    if (!(std::isfinite(r) && std::isfinite(g) && std::isfinite(b) && std::isfinite(y))) {
      out.nonFinite = true;
      out.y8[i] = 0;
    } else {
      out.y8[i] = quantizeYf(y);
    }
  }
}


namespace {

// Regime selection follows inter-area-arithmetic.md r2 / K1 operation for operation (double expressions, no divisibility tests).
struct StreamPlan {
  enum Kind { Copy, AreaFast2x2, AreaFast, Area, Linear } kind = Copy;
  int kx = 0, ky = 0;
  double invX = 1.0, invY = 1.0, scaleX = 1.0, scaleY = 1.0;
  std::size_t stateFloats = 0;
};

StreamPlan planStream(int w, int h) {
  if (w <= 0 || h <= 0) throw std::runtime_error("proxy: invalid streamed source dimensions");
  StreamPlan p;
  if (w == kFineWidth && h == kFineHeight) {
    p.kind = StreamPlan::Copy;
    return p;
  }
  p.invX = static_cast<double>(kFineWidth) / static_cast<double>(w);
  p.invY = static_cast<double>(kFineHeight) / static_cast<double>(h);
  p.scaleX = 1. / p.invX;
  p.scaleY = 1. / p.invY;
  if (p.scaleX >= 1 && p.scaleY >= 1) {
    const int ix = cv::saturate_cast<int>(p.scaleX), iy = cv::saturate_cast<int>(p.scaleY);
    if (std::abs(p.scaleX - ix) < DBL_EPSILON && std::abs(p.scaleY - iy) < DBL_EPSILON) {
      if (ix < 1 || iy < 1 || static_cast<std::int64_t>(ix) * kFineWidth != w || static_cast<std::int64_t>(iy) * kFineHeight != h ||
          static_cast<std::int64_t>(ix) * iy > INT_MAX)
        throw std::runtime_error("proxy: integer-area edge path is unreachable for the fine grid (w must be 960*kx, h 540*ky)");
      p.kx = ix;
      p.ky = iy;
      p.kind = (ix == 2 && iy == 2) ? StreamPlan::AreaFast2x2 : StreamPlan::AreaFast;
      p.stateFloats = (p.kind == StreamPlan::AreaFast2x2) ? kStreamedRowFloats : 2 * kStreamedRowFloats;
    } else {
      p.kind = StreamPlan::Area;
      p.stateFloats = 2 * kStreamedRowFloats;
    }
  } else {
    p.kind = StreamPlan::Linear;
    p.stateFloats = 2 * kStreamedRowFloats;
  }
  return p;
}

// computeResizeAreaTab for one destination index (global dx/scale), taps in ascending table order. cn only affects offsets, not values.
template <class F>
void areaTaps(int dx, double scale, int ssize, F&& tap) {
  const double fsx1 = dx * scale;
  const double fsx2 = fsx1 + scale;
  const double cellWidth = std::min(scale, ssize - fsx1);
  int sx1 = cvCeil(fsx1), sx2 = cvFloor(fsx2);
  sx2 = std::min(sx2, ssize - 1);
  sx1 = std::min(sx1, sx2);
  if (sx1 - fsx1 > 1e-3) tap(sx1 - 1, static_cast<float>((sx1 - fsx1) / cellWidth));
  for (int sx = sx1; sx < sx2; ++sx) tap(sx, static_cast<float>(1.0 / cellWidth));
  if (fsx2 - sx2 > 1e-3) tap(sx2, static_cast<float>(std::min(std::min(fsx2 - sx2, 1.), cellWidth) / cellWidth));
}

// One source row exposed through borrowed, globally addressed segments inside caller scratch.
struct RowWindow {
  const RowReader* rd = nullptr;
  float* store = nullptr;
  int w = 0;
  std::size_t cap = 1;
  int y = 0, x0 = 0, n = 0;
  const float* base = nullptr;
  void setRow(int row) {
    y = row;
    n = 0;
    base = nullptr;
  }
  // Valid until the next at()/setRow(); callers copy what they need before the next call.
  const float* at(int x) {
    if (x < 0 || x >= w) throw std::runtime_error("proxy: streamed source column out of range");
    if (n == 0 || x < x0 || x - x0 >= n) {
      x0 = x;
      n = static_cast<int>(std::min<std::size_t>(cap, static_cast<std::size_t>(w - x)));
      base = rd->read(y, x0, n, store);
      if (base == nullptr) throw std::runtime_error("proxy: row reader returned no data");
    }
    return base + static_cast<std::size_t>(x - x0) * 4;
  }
};

inline void emitCell(float r, float g, float b, float& out, bool& nonFinite) {
  const float y = lumaYf(r, g, b);
  if (!(std::isfinite(r) && std::isfinite(g) && std::isfinite(b) && std::isfinite(y))) {
    nonFinite = true;
    out = 0.0f;
  } else {
    out = static_cast<float>(quantizeYf(y));
  }
}

inline int clipRow(int x, int a, int b) { return x >= a ? (x < b ? x : b - 1) : a; }

}  // namespace

std::size_t fineY8StreamedMinScratchFloats(int w, int h) {
  const StreamPlan p = planStream(w, h);
  return p.stateFloats + 4 * kStreamedSegmentMinPixels;
}

void convertToFineY8Streamed(const RowReader& src, int w, int h, float* lumaOut, float* scratch, std::size_t scratchFloats,
                             bool& nonFinite) {
  if (lumaOut == nullptr || scratch == nullptr) throw std::runtime_error("proxy: invalid streamed conversion buffers");
  const StreamPlan p = planStream(w, h);
  const std::size_t need = p.stateFloats + 4 * kStreamedSegmentMinPixels;
  if (scratchFloats < need) throw std::runtime_error("proxy: streamed conversion scratch is below the regime minimum");
  const std::size_t usable = std::min(scratchFloats, kStreamedScratchCapFloats);
  nonFinite = false;

  float* const st = scratch;
  RowWindow win;
  win.rd = &src;
  win.store = scratch + p.stateFloats;
  win.w = w;
  win.cap = std::min<std::size_t>((usable - p.stateFloats) / 4, static_cast<std::size_t>(w));
  float* out = lumaOut;
  const int D = kFineWidth, DH = kFineHeight;

  switch (p.kind) {
    case StreamPlan::Copy: {  // same-size: cv::resize copies R,G,B exactly
      for (int dy = 0; dy < DH; ++dy) {
        win.setRow(dy);
        for (int dx = 0; dx < D; ++dx) {
          const float* q = win.at(dx);
          emitCell(q[0], q[1], q[2], out[static_cast<std::size_t>(dy) * D + dx], nonFinite);
        }
      }
      break;
    }
    case StreamPlan::AreaFast2x2: {  // ((A+B)+(A'+B'))*0.25f per channel
      float* s0 = st;
      for (int dy = 0; dy < DH; ++dy) {
        win.setRow(2 * dy);
        for (int dx = 0; dx < D; ++dx) {
          const float* a = win.at(2 * dx);
          const float a0 = a[0], a1 = a[1], a2 = a[2];
          const float* b = win.at(2 * dx + 1);
          s0[3 * dx] = a0 + b[0];
          s0[3 * dx + 1] = a1 + b[1];
          s0[3 * dx + 2] = a2 + b[2];
        }
        win.setRow(2 * dy + 1);
        for (int dx = 0; dx < D; ++dx) {
          const float* a = win.at(2 * dx);
          const float a0 = a[0], a1 = a[1], a2 = a[2];
          const float* b = win.at(2 * dx + 1);
          const float r = (s0[3 * dx] + (a0 + b[0])) * 0.25f;
          const float g = (s0[3 * dx + 1] + (a1 + b[1])) * 0.25f;
          const float bl = (s0[3 * dx + 2] + (a2 + b[2])) * 0.25f;
          emitCell(r, g, bl, out[static_cast<std::size_t>(dy) * D + dx], nonFinite);
        }
      }
      break;
    }
    case StreamPlan::AreaFast: {  // scalar row-major taps, four-tap groups positional over the flat cell stream
      float* sum = st;
      float* g = st + kStreamedRowFloats;
      const int kx = p.kx, ky = p.ky;
      const int area = kx * ky;
      const int nfull = area & ~3;
      const float invArea = 1.f / static_cast<float>(area);
      for (int dy = 0; dy < DH; ++dy) {
        for (std::size_t i = 0; i < kStreamedRowFloats; ++i) sum[i] = 0.f;
        for (int sy = 0; sy < ky; ++sy) {
          win.setRow(dy * ky + sy);
          const int k0 = sy * kx;
          int cx = 0, sxin = 0;
          for (int x = 0; x < w; ++x) {
            const float* q = win.at(x);
            const int k = k0 + sxin;
            float* sp = sum + 3 * cx;
            float* gp = g + 3 * cx;
            if (k < nfull) {
              const int pos = k & 3;
              for (int c = 0; c < 3; ++c) {
                const float t = q[c];
                gp[c] = (pos == 0) ? t : gp[c] + t;
                if (pos == 3) sp[c] = sp[c] + gp[c];
              }
            } else {
              for (int c = 0; c < 3; ++c) sp[c] = sp[c] + q[c];
            }
            if (++sxin == kx) {
              sxin = 0;
              ++cx;
            }
          }
        }
        for (int dx = 0; dx < D; ++dx)
          emitCell(sum[3 * dx] * invArea, sum[3 * dx + 1] * invArea, sum[3 * dx + 2] * invArea, out[static_cast<std::size_t>(dy) * D + dx],
                   nonFinite);
      }
      break;
    }
    case StreamPlan::Area: {  // tabulated area, taps on the fly from global (dx|dy, w, h)
      float* buf = st;
      float* sum = st + kStreamedRowFloats;
      for (std::size_t i = 0; i < kStreamedRowFloats; ++i) sum[i] = 0.f;
      for (int dy = 0; dy < DH; ++dy) {
        bool first = true;
        areaTaps(dy, p.scaleY, h, [&](int sy, float beta) {
          win.setRow(sy);
          for (int dx = 0; dx < D; ++dx) {
            float* bp = buf + 3 * dx;
            bp[0] = bp[1] = bp[2] = 0.f;
            areaTaps(dx, p.scaleX, w, [&](int sx, float alpha) {
              const float* q = win.at(sx);
              bp[0] = bp[0] + q[0] * alpha;
              bp[1] = bp[1] + q[1] * alpha;
              bp[2] = bp[2] + q[2] * alpha;
            });
          }
          if (first && dy != 0) {
            for (std::size_t i = 0; i < kStreamedRowFloats; ++i) sum[i] = beta * buf[i];
          } else {  // row 0 accumulates from +0 for every entry (single-range behaviour)
            for (std::size_t i = 0; i < kStreamedRowFloats; ++i) sum[i] = sum[i] + beta * buf[i];
          }
          first = false;
        });
        for (int dx = 0; dx < D; ++dx)
          emitCell(sum[3 * dx], sum[3 * dx + 1], sum[3 * dx + 2], out[static_cast<std::size_t>(dy) * D + dx], nonFinite);
      }
      break;
    }
    case StreamPlan::Linear: {  // emulated bilinear with area-mode coefficients
      float* h0 = st;
      float* h1 = st + kStreamedRowFloats;
      auto hrow = [&](int row, float* dst) {
        win.setRow(row);
        for (int dx = 0; dx < D; ++dx) {
          int sx = cvFloor(dx * p.scaleX);
          float fx = static_cast<float>((dx + 1) - (sx + 1) * p.invX);
          fx = fx <= 0 ? 0.f : fx - cvFloor(fx);
          float* d = dst + 3 * dx;
          if (sx + 1 >= w) {  // from xmax on: exact S[w-1]*1
            const float* q = win.at(w - 1);
            d[0] = q[0] * 1.0f;
            d[1] = q[1] * 1.0f;
            d[2] = q[2] * 1.0f;
          } else {
            const float a0 = 1.f - fx, a1 = fx;
            const float* q0 = win.at(sx);
            const float l0 = q0[0], l1 = q0[1], l2 = q0[2];
            const float* q1 = win.at(sx + 1);
            d[0] = l0 * a0 + q1[0] * a1;
            d[1] = l1 * a0 + q1[1] * a1;
            d[2] = l2 * a0 + q1[2] * a1;
          }
        }
      };
      for (int dy = 0; dy < DH; ++dy) {
        const int sy = cvFloor(dy * p.scaleY);
        float fy = static_cast<float>((dy + 1) - (sy + 1) * p.invY);
        fy = fy <= 0 ? 0.f : fy - cvFloor(fy);
        const float b0 = 1.f - fy, b1 = fy;
        hrow(clipRow(sy, 0, h), h0);
        hrow(clipRow(sy + 1, 0, h), h1);
        for (int dx = 0; dx < D; ++dx) {
          const float* a = h0 + 3 * dx;
          const float* b = h1 + 3 * dx;
          emitCell(a[0] * b0 + b[0] * b1, a[1] * b0 + b[1] * b1, a[2] * b0 + b[2] * b1, out[static_cast<std::size_t>(dy) * D + dx], nonFinite);
        }
      }
      break;
    }
  }
}

}  // namespace shiftloom::ma

namespace shiftloom::ma {

const char* analysisColorName(AnalysisColor c) {
  switch (c) {
    case AnalysisColor::LinearRec709: return "linear-rec709";
    case AnalysisColor::BT709Encoded: return "bt709-encoded";
    case AnalysisColor::SRGBEncodedRec709: return "srgb-encoded-rec709";
  }
  return "unknown";
}

namespace {
// BT.709 OETF (ITU-R BT.709): V = 4.5 L (L < 0.018), 1.099 L^0.45 - 0.099 otherwise. Negative L stays on the linear segment.
inline float bt709Oetf(float l) { return l < 0.018f ? 4.5f * l : 1.099f * std::pow(l, 0.45f) - 0.099f; }
// IEC 61966-2-1 sRGB EOTF.
inline float srgbEotf(float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); }
}  // namespace

void buildAnalysisQ8(const float* pixels, int channels, int width, int height, bool rowsBottomUp, AnalysisColor color,
                     std::uint8_t* q8, bool& nonFinite) {
  if (pixels == nullptr || q8 == nullptr || (channels != 3 && channels != 4) || width <= 0 || height <= 0)
    throw std::runtime_error("analysis proxy: invalid input");
  nonFinite = false;
  // Local, bounded memo of the exact composed scalar transfer (direct-mapped by the full 32-bit float pattern, so +0/-0 and
  // every distinct value are distinct keys; a hit returns the identical float the scalar functions produce). Per call only.
  constexpr std::size_t kMemo = 1u << 16;
  std::vector<std::uint32_t> memoKey(kMemo);
  std::vector<float> memoVal(kMemo);
  std::vector<std::uint8_t> memoSet(kMemo, 0);
  auto tf = [&](float v) {
    std::uint32_t bits;
    std::memcpy(&bits, &v, sizeof bits);
    const std::size_t slot = static_cast<std::size_t>((bits * 2654435761u) >> 16);
    if (memoSet[slot] && memoKey[slot] == bits) return memoVal[slot];
    const float out = color == AnalysisColor::SRGBEncodedRec709 ? bt709Oetf(srgbEotf(v)) : bt709Oetf(v);
    memoKey[slot] = bits;
    memoVal[slot] = out;
    memoSet[slot] = 1;
    return out;
  };
  cv::Mat luma(height, width, CV_32FC1);
  for (int y = 0; y < height; ++y) {
    const int sy = rowsBottomUp ? height - 1 - y : y;  // output row order is top-down
    const float* row = pixels + static_cast<std::size_t>(sy) * static_cast<std::size_t>(width) * static_cast<std::size_t>(channels);
    float* dst = luma.ptr<float>(y);
    for (int x = 0; x < width; ++x) {
      float r = row[static_cast<std::size_t>(x) * channels], g = row[static_cast<std::size_t>(x) * channels + 1],
            b = row[static_cast<std::size_t>(x) * channels + 2];
      if (!std::isfinite(r) || !std::isfinite(g) || !std::isfinite(b)) {
        nonFinite = true;
        dst[x] = 0.0f;
        continue;
      }
      if (color != AnalysisColor::BT709Encoded) { r = tf(r); g = tf(g); b = tf(b); }
      dst[x] = lumaYf(r, g, b);  // full-range luma, 0..255 scale
    }
  }
  cv::Mat small;
  if (width == kProxyWidth && height == kProxyHeight) small = luma;
  else cv::resize(luma, small, cv::Size(kProxyWidth, kProxyHeight), 0, 0, cv::INTER_AREA);
  for (int y = 0; y < kProxyHeight; ++y) {
    const float* s = small.ptr<float>(y);
    std::uint8_t* d = q8 + static_cast<std::size_t>(y) * kProxyWidth;
    for (int x = 0; x < kProxyWidth; ++x) {
      if (!std::isfinite(s[x])) { nonFinite = true; d[x] = 0; continue; }
      d[x] = quantizeYf(s[x]);
    }
  }
}

void buildMaskPlane8(const float* alpha, int width, int height, bool rowsBottomUp, std::uint8_t* out, bool& nonFinite) {
  if (alpha == nullptr || out == nullptr || width <= 0 || height <= 0) throw std::runtime_error("mask plane: invalid input");
  nonFinite = false;
  cv::Mat a(height, width, CV_32FC1);
  for (int y = 0; y < height; ++y) {
    const int sy = rowsBottomUp ? height - 1 - y : y;  // output row order is top-down
    const float* row = alpha + static_cast<std::size_t>(sy) * static_cast<std::size_t>(width);
    float* dst = a.ptr<float>(y);
    for (int x = 0; x < width; ++x) {
      float v = row[x];
      if (!std::isfinite(v)) { nonFinite = true; v = 0.0f; }
      dst[x] = v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
    }
  }
  cv::Mat small;
  if (width == kProxyWidth && height == kProxyHeight) small = a;
  else cv::resize(a, small, cv::Size(kProxyWidth, kProxyHeight), 0, 0, cv::INTER_AREA);
  for (int y = 0; y < kProxyHeight; ++y) {
    const float* s = small.ptr<float>(y);
    std::uint8_t* d = out + static_cast<std::size_t>(y) * kProxyWidth;
    for (int x = 0; x < kProxyWidth; ++x) d[x] = quantizeYf(s[x] * 255.0f);
  }
}

}  // namespace shiftloom::ma
