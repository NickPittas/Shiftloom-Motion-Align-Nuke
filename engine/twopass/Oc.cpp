// Oc.cpp: window correlation of the MA2 two-pass method on the processor (plan r4 D2, Appendix D9). Interface in Oc.h.
// Script lines name r10gpu.py. Tensor arithmetic there is float32 and is float32 here; the Python numbers are in Limits.h.
#include "engine/twopass/Oc.h"

#include <algorithm>
#include <cmath>

#include <opencv2/imgproc.hpp>

#include "engine/perf/Common.h"
#include "engine/twopass/Limits.h"

namespace shiftloom::ma::twopass {
namespace {

namespace lim = limits;

// Border of the blur and the Sobel: reflected without repeating the edge pixel, the pad mode 'reflect' of r10gpu.py:20-21.
// BORDER_ISOLATED: a pixel outside the cut-out square is never read.
constexpr int kBorder = cv::BORDER_REFLECT_101 | cv::BORDER_ISOLATED;

// r10gpu.py:51-52: sub-pixel offset of the peak cc from its neighbours a (before) and b (after).
float parabola(float a, float b, float cc) {
  const float d = (a - 2.0f * cc) + b;
  if (std::fabs(d) < static_cast<float>(lim::kOcParabolaGuard)) return 0.0f;
  const float clamp = static_cast<float>(lim::kOcParabolaClamp);
  const float offset = static_cast<float>(lim::kOcParabolaFactor) * (a - b) / d;
  return std::min(std::max(offset, -clamp), clamp);
}

}  // namespace

OcScorer::OcScorer(int window, int searchRadius, double sigma)
    : window_(window), searchRadius_(searchRadius), sigma_(sigma) {
  if (window < 1 || searchRadius < 0) {
    perf::refuse("OcScorer: the window needs at least 1 pixel and the search radius at least 0.");
  }
  // r10gpu.py:32: sides of the two cut-out squares. r10gpu.py:42: the fields have PAD dropped on every side.
  const int fromSide = window + 2 * lim::kOcPad;
  const int toSide = fromSide + 2 * searchRadius;
  const int wide = window + 2 * searchRadius;
  const int side = 2 * searchRadius + 1;
  fromCut_.create(fromSide, fromSide, CV_32F);
  fromBlur_.create(fromSide, fromSide, CV_32F);
  fromGx_.create(fromSide, fromSide, CV_32F);
  fromGy_.create(fromSide, fromSide, CV_32F);
  tx_.create(window, window, CV_32F);
  ty_.create(window, window, CV_32F);
  e_.create(window, window, CV_32F);
  toCut_.create(toSide, toSide, CV_32F);
  toBlur_.create(toSide, toSide, CV_32F);
  toGx_.create(toSide, toSide, CV_32F);
  toGy_.create(toSide, toSide, CV_32F);
  ax_.create(wide, wide, CV_32F);
  ay_.create(wide, wide, CV_32F);
  ea_.create(wide, wide, CV_32F);
  mask_.create(window, window, CV_32F);
  maskMax_.create(window, window, CV_32F);
  // r10gpu.py:44: the square kernel of the maximum.
  maskKernel_ = cv::getStructuringElement(cv::MORPH_RECT, cv::Size(lim::kOcMaskPool, lim::kOcMaskPool));
  c_.create(side, side, CV_32F);
  dotY_.create(side, side, CV_32F);
  na_.create(side, side, CV_32F);
}

OcResult OcScorer::score(const cv::Mat& from, const cv::Mat& to, int cx, int cy) {
  OcResult r;
  if (from.empty() || from.type() != CV_8UC1 || to.type() != CV_8UC1 || from.size() != to.size()) {
    perf::refuse("OcScorer: pictures must be 8-bit grey (CV_8UC1) of the same size.");
  }

  // r10gpu.py:32-34: half sides of the two squares. Both must lie completely inside the picture, else NaN.
  const int hT = window_ / 2 + lim::kOcPad;
  const int hA = window_ / 2 + searchRadius_ + lim::kOcPad;
  const int sT = 2 * hT + 1, sA = 2 * hA + 1;
  const int width = from.cols, height = from.rows;
  const bool inside = cx - hT >= 0 && cy - hT >= 0 && cx - hT + sT <= width && cy - hT + sT <= height &&
                      cx - hA >= 0 && cy - hA >= 0 && cx - hA + sA <= width && cy - hA + sA <= height;
  if (!inside) return r;

  // r10gpu.py:39, :41-43: the square of `from` cut out as float32 into its own Mat, its field, e and nt.
  from(cv::Rect(cx - hT, cy - hT, sT, sT)).convertTo(fromCut_, CV_32F);
  field(fromCut_, fromBlur_, fromGx_, fromGy_, tx_, ty_, e_);
  const float nt = static_cast<float>(cv::sum(e_)[0]);
  // r10gpu.py:43, :59: too little texture gives NaN. Tested before `to` is read; the result is the same.
  if (nt / static_cast<float>(window_ * window_) < lim::kOcNrgGate) return r;

  // r10gpu.py:44: the mask of strong gradient as 0/1, then its 5x5 maximum (outside the window counts as nothing).
  for (int y = 0; y < window_; ++y) {
    const float* e = e_.ptr<float>(y);
    float* mask = mask_.ptr<float>(y);
    for (int x = 0; x < window_; ++x) mask[x] = e[x] > lim::kOcMaskThreshold ? 1.0f : 0.0f;
  }
  cv::dilate(mask_, maskMax_, maskKernel_);

  // r10gpu.py:40-41: the square of `to` cut out as float32 into its own Mat, and its field.
  to(cv::Rect(cx - hA, cy - hA, sA, sA)).convertTo(toCut_, CV_32F);
  field(toCut_, toBlur_, toGx_, toGy_, ax_, ay_, ea_);

  // r10gpu.py:45-47: the three correlations, (2N+1) x (2N+1) each. dot is the sum of the first two (line 46), na the
  // energy of `to` under the mask (line 47).
  cv::matchTemplate(ax_, tx_, c_, cv::TM_CCORR);
  cv::matchTemplate(ay_, ty_, dotY_, cv::TM_CCORR);
  cv::matchTemplate(ea_, maskMax_, na_, cv::TM_CCORR);

  // r10gpu.py:48: C = dot / sqrt(nt * (na + 0.05 nt)), limited to -1..1; the maximum only removes rounding noise below
  // zero. C replaces the x part of dot.
  const int side = 2 * searchRadius_ + 1;
  const float regularised = lim::kOcRegulariser * nt;
  for (int y = 0; y < side; ++y) {
    const float* dotY = dotY_.ptr<float>(y);
    const float* na = na_.ptr<float>(y);
    float* c = c_.ptr<float>(y);
    for (int x = 0; x < side; ++x) {
      const float value = (c[x] + dotY[x]) / std::sqrt(nt * (std::max(na[x], 0.0f) + regularised));
      c[x] = std::min(std::max(value, -1.0f), 1.0f);
    }
  }

  // r10gpu.py:49-50: the largest C, the first one in row order on equal values. The peak is on the edge when it lies on
  // the first or last row or column.
  const int last = 2 * searchRadius_;
  int ix = 0, iy = 0;
  r.c = c_.at<float>(0, 0);
  for (int y = 0; y < side; ++y) {
    const float* c = c_.ptr<float>(y);
    for (int x = 0; x < side; ++x) {
      if (c[x] > r.c) {
        r.c = c[x];
        ix = x;
        iy = y;
      }
    }
  }
  r.edge = ix == 0 || ix == last || iy == 0 || iy == last;

  // r10gpu.py:51-55: the parabola through the peak and its two neighbours; 0 where the peak is on the border.
  const float sx = ix > 0 && ix < last ? parabola(c_.at<float>(iy, ix - 1), c_.at<float>(iy, ix + 1), r.c) : 0.0f;
  const float sy = iy > 0 && iy < last ? parabola(c_.at<float>(iy - 1, ix), c_.at<float>(iy + 1, ix), r.c) : 0.0f;
  r.rx = static_cast<float>(ix - searchRadius_) + sx;
  r.ry = static_cast<float>(iy - searchRadius_) + sy;
  r.ok = true;
  return r;
}

// r10gpu.py:17-23 and :42: the field of one cut-out square. cut: the square as float32, a Mat of this object that is never
// part of a bigger one. blur, gx, gy: work of the same size. ux, uy: the field with PAD dropped on every side.
// en = ux^2 + uy^2 (r10gpu.py:43 for `from`, r10gpu.py:47 for `to`).
void OcScorer::field(const cv::Mat& cut, cv::Mat& blur, cv::Mat& gx, cv::Mat& gy, cv::Mat& ux, cv::Mat& uy,
                     cv::Mat& en) const {
  const int k = lim::ocKernelSize(sigma_);
  // r10gpu.py:20: Gaussian blur of the cut-out square alone, separable.
  cv::GaussianBlur(cut, blur, cv::Size(k, k), sigma_, sigma_, kBorder);
  // r10gpu.py:21: Sobel 3x3 divided by kOcSobelScale, x and y. Both gradients have the other sign than in the script
  // (convolution there, correlation here); squares and their product do not change.
  const double scale = 1.0 / lim::kOcSobelScale;
  cv::Sobel(blur, gx, CV_32F, 1, 0, lim::kSobelKsize, scale, 0, kBorder);
  cv::Sobel(blur, gy, CV_32F, 0, 1, lim::kSobelKsize, scale, 0, kBorder);

  // r10gpu.py:22-23, with :42 (the PAD pixels are not read).
  const float guard = static_cast<float>(lim::kOcInverseGuard);
  const int pad = lim::kOcPad;
  for (int y = 0; y < ux.rows; ++y) {
    const float* pgx = gx.ptr<float>(y + pad) + pad;
    const float* pgy = gy.ptr<float>(y + pad) + pad;
    float* pux = ux.ptr<float>(y);
    float* puy = uy.ptr<float>(y);
    float* pen = en.ptr<float>(y);
    for (int x = 0; x < ux.cols; ++x) {
      const float gxx = pgx[x], gyy = pgy[x];
      const float gxx2 = gxx * gxx, gyy2 = gyy * gyy;
      const float m2 = gxx2 + gyy2;
      const float m = std::sqrt(m2);
      const float weight = m / (m + lim::kOcEps);
      const float inv = weight / std::max(m2, guard);
      const float a = (gxx2 - gyy2) * inv;
      const float b = 2.0f * gxx * gyy * inv;
      pux[x] = a;
      puy[x] = b;
      pen[x] = a * a + b * b;
    }
  }
}

}  // namespace shiftloom::ma::twopass
