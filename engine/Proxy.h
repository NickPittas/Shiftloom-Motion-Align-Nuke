// Shared float -> Yf/Y8 proxy conversion (plan R6 sec. 4 / T08).
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace shiftloom::ma {

// Q = initial analysis grid, F = fine/residual analysis grid. Both are derived
// directly from the native full-format frame (F is never derived from Q).
constexpr int kProxyWidth = 640;
constexpr int kProxyHeight = 360;
constexpr int kFineWidth = 960;
constexpr int kFineHeight = 540;

struct ProxyPlanes {
  std::vector<float> rgba;        // outWidth*outHeight*4, RGBA32F
  std::vector<float> yf;          // pre-quantization Yf32
  std::vector<std::uint8_t> y8;   // final Y8
  bool nonFinite = false;         // any non-finite RGB/Yf cell (Y8 forced to 0)
};

// Must run before the first OpenCV call: cv::setNumThreads(1). Legacy import/analysis path only: it is a no-op once the
// fast computation policy (engine/FastSolve.h) owns the process's OpenCV instance.
void initializeProxyBackend();

// Fast computation policy ownership. markFastPolicyActive() is called once by initializeFastPolicy() after it has
// positively verified the private OpenCV binding and fixed the lane count. From then on every legacy per-call
// cv::setNumThreads(1) in the engine goes through applyLegacyThreadPolicy(), which does nothing, so no frame or helper
// can change the fixed policy. Legacy commands never activate it and keep their old configuration.
bool fastPolicyActive();
void markFastPolicyActive();
void applyLegacyThreadPolicy();

// Analysis-only proxy conversion for the fast solver (distinct from buildProxy; never feeds the native renderer).
// `pixels` = interleaved float32 rows with `channels` (3 = RGB, 4 = RGBA; alpha is ignored) in presented, possibly
// premultiplied values. `rowsBottomUp` states whether stored row 0 is the bottom row (Nuke) or the top row. The result
// is the 640x360 top-down Y8 plane: RGB is converted privately to BT.709-encoded RGB (declared linear Rec.709 -> BT.709
// OETF; sRGB-encoded Rec.709 primaries -> sRGB EOTF then BT.709 OETF; BT.709-encoded -> identity), weighted luma
// 0.2126/0.7152/0.0722 (full range), cv::resize INTER_AREA to 640x360 in float, then saturate/round once to Y8.
// `nonFinite` is set when any RGB sample is non-finite (that sample contributes 0); callers must refuse such frames.
enum class AnalysisColor : std::uint8_t { LinearRec709 = 0, BT709Encoded = 1, SRGBEncodedRec709 = 2 };
const char* analysisColorName(AnalysisColor c);
void buildAnalysisQ8(const float* pixels, int channels, int width, int height, bool rowsBottomUp, AnalysisColor color,
                     std::uint8_t* q8, bool& nonFinite);

// Match-mask plane for the fast timing stage (Nuke "Match mask"): one single-channel float alpha raster (`rowsBottomUp` as for
// buildAnalysisQ8) already clamped by the caller to [0,1] is area-resampled (cv::resize INTER_AREA) to the 640x360 top-down grid and
// quantized once to 8 bit (round(coverage*255)). The mask raster may have any size whose display aspect equals the Target's (the caller
// checks); coverage is normalized display coverage. `nonFinite` is set when any input sample is non-finite (it contributes 0).
void buildMaskPlane8(const float* alpha, int width, int height, bool rowsBottomUp, std::uint8_t* out640x360, bool& nonFinite);

// Yf = (0.2126R + 0.7152G + 0.0722B) * 255, written float32 order.
float lumaYf(float r, float g, float b);
// clamp to [0,255], saturate_cast<uchar>(cvRound(.)).
std::uint8_t quantizeYf(float yf);

// `rgba` is a contiguous width*height RGBA32F frame (owned copy of the rows).
// Pixel-center-aligned area resampling to the proxy grid, then Yf and Y8.
// Output grid is outWidth x outHeight (Q or F). Rows stay bottom-to-top.
void buildProxy(const float* rgba, int width, int height, int outWidth, int outHeight, ProxyPlanes& out);

// ---------------------------------------------------------------------------------------------------------------------
// Streamed F conversion (T09/U4). Converts a native full-format RGBA32F frame to the 960x540 fine grid's float(Y8) without any
// full-frame input plane, following the reviewed cv::resize(INTER_AREA, CV_32FC4) operation order (inter-area-arithmetic.md r2 and
// K1-K11 / D1-D5) so the Y8 equals buildProxy(...).y8 for the same frame. Source eligibility: pinned Linux SSE2 / non-FMA
// builds (-fno-fast-math -ffp-contract=off) only; no claim is made for any other platform or floating-point mode.
//
// RowReader supplies the source. Coordinates are STORAGE coordinates of the full-format raster (row 0 = first stored row, which is
// the bottom row; x = 0 is the first column), exactly the buffer buildProxy resamples, so the bottom-up grid is preserved.
//   read(y, x0, n, storage): 0 <= y < h, 0 <= x0, 0 < n, x0 + n <= w. Returns a pointer to n RGBA32F pixels (4*n floats) of row y
//   starting at pixel x0. It either fills `storage[0 .. 4*n)` and returns it, or returns memory it owns. The pointer is valid only
//   until the next read() on this reader or until convertToFineY8Streamed returns; the converter never retains it, and the reader
//   must never retain `storage`. The reader (and the memory it returns) must outlive the call. A reader may throw (I/O, cancellation);
//   the exception propagates unchanged and `lumaOut` / `nonFinite` are then unspecified.
class RowReader {
 public:
  virtual ~RowReader() = default;
  virtual const float* read(int y, int x0, int n, float* storage) const = 0;
};

constexpr std::size_t kStreamedFinePlaneFloats = static_cast<std::size_t>(kFineWidth) * kFineHeight;
// The converter never uses more than three F planes of scratch, however much is passed; it never allocates.
constexpr std::size_t kStreamedScratchCapFloats = 3 * kStreamedFinePlaneFloats;
// Minimum source segment the converter will work with (pixels). Larger segments only reduce reader calls.
constexpr std::size_t kStreamedSegmentMinPixels = 64;
// One accumulator row: 960 cells x R,G,B (alpha is never computed; formulas stay keyed to the real cn = 4).
constexpr std::size_t kStreamedRowFloats = static_cast<std::size_t>(kFineWidth) * 3;

// Per-regime minimum scratch (floats), independent of w and h except through the regime choice; always <= kStreamedScratchCapFloats:
//   same-size copy (w==960,h==540)            : 4*64                    =   256
//   integer area 2x2 (SSE2 pair/pair path)    : 2880 + 256              =  3136
//   integer area, other / generic area / linear (enlargement or mixed) : 5760 + 256 = 6016
// Everything above the minimum (up to the three-plane cap) is used as the source segment.
// Throws std::runtime_error for non-positive dimensions.
std::size_t fineY8StreamedMinScratchFloats(int w, int h);

// lumaOut: F floats, lumaOut[dy*960+dx] = float(Y8) of fine cell (dx,dy), Y8 computed exactly as buildProxy does (lumaYf, isfinite on
// r,g,b,y, quantizeYf; non-finite cell -> 0 and nonFinite = true). `nonFinite` is reset to false on entry.
// scratch/scratchFloats: caller-owned storage; rejected (std::runtime_error, before any read or write of lumaOut) when it is below
// fineY8StreamedMinScratchFloats(w, h) or when pointers/dimensions are invalid. No allocation fallback exists.
// buildProxy stays the import path and is unchanged.
void convertToFineY8Streamed(const RowReader& src, int w, int h, float* lumaOut, float* scratch, std::size_t scratchFloats,
                             bool& nonFinite);

}  // namespace shiftloom::ma
