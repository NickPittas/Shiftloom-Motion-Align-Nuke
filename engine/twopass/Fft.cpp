// Fft.cpp: shared-transform tile correlation, see Fft.h. The only file that includes the transform library (pocketfft).
#include "engine/twopass/Fft.h"

#include <algorithm>

#include "engine/perf/Common.h"

// One thread per object does the work; the library's own threads are not wanted. Its plan cache is shared and locked. The cache keeps
// the plans of the lengths in use (two window sizes need a few).
#define POCKETFFT_NO_MULTITHREADING
#define POCKETFFT_CACHE_SIZE 8
// The library is third-party code: its warnings are not ours.
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#endif
#include "engine/twopass/pocketfft/pocketfft_hdronly.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace shiftloom::ma::twopass {

namespace pf = pocketfft;

TileCorrelator::TileCorrelator(int window, int searchRadius) : window_(window), wide_(window + 2 * searchRadius), side_(2 * searchRadius + 1) {
  if (window < 1 || searchRadius < 0) {
    perf::refuse("TileCorrelator: the window needs at least 1 pixel and the search radius at least 0.");
  }
  // The correlation is a circular one. With L >= w + 2N no output sample (0..2N) has a term that wrapped around.
  length_ = static_cast<int>(pf::detail::util::good_size_real(static_cast<std::size_t>(wide_)));
  columns_ = length_ / 2 + 1;

  const std::size_t length = static_cast<std::size_t>(length_);
  const std::size_t cells = length * static_cast<std::size_t>(columns_);
  padded_.assign(length * length, 0.0f);
  result_.assign(length * length, 0.0f);
  for (std::vector<Complex>& s : spectra_) s.assign(cells, Complex(0.0f, 0.0f));
  dotSpectrum_.assign(cells, Complex(0.0f, 0.0f));
  naSpectrum_.assign(cells, Complex(0.0f, 0.0f));

  realStride_ = {static_cast<std::ptrdiff_t>(length * sizeof(float)), static_cast<std::ptrdiff_t>(sizeof(float))};
  complexStride_ = {static_cast<std::ptrdiff_t>(static_cast<std::size_t>(columns_) * sizeof(Complex)),
                    static_cast<std::ptrdiff_t>(sizeof(Complex))};
  fullShape_ = {length, static_cast<std::size_t>(columns_)};
}

void TileCorrelator::forward(const cv::Mat& picture, std::vector<Complex>& spectrum) {
  const int rows = picture.rows, cols = picture.cols;
  const std::size_t length = static_cast<std::size_t>(length_);
  // Zero-pad every row to the length L. The rows below the picture stay out of the row transform (they are all zero).
  for (int y = 0; y < rows; ++y) {
    const float* source = picture.ptr<float>(y);
    float* row = padded_.data() + static_cast<std::size_t>(y) * length;
    std::copy(source, source + cols, row);
    std::fill(row + cols, row + length, 0.0f);
  }
  // Transform along x for the rows that hold data only, then clear the other rows and transform along y for all of them.
  const std::vector<std::size_t> shape = {static_cast<std::size_t>(rows), length};
  pf::r2c<float>(shape, realStride_, complexStride_, 1, true, padded_.data(), spectrum.data(), 1.0f, 1);
  std::fill(spectrum.begin() + static_cast<std::ptrdiff_t>(rows) * columns_, spectrum.end(), Complex(0.0f, 0.0f));
  pf::c2c<float>(fullShape_, complexStride_, complexStride_, {0}, true, spectrum.data(), spectrum.data(), 1.0f, 1);
}

void TileCorrelator::inverse(std::vector<Complex>& spectrum, cv::Mat& out) {
  const std::size_t length = static_cast<std::size_t>(length_);
  const float scale = 1.0f / (static_cast<float>(length_) * static_cast<float>(length_));
  // Inverse along y for all columns, then along x for the first side_ rows only: the other rows are not wanted.
  pf::c2c<float>(fullShape_, complexStride_, complexStride_, {0}, false, spectrum.data(), spectrum.data(), 1.0f, 1);
  const std::vector<std::size_t> shape = {static_cast<std::size_t>(side_), length};
  pf::c2r<float>(shape, complexStride_, realStride_, 1, false, spectrum.data(), result_.data(), scale, 1);
  for (int y = 0; y < side_; ++y) {
    const float* row = result_.data() + static_cast<std::size_t>(y) * length;
    std::copy(row, row + side_, out.ptr<float>(y));
  }
}

void TileCorrelator::run(const cv::Mat& ax, const cv::Mat& ay, const cv::Mat& ea, const cv::Mat& tx, const cv::Mat& ty,
                         const cv::Mat& m, cv::Mat& dot, cv::Mat& na) {
  const cv::Mat* wides[3] = {&ax, &ay, &ea};
  const cv::Mat* windows[3] = {&tx, &ty, &m};
  for (const cv::Mat* p : wides) {
    if (p->type() != CV_32F || p->rows != wide_ || p->cols != wide_) perf::refuse("TileCorrelator: wrong search picture.");
  }
  for (const cv::Mat* p : windows) {
    if (p->type() != CV_32F || p->rows != window_ || p->cols != window_) perf::refuse("TileCorrelator: wrong window picture.");
  }
  if (dot.type() != CV_32F || dot.rows != side_ || dot.cols != side_ || na.type() != CV_32F || na.rows != side_ ||
      na.cols != side_) {
    perf::refuse("TileCorrelator: wrong output picture.");
  }

  forward(ax, spectra_[0]);
  forward(ay, spectra_[1]);
  forward(ea, spectra_[2]);
  forward(tx, spectra_[3]);
  forward(ty, spectra_[4]);
  forward(m, spectra_[5]);

  // Correlation = conj(template spectrum) * picture spectrum. dot adds the x and the y parts here, in one inverse transform.
  // Written with plain floats (std::complex multiplication checks for NaN and is slow).
  const float* a = reinterpret_cast<const float*>(spectra_[0].data());
  const float* b = reinterpret_cast<const float*>(spectra_[1].data());
  const float* e = reinterpret_cast<const float*>(spectra_[2].data());
  const float* t = reinterpret_cast<const float*>(spectra_[3].data());
  const float* u = reinterpret_cast<const float*>(spectra_[4].data());
  const float* k = reinterpret_cast<const float*>(spectra_[5].data());
  float* d = reinterpret_cast<float*>(dotSpectrum_.data());
  float* n = reinterpret_cast<float*>(naSpectrum_.data());
  const std::size_t floats = 2 * dotSpectrum_.size();
  for (std::size_t i = 0; i < floats; i += 2) {
    d[i] = t[i] * a[i] + t[i + 1] * a[i + 1] + u[i] * b[i] + u[i + 1] * b[i + 1];
    d[i + 1] = t[i] * a[i + 1] - t[i + 1] * a[i] + u[i] * b[i + 1] - u[i + 1] * b[i];
    n[i] = k[i] * e[i] + k[i + 1] * e[i + 1];
    n[i + 1] = k[i] * e[i + 1] - k[i + 1] * e[i];
  }

  inverse(dotSpectrum_, dot);
  inverse(naSpectrum_, na);
}

}  // namespace shiftloom::ma::twopass
