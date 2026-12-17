// The app's frame conversions shared by analysis and reconstruction (src/comp/motion_align.rs frame_floats/mask_plane).
#pragma once

#include <cstdint>
#include <vector>

#include "engine/perf/Common.h"

namespace shiftloom::ma::perf {

// Reads one frame and checks it is well formed.
Picture readFrame(FrameReader& reader, Role role, std::int64_t frame);
// Premultiplied RGBA placed on the format grid, zero outside.
std::vector<float> formatFloats(const Picture& picture);
// Coverage at the format grid: scalar channel, else real alpha, else Rec.709 luminance; clamped, nonfinite zero.
std::vector<float> maskPlane(const Picture& picture);
// The 640x360 top-down analysis plane of a picture (frozen buildAnalysisQ8, linear Rec.709). Refuses nonfinite RGB.
std::vector<std::uint8_t> analysisQ(const Picture& picture, const std::string& what);

}  // namespace shiftloom::ma::perf
