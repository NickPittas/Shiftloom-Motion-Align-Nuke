// Port of src/comp/motion_align/shots.rs: the per-row evidence and paired shots of the Follow Performance path.
#pragma once

#include <cstdint>
#include <vector>

#include "engine/perf/Coverage.h"
#include "engine/perf/Features.h"

namespace shiftloom::ma::perf {

struct Shot {
  std::uint32_t targetBegin = 0, targetEnd = 0;  // Target rows
  std::uint32_t sourceBegin = 0, sourceEnd = 0;  // donor table entries
};

struct Inputs {
  DonorTable coverage;
  std::int64_t targetStart = 0;
  std::size_t targetCount = 0;
  Rate targetFps;
  std::vector<Sample> targetSamples, sourceSamples;
  std::vector<std::uint8_t> targetAdjacent;  // 0/1
  std::vector<std::uint8_t> sourceVeto;      // 0/1
  std::vector<Shot> shots;
  bool mask = false;
};

// Reads every Target row, its mask and every donor table frame; every read frame is reported to `identity` (M-3).
Inputs collectShots(const Timeline& target, const Timeline& source, bool mask, bool detectCuts, bool veto,
                    const FaceProvision& face, FrameReader& reader, InputIdentity& identity, const CancelFn& cancelled,
                    const std::function<void(float)>& progress);

}  // namespace shiftloom::ma::perf
