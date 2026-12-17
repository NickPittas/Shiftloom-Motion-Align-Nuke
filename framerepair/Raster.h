// Ports of the EffectCraft raster operations the app's Frame Repair analysis
// uses (effectcraft-raster 1fc85a0: warp::resample, cuts::{signature,
// dissimilarity, detect}, flow::block_flow), single threaded, same arithmetic.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "framerepair/Frame.h"

namespace shiftloom::fr::raster {

// Bilinear resize onto transparent output with the box prefilter below 0.5.
Image resample(const Image& src, std::uint32_t w, std::uint32_t h);

struct Signature {
  std::vector<float> hist;
  Image thumb;
};

Signature signature(const Image& img);
float dissimilarity(const Signature& a, const Signature& b);
// Indices into `scores` that start a new shot (default CutOpts; never 0).
std::vector<std::size_t> detectCuts(const std::vector<float>& scores);

}  // namespace shiftloom::fr::raster
