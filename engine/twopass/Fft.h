// Fft.h: the three window correlations of OcScorer (r10gpu.py:45-47) from shared Fourier transforms. Implementation in Fft.cpp.
// One cv::matchTemplate per correlation transforms both of its pictures every time. Here the six pictures of a window are
// transformed once, the two parts of dot are added in the frequency domain and two inverse transforms give dot and na.
#pragma once

#include <complex>
#include <cstddef>
#include <vector>

#include <opencv2/core.hpp>

namespace shiftloom::ma::twopass {

// Correlates the pictures of one window size, for one thread. All buffers are made by the constructor; run() allocates
// nothing in this code (the transform library keeps its own plans).
class TileCorrelator {
 public:
  // window: side w of the template pictures. searchRadius: N, so the outputs have side 2N+1.
  TileCorrelator(int window, int searchRadius);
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
  using Complex = std::complex<float>;

  // Real-to-complex transform of `picture` zero-padded to length x length, into `spectrum` (length x (length/2+1)).
  void forward(const cv::Mat& picture, std::vector<Complex>& spectrum);
  // Inverse of a spectrum, scaled; the first `outSide` rows and columns of the result go to `out`.
  void inverse(std::vector<Complex>& spectrum, cv::Mat& out);

  const int window_;
  const int wide_;     // w + 2N, side of the pictures a*
  const int side_;     // 2N + 1, side of the outputs
  int length_ = 0;     // transform length L: the next size >= w + 2N that the transform library does fast
  int columns_ = 0;    // L / 2 + 1, columns of a spectrum of a real picture

  std::vector<float> padded_;     // one zero-padded picture, L x L reals
  std::vector<float> result_;     // one inverse result, L x L reals
  // Spectra of ax, ay, ea, tx, ty, m, in this order, then the two products that become dot and na.
  std::vector<Complex> spectra_[6];
  std::vector<Complex> dotSpectrum_, naSpectrum_;

  // Shape of a whole spectrum and the byte strides of a real and of a complex picture, for the transform library (built once).
  std::vector<std::size_t> fullShape_;
  std::vector<std::ptrdiff_t> realStride_, complexStride_;
};

}  // namespace shiftloom::ma::twopass
