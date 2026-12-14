// One completed analysis: the saved settings it was made with, one native render recipe per Target row and, for the
// Follow Performance path, its decisions and synthesized-sample map. Rendering needs only this record plus verified full
// inputs (and, for fractional sampling, the saved slots). Motion fields are never stored, only their digests.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "engine/perf/Sampling.h"

namespace shiftloom::ma::perf {

struct Settings {
  bool followPerformance = false;
  bool detectCuts = false;  // off by default, as the app's stored Detect cuts value
  bool wholeFrames = false;  // ignored by Follow Performance
  bool matchMask = false;    // the optional Match mask was connected
  PerformanceOptions performance;
};

struct Recipe {
  std::int64_t targetFrame = 0;
  std::uint8_t method = 0;  // 0 direct, 1 single warp, 2 blend of two warps
  std::uint32_t donorIndex[2] = {0, 0};  // into donorFrames
  double weight = 1.0;                   // of donor 0
  Digest fieldDigest[2]{};
  bool flagged = false, guided = false, held = false;
  std::uint8_t tier = 0;  // FastTimingTier numbering
};

struct Analysis {
  Settings settings;
  std::int64_t targetStart = 0;
  Rate targetFps, sourceRate;
  std::uint32_t targetWidth = 0, targetHeight = 0, sourceWidth = 0, sourceHeight = 0;  // formats
  std::int64_t originX = 0, originY = 0;                                               // output placement
  std::vector<std::int64_t> donorFrames;  // Source frames addressable by donor index
  std::vector<std::int64_t> donorNative;  // Follow Performance only
  std::vector<Recipe> recipes;            // one per Target row
  std::vector<Shot> shots;                // Follow Performance only
  std::vector<Decision> decisions;        // Follow Performance only
  bool sampled = false;
  SamplesData samples;  // valid when sampled
};

// Bounded, whole-frame Follow records for the native Nuke adapter.
std::string serializeWholeAnalysis(const Analysis& analysis);
bool parseWholeAnalysis(const std::string& text, Analysis& out, std::string& error);

// Same allocation limits for Nuke's sampled movie records.
bool parseSampledAnalysis(const std::string& text, Analysis& out, std::string& error);

// Deterministic text; floats and doubles are stored as their bit patterns.
std::string serializeAnalysis(const Analysis& analysis);
// Strict parse and structural validation; `out` is untouched on failure.
bool parseAnalysis(const std::string& text, Analysis& out, std::string& error);

}  // namespace shiftloom::ma::perf
