// Oc.h: window correlation of the MA2 two-pass method on the processor (plan r4 D2, Appendix D9): r10gpu.score() for one
// window, the correlations done by shared Fourier transforms (Fft.h). Each function names its script line in Oc.cpp.
#pragma once

#include <opencv2/core.hpp>

#include "engine/twopass/Fft.h"

namespace shiftloom::ma::twopass {

// Result of OcScorer::score: the columns c, rx, ry and edge of the script. ok = false replaces its NaN: a square does not
// lie completely inside its picture (r10gpu.py:34), or the window has too little texture (r10gpu.py:43, :59).
struct OcResult {
  bool ok = false;
  float c = 0;        // C at the peak (r10gpu.py:49)
  float rx = 0;       // movement of the window in pixels, x and y (r10gpu.py:55)
  float ry = 0;
  bool edge = false;  // the peak lies on the first or last row or column of the search (r10gpu.py:50)
};

// Scores windows of one size, for one thread. The working pictures are kept between calls, so a call allocates nothing
// outside OpenCV's and the transform library's own functions.
class OcScorer {
 public:
  // w, N and sig of r10gpu.score(): window side, search radius, Gaussian sigma.
  OcScorer(int window, int searchRadius, double sigma);
  OcScorer(const OcScorer&) = delete;
  OcScorer& operator=(const OcScorer&) = delete;

  // How far the window of `from` centred at (cx, cy) has moved in `to` (r10gpu.py:28-29). Both CV_8UC1 of the same size.
  // Refused: a window smaller than 1 pixel, a negative search radius, pictures of another type or size.
  OcResult score(const cv::Mat& from, const cv::Mat& to, int cx, int cy);

 private:
  // r10gpu.py:17-23 and :42 for one cut-out square (Oc.cpp).
  void field(const cv::Mat& cut, cv::Mat& blur, cv::Mat& gx, cv::Mat& gy, cv::Mat& ux, cv::Mat& uy, cv::Mat& en) const;

  const int window_;
  const int searchRadius_;
  const double sigma_;

  // Working pictures, created by the constructor and never part of a bigger Mat. The `from` square (side w + 2*PAD) with
  // its blur and Sobel, then the field tx, ty with e = tx^2 + ty^2 (w x w).
  cv::Mat fromCut_, fromBlur_, fromGx_, fromGy_, tx_, ty_, e_;
  // The `to` square (side w + 2N + 2*PAD) with its blur and Sobel, then the field ax, ay with ea = ax^2 + ay^2.
  cv::Mat toCut_, toBlur_, toGx_, toGy_, ax_, ay_, ea_;
  // The mask before and after its 5x5 maximum (w x w), and the kernel of the maximum.
  cv::Mat mask_, maskMax_, maskKernel_;
  // The correlations ((2N+1) x (2N+1)): dot (which becomes C once C is formed) and na.
  cv::Mat c_, na_;
  // Computes dot and na from the six pictures above.
  TileCorrelator correlator_;
};

}  // namespace shiftloom::ma::twopass
