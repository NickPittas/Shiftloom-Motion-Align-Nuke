// Fft.cpp: shared-transform tile correlation, see Fft.h. The only file that includes the transform library (pocketfft).
#include "engine/twopass/Fft.h"

#include <algorithm>
#include <cstddef>
#include <vector>

#include <immintrin.h>

#include "engine/perf/Common.h"

// One thread per object does the work; the library's own threads are not wanted. Its one-dimensional plans are used directly.
#define POCKETFFT_NO_MULTITHREADING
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

namespace pf = pocketfft::detail;

namespace {

using V = pf::vtype_t<float>;  // the library's register type
constexpr int kLanes = 8;
static_assert(pf::VLEN<float>::val == kLanes && sizeof(V) == sizeof(__m256), "this file is compiled with AVX");

#ifdef SHIFTLOOM_MSVC_SSE
inline V wrap(__m256 x) { return V(x); }
inline __m256 raw(const V& x) { return x.v; }
#else
inline V wrap(__m256 x) { return (V)x; }
inline __m256 raw(const V& x) { return (__m256)x; }
#endif

// Eight rows of eight floats become eight columns.
inline void transpose(__m256 (&r)[kLanes]) {
  const __m256 a0 = _mm256_unpacklo_ps(r[0], r[1]), a1 = _mm256_unpackhi_ps(r[0], r[1]);
  const __m256 a2 = _mm256_unpacklo_ps(r[2], r[3]), a3 = _mm256_unpackhi_ps(r[2], r[3]);
  const __m256 a4 = _mm256_unpacklo_ps(r[4], r[5]), a5 = _mm256_unpackhi_ps(r[4], r[5]);
  const __m256 a6 = _mm256_unpacklo_ps(r[6], r[7]), a7 = _mm256_unpackhi_ps(r[6], r[7]);
  const __m256 b0 = _mm256_shuffle_ps(a0, a2, 0x44), b1 = _mm256_shuffle_ps(a0, a2, 0xEE);
  const __m256 b2 = _mm256_shuffle_ps(a1, a3, 0x44), b3 = _mm256_shuffle_ps(a1, a3, 0xEE);
  const __m256 b4 = _mm256_shuffle_ps(a4, a6, 0x44), b5 = _mm256_shuffle_ps(a4, a6, 0xEE);
  const __m256 b6 = _mm256_shuffle_ps(a5, a7, 0x44), b7 = _mm256_shuffle_ps(a5, a7, 0xEE);
  r[0] = _mm256_permute2f128_ps(b0, b4, 0x20);
  r[1] = _mm256_permute2f128_ps(b1, b5, 0x20);
  r[2] = _mm256_permute2f128_ps(b2, b6, 0x20);
  r[3] = _mm256_permute2f128_ps(b3, b7, 0x20);
  r[4] = _mm256_permute2f128_ps(b0, b4, 0x31);
  r[5] = _mm256_permute2f128_ps(b1, b5, 0x31);
  r[6] = _mm256_permute2f128_ps(b2, b6, 0x31);
  r[7] = _mm256_permute2f128_ps(b3, b7, 0x31);
}

constexpr int roundUp(int n) { return (n + kLanes - 1) / kLanes * kLanes; }

}  // namespace

struct TileCorrelator::Impl {
  using Complex = pf::cmplx<V>;
  // A spectrum is stored in blocks of eight columns: element (block * length + row) holds that row of the eight columns, so
  // the transform along y runs in place. Columns past the last one are zero.
  using Spectrum = std::vector<Complex>;

  Impl(int window, int searchRadius)
      : window(window), wide(window + 2 * searchRadius), side(2 * searchRadius + 1),
        // The correlation is a circular one. With L >= w + 2N no output sample (0..2N) has a term that wrapped around.
        length(static_cast<int>(pf::util::good_size_real(static_cast<std::size_t>(wide)))), columns(length / 2 + 1),
        blocks(roundUp(columns) / kLanes), rowPlan(static_cast<std::size_t>(length)),
        columnPlan(static_cast<std::size_t>(length)), line(static_cast<std::size_t>(roundUp(length))) {
    const std::size_t cells = static_cast<std::size_t>(blocks) * static_cast<std::size_t>(length);
    for (Spectrum& s : spectra) s.resize(cells);
    dot.resize(cells);
    na.resize(cells);
  }

  // Real-to-complex transform of `picture` zero-padded to length x length.
  void forward(const cv::Mat& picture, Spectrum& spectrum);
  // Inverse of a spectrum, scaled; the first `side` rows and columns of the result go to `out`.
  void inverse(Spectrum& spectrum, cv::Mat& out);

  const int window, wide, side;  // w; w + 2N, side of the pictures a*; 2N + 1, side of the outputs
  const int length, columns;     // transform length L; L / 2 + 1, columns of a spectrum of a real picture
  const int blocks;
  const pf::pocketfft_r<float> rowPlan;
  const pf::pocketfft_c<float> columnPlan;
  std::vector<V> line;  // eight rows side by side; after the transform 0, re 1, im 1, re 2, im 2, ...
  // Spectra of ax, ay, ea, tx, ty, m, in this order, then the two products that become dot and na.
  Spectrum spectra[6], dot, na;
};

void TileCorrelator::Impl::forward(const cv::Mat& picture, Spectrum& spectrum) {
  const int rows = picture.rows, cols = picture.cols, whole = cols / kLanes * kLanes;
  const __m256 zero = _mm256_setzero_ps();
  alignas(32) float part[kLanes][kLanes];
  // Along x, for the rows that hold data only; the rows below are all zero.
  for (int y = 0; y < rows; y += kLanes) {
    const int here = std::min(kLanes, rows - y);
    __m256 r[kLanes];
    for (int x = 0; x < whole; x += kLanes) {
      for (int j = 0; j < kLanes; ++j) r[j] = j < here ? _mm256_loadu_ps(picture.ptr<float>(y + j) + x) : zero;
      transpose(r);
      for (int j = 0; j < kLanes; ++j) line[static_cast<std::size_t>(x + j)] = wrap(r[j]);
    }
    if (whole < cols) {
      for (int j = 0; j < kLanes; ++j)
        for (int i = 0; i < kLanes; ++i)
          part[j][i] = j < here && whole + i < cols ? picture.ptr<float>(y + j)[whole + i] : 0.0f;
      for (int j = 0; j < kLanes; ++j) r[j] = _mm256_load_ps(part[j]);
      transpose(r);
      for (int j = 0; whole + j < cols; ++j) line[static_cast<std::size_t>(whole + j)] = wrap(r[j]);
    }
    for (int x = cols; x < length; ++x) line[static_cast<std::size_t>(x)] = wrap(zero);
    rowPlan.exec(line.data(), 1.0f, true);
    for (int b = 0; b < blocks; ++b) {
      __m256 re[kLanes], im[kLanes];
      for (int j = 0; j < kLanes; ++j) {
        const int c = b * kLanes + j;
        re[j] = c < columns ? raw(line[static_cast<std::size_t>(c == 0 ? 0 : 2 * c - 1)]) : zero;
        im[j] = c > 0 && 2 * c < length ? raw(line[static_cast<std::size_t>(2 * c)]) : zero;
      }
      transpose(re);
      transpose(im);
      Complex* block = spectrum.data() + static_cast<std::size_t>(b) * static_cast<std::size_t>(length) + y;
      for (int j = 0; j < here; ++j) block[j].Set(wrap(re[j]), wrap(im[j]));
    }
  }
  // Along y, for all columns.
  for (int b = 0; b < blocks; ++b) {
    Complex* block = spectrum.data() + static_cast<std::size_t>(b) * static_cast<std::size_t>(length);
    for (int y = rows; y < length; ++y) block[y].Set(wrap(zero), wrap(zero));
    columnPlan.exec(block, 1.0f, true);
  }
}

void TileCorrelator::Impl::inverse(Spectrum& spectrum, cv::Mat& out) {
  const float scale = 1.0f / (static_cast<float>(length) * static_cast<float>(length));
  for (int b = 0; b < blocks; ++b)
    columnPlan.exec(spectrum.data() + static_cast<std::size_t>(b) * static_cast<std::size_t>(length), 1.0f, false);
  // Along x for the first `side` rows only: the other rows are not wanted.
  const __m256 zero = _mm256_setzero_ps();
  alignas(32) float part[kLanes];
  for (int y = 0; y < side; y += kLanes) {
    const int here = std::min(kLanes, side - y);
    for (int b = 0; b < blocks; ++b) {
      const Complex* block = spectrum.data() + static_cast<std::size_t>(b) * static_cast<std::size_t>(length) + y;
      __m256 re[kLanes], im[kLanes];
      for (int j = 0; j < kLanes; ++j) {
        re[j] = j < here ? raw(block[j].r) : zero;
        im[j] = j < here ? raw(block[j].i) : zero;
      }
      transpose(re);
      transpose(im);
      for (int j = 0; j < kLanes; ++j) {
        const int c = b * kLanes + j;
        if (c >= columns) break;
        line[static_cast<std::size_t>(c == 0 ? 0 : 2 * c - 1)] = wrap(re[j]);
        if (c > 0 && 2 * c < length) line[static_cast<std::size_t>(2 * c)] = wrap(im[j]);
      }
    }
    rowPlan.exec(line.data(), scale, false);
    for (int x = 0; x < side; x += kLanes) {
      __m256 r[kLanes];
      for (int j = 0; j < kLanes; ++j) r[j] = x + j < length ? raw(line[static_cast<std::size_t>(x + j)]) : zero;
      transpose(r);
      const int wanted = std::min(kLanes, side - x);
      for (int j = 0; j < here; ++j) {
        float* row = out.ptr<float>(y + j) + x;
        if (wanted == kLanes) {
          _mm256_storeu_ps(row, r[j]);
        } else {
          _mm256_store_ps(part, r[j]);
          std::copy(part, part + wanted, row);
        }
      }
    }
  }
}

TileCorrelator::TileCorrelator(int window, int searchRadius) {
  if (window < 1 || searchRadius < 0) {
    perf::refuse("TileCorrelator: the window needs at least 1 pixel and the search radius at least 0.");
  }
  impl_ = std::make_unique<Impl>(window, searchRadius);
}

TileCorrelator::~TileCorrelator() = default;

void TileCorrelator::run(const cv::Mat& ax, const cv::Mat& ay, const cv::Mat& ea, const cv::Mat& tx, const cv::Mat& ty,
                         const cv::Mat& m, cv::Mat& dot, cv::Mat& na) {
  Impl& s = *impl_;
  const cv::Mat* wides[3] = {&ax, &ay, &ea};
  const cv::Mat* windows[3] = {&tx, &ty, &m};
  for (const cv::Mat* p : wides) {
    if (p->type() != CV_32F || p->rows != s.wide || p->cols != s.wide) perf::refuse("TileCorrelator: wrong search picture.");
  }
  for (const cv::Mat* p : windows) {
    if (p->type() != CV_32F || p->rows != s.window || p->cols != s.window) perf::refuse("TileCorrelator: wrong window picture.");
  }
  if (dot.type() != CV_32F || dot.rows != s.side || dot.cols != s.side || na.type() != CV_32F || na.rows != s.side ||
      na.cols != s.side) {
    perf::refuse("TileCorrelator: wrong output picture.");
  }

  for (int i = 0; i < 3; ++i) {
    s.forward(*wides[i], s.spectra[i]);
    s.forward(*windows[i], s.spectra[3 + i]);
  }

  // Correlation = conj(template spectrum) * picture spectrum. dot adds the x and the y parts here, in one inverse transform.
  const auto mul = [](const V& x, const V& y) { return _mm256_mul_ps(raw(x), raw(y)); };
  for (std::size_t i = 0; i < s.dot.size(); ++i) {
    const Impl::Complex &a = s.spectra[0][i], &b = s.spectra[1][i], &e = s.spectra[2][i];
    const Impl::Complex &t = s.spectra[3][i], &u = s.spectra[4][i], &k = s.spectra[5][i];
    const __m256 dr = _mm256_add_ps(_mm256_add_ps(_mm256_add_ps(mul(t.r, a.r), mul(t.i, a.i)), mul(u.r, b.r)), mul(u.i, b.i));
    const __m256 di = _mm256_sub_ps(_mm256_add_ps(_mm256_sub_ps(mul(t.r, a.i), mul(t.i, a.r)), mul(u.r, b.i)), mul(u.i, b.r));
    s.dot[i].Set(wrap(dr), wrap(di));
    s.na[i].Set(wrap(_mm256_add_ps(mul(k.r, e.r), mul(k.i, e.i))), wrap(_mm256_sub_ps(mul(k.r, e.i), mul(k.i, e.r))));
  }

  s.inverse(s.dot, dot);
  s.inverse(s.na, na);
}

}  // namespace shiftloom::ma::twopass
