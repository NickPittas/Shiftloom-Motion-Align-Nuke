// Port of src/comp/motion_align/coverage.rs. The host walks its own graph/clip and reports, per role frame, what that
// frame resolves to; the table rules (one reader, one rate, nondecreasing native ordinals, repeats) live here.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "engine/perf/Common.h"

namespace shiftloom::ma::perf {

enum class SampleKind : std::uint8_t { Native = 0, Held, Absent, Unsupported };

struct RowSample {
  SampleKind kind = SampleKind::Native;
  std::int64_t ordinal = 0;   // Native: media sample ordinal (never a host frame number)
  Rate rate;                  // Native: media rate
  std::uint64_t sourceId = 0;  // Native: identity of the reader that produced the sample
  std::string why;            // Unsupported
};

// One role over its trimmed range: row i is frame `start + i`.
struct Timeline {
  std::int64_t start = 0;
  std::vector<RowSample> rows;
  Rate fps;  // analysis rate
  std::uint32_t formatWidth = 0, formatHeight = 0;
  std::int64_t originX = 0, originY = 0;  // Target output placement
};

struct DonorTable {
  std::vector<std::int64_t> frames;  // donor role frames, ascending
  std::vector<std::int64_t> native;  // native ordinals, ascending
  Rate rate;
  std::uint32_t held = 0, absent = 0, repeats = 0;
};

constexpr std::size_t kMaxRows = 4096;

DonorTable performanceTable(const Timeline& source);
std::vector<std::optional<std::int64_t>> targetRows(const Timeline& target);

// The FastSolve path's donor list: the distinct real frames, or every frame when coverage is complete, unsupported or
// has a single entry (`unsupported` then names why).
struct LegacyDonors {
  std::vector<std::int64_t> frames;
  std::string unsupported;
};
LegacyDonors legacyDonors(const Timeline& source);

}  // namespace shiftloom::ma::perf
