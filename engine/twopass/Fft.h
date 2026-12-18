// Fft.h: the three window correlations of OcScorer (r10gpu.py:45-47) from shared Fourier transforms. Implementation in Fft.cpp.
// One cv::matchTemplate per correlation transforms both of its pictures every time. Here the six pictures of a window are
// transformed once, the two parts of dot are added in the frequency domain and two inverse transforms give dot and na.
#pragma once

#include <memory>

#include <opencv2/core.hpp>

namespace shiftloom::ma::twopass {

// Correlates the pictures of one window size, for one thread. Plans and buffers are made once by the constructor. Eight rows or
// columns are transformed side by side in one AVX register.
class TileCorrelator {
 public:
  // window: side w of the template pictures. searchRadius: N, so the outputs have side 2N+1.
  TileCorrelator(int window, int searchRadius);
  ~TileCorrelator();
  TileCorrelator(const TileCorrelator&) = delete;
  TileCorrelator& operator=(const TileCorrelator&) = delete;

  // All CV_32F. ax, ay, ea: (w + 2N) square. tx, ty, m: w square. dot, na: (2N+1) square, already created.
  // Same meaning as cv::TM_CCORR (the template is not flipped, there is no normalisation):
  //   dot(y, x) = sum_{j,i} tx(j,i) * ax(y+j, x+i) + ty(j,i) * ay(y+j, x+i)
  //   na(y, x)  = sum_{j,i} m(j,i)  * ea(y+j, x+i)
  // Refused: any other type or size.
  void run(const cv::Mat& ax, const cv::Mat& ay, const cv::Mat& ea, const cv::Mat& tx, const cv::Mat& ty, const cv::Mat& m,
           cv::Mat& dot, cv::Mat& na);

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace shiftloom::ma::twopass
