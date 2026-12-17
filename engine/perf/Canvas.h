// Analysis canvas projection (plan R4 C2, C7). Declarations only; the bodies live in Canvas.cpp (T8). Everything here is
// ANALYSIS only: no canvas picture, proxy or affine reaches an output pixel, donor proof or staged slot.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "engine/perf/Mode.h"

namespace shiftloom::ma::perf {

// A role picture mapped onto the canvas: premultiplied RGBA floats (formatFloats layout) and the geometric coverage
// plane cov in [0,1] (footprint inside the clip and the native data window, times native alpha).
struct CanvasPicture {
  std::vector<float> rgba;  // width * height * 4, top row first
  std::vector<float> cov;   // width * height
  std::uint32_t width = 0, height = 0;
};

// The identity placement (matrix identity, empty clip).
Placement identityPlacement();
// True when every placement of the canvas is an integer translation of identity and the role formats equal the canvas.
bool isIdentityPlacement(const Placement& placement);

// Identity with an integer translation is an exact pixel copy; otherwise inverse-mapped bilinear with a capped box
// prefilter. A degenerate matrix gives an all-zero coverage plane (the row has no support, never a refusal).
// Cancel is checked per canvas row. Deterministic.
CanvasPicture project(const Picture& native, const Placement& placement, std::uint32_t width, std::uint32_t height,
                      const CancelFn& cancelled);

// The 640x360 top-down analysis plane of a canvas picture (same reduction as analysisQ) without an extra formatFloats
// copy, and the same reduction of the coverage plane. Q is never zeroed by support.
std::vector<std::uint8_t> canvasQ(const CanvasPicture& picture, const std::string& what);
std::vector<std::uint8_t> coverageQ(const CanvasPicture& picture);

// C7: the Custom Mask coverage plane on the canvas. The channel is read from the NATIVE mask picture (Alpha: scalar value,
// else alpha, a mask without alpha is refused "Custom Mask: the mask has no alpha. Choose Luma."; Luma: scalar value, else
// Rec.709 luma of the delivered RGB), clamped to [0,1], nonfinite = 0, then projected with the mask placement.
std::vector<float> maskPlaneCanvas(const Picture& nativeMask, MaskChannel channel, const Placement& placement,
                                   std::uint32_t width, std::uint32_t height, const CancelFn& cancelled);

// Per-tick visible support: V(t, j) = covT * covS, per pixel. `out` has `count` elements; inputs have `count` elements.
void supportProduct(const float* coverageTarget, const float* coverageSource, std::size_t count, float* out);
// The initial FastSolve guidance V0(t) = covT * covS(nominal donor) as an 8-bit plane. Returns false (and leaves `out`
// empty) when every pixel is full, so the caller passes targetMask = nullptr exactly as today.
bool initialSupportPlane(const float* coverageTarget, const float* coverageSourceNominal, std::size_t count,
                         std::vector<std::uint8_t>& out);

}  // namespace shiftloom::ma::perf
