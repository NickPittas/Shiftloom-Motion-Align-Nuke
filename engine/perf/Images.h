// The app's frame conversions shared by analysis and reconstruction (src/comp/motion_align.rs frame_floats/mask_plane).
#pragma once

#include <cstdint>
#include <vector>

#include "engine/perf/Common.h"

namespace shiftloom::ma::perf {

// Reads one frame and checks it is well formed.
// `reuse`: a picture no longer needed; the reader may take over its memory.
Picture readFrame(FrameReader& reader, Role role, std::int64_t frame, Picture reuse = Picture());
// Premultiplied RGBA placed on the format grid, zero outside.
std::vector<float> formatFloats(const Picture& picture);
// Coverage at the format grid: scalar channel, else real alpha, else Rec.709 luminance; clamped, nonfinite zero.
std::vector<float> maskPlane(const Picture& picture);
// The 640x360 top-down analysis plane of a picture (frozen buildAnalysisQ8, linear Rec.709). Refuses nonfinite RGB.
std::vector<std::uint8_t> analysisQ(const Picture& picture, const std::string& what);
// Fills format rows y0 .. y1 (end excluded) of `rgb`, a formatWidth x formatHeight RGB8 picture (top row first): the same
// placement, unpremultiply and skipped pixels as the pose worker's picture, but with a plain scale of the linear value when
// `linear` is false and the sRGB curve when it is true. Rows without pixels are zero. Different bands may run side by side.
void encode8Rows(const Picture& p, bool linear, std::uint32_t y0, std::uint32_t y1, std::uint8_t* rgb);

}  // namespace shiftloom::ma::perf
