// One completed analysis: the saved settings it was made with, one native render recipe per Target row and, for the
// Follow Performance path, its decisions and synthesized-sample map. Rendering needs only this record plus verified full
// inputs (and, for fractional sampling, the saved slots). Motion fields are never stored, only their digests.
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "engine/perf/Mode.h"
#include "engine/perf/Sampling.h"

namespace shiftloom::ma::perf {

struct Settings {
  bool followPerformance = false;
  bool detectCuts = false;  // off by default, as the app's stored Detect cuts value
  bool wholeFrames = false;  // ignored by Follow Performance
  bool matchMask = false;    // the optional Match mask was connected
  PerformanceOptions performance;
  // Record v2 (plan R4 C1). Appended after the v1 fields; a v1 record never carries them (decode derives them).
  AnalysisMode analysis = AnalysisMode::General;
  MaskChannel maskChannel = MaskChannel::Alpha;
  bool analysisExplicit = false;  // false: a loaded legacy instance whose mode is derived, never written back
  // Record v3 (two-pass method): General and Custom Mask line the AI picture up with the plate on a person (People always does).
  bool lineUp = false;
};

// The mode of settings with analysisExplicit == false, from the legacy fields (follow on: priority Face/Lips; follow off:
// Custom Mask when the Nuke mask input is connected, else General); explicit settings return their stored mode. The
// D3 legacy mask exceptions (an effective Face/Lips mask, an alpha-less derived Custom Mask staying unguided) are
// behaviour kept by the hosts and the analysis while analysisExplicit stays false.
AnalysisMode deriveAnalysis(const Settings& settings, bool maskConnected);

struct Recipe {
  std::int64_t targetFrame = 0;
  std::uint8_t method = 0;  // 0 direct, 1 single warp, 2 blend of two warps
  std::uint32_t donorIndex[2] = {0, 0};  // into donorFrames
  double weight = 1.0;                   // of donor 0
  Digest fieldDigest[2]{};
  bool flagged = false, guided = false, held = false;
  std::uint8_t tier = 0;  // FastTimingTier numbering
  // Record v3 only: the retime curve. keyTime is the AI time of this row as a donor-table position (fractions allowed); it is a
  // Retimer key only when `keyed`.
  bool keyed = false;
  double keyTime = 0;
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

  // Record v2 only (plan R4 C9). recordVersion 1 serialises the v1 bytes unchanged and ignores the fields below; 3 adds Settings::lineUp, kept, filled and the keys of the recipes.
  std::uint8_t recordVersion = 1;
  AnalysisCanvas canvas;
  MaskBinding maskBinding;
  std::vector<MaskRow> maskRows;         // one per recipe, or empty
  std::uint32_t timingRevision = 0;      // 0 = records written before refineTiming
  std::string timingKeySha256;           // 64 lowercase hex or empty
  std::string poseModelSha256;           // People only
  std::vector<RefineReport> refineReports;  // at most one per shot

  // Record v3 only (two-pass method): rows kept and rows filled in between, summed over the shots.
  std::uint32_t kept = 0, filled = 0;
};

// Bounded, whole-frame Follow records for the native Nuke adapter.
std::string serializeWholeAnalysis(const Analysis& analysis);
bool parseWholeAnalysis(const std::string& text, Analysis& out, std::string& error);

// Same allocation limits for Nuke's sampled movie records.
bool parseSampledAnalysis(const std::string& text, Analysis& out, std::string& error);

// Parse of the evaluated-fast payload: a v2 or v3 record of a non-Follow mode only (no record size limit).
bool parseFastAnalysis(const std::string& text, Analysis& out, std::string& error);

// Deterministic text; floats and doubles are stored as their bit patterns. recordVersion selects the v1, v2 or v3 layout.
std::string serializeAnalysis(const Analysis& analysis);
// Strict parse and structural validation; `out` is untouched on failure.
bool parseAnalysis(const std::string& text, Analysis& out, std::string& error);

// One text line per refine report (A13/A23), in shot order, for the host info/log: shot, k, reduction, gaps, repeats,
// kept prior, absent rows, mask-absent rows, support boxes, mask boxes, fingerprints, changed rows, People rows, motion
// share. No trailing newline on any element; empty when the analysis has no reports.
std::vector<std::string> formatRefineReports(const Analysis& analysis);

}  // namespace shiftloom::ma::perf
