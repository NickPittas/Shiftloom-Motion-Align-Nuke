// The app's in-memory FFmpeg minterpolate adapter (src/runtime/ffmpeg_pipe.rs),
// Bundled Windows FFmpeg or FFmpeg from PATH. Throws Error(Engine) / Error(Cancelled).
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "framerepair/Frame.h"

namespace shiftloom::fr::ffmpeg {

// One Motion Align sample at a fractional Source frame.
Image interpolateAt(const Image& a, const Image& b, double fraction, const CancelFn& cancel);

// FFmpeg with the minterpolate filter; success is cached.
void ready(const CancelFn& cancel);

// span - 1, or the named size refusal.
std::size_t checkedInterpolationSize(std::uint32_t width, std::uint32_t height, std::size_t span);

// The interior pictures at i / span, i = 1..span-1: linear RGB, alpha 1.
std::vector<Image> interpolateAnchors(const Image& a, const Image& b, std::size_t span, const CancelFn& cancel);

}  // namespace shiftloom::fr::ffmpeg
