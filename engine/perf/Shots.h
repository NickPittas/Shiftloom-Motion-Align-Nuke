// Port of src/comp/motion_align/shots.rs: the per-row evidence and paired shots of the Follow Performance path.
#pragma once

#include <cstdint>
#include <vector>
#include <memory>

#include "engine/perf/Coverage.h"
#include "engine/perf/Features.h"
#include "engine/perf/Mode.h"

namespace shiftloom::ma::perf {

struct Shot {
  std::uint32_t targetBegin = 0, targetEnd = 0;  // Target rows
  std::uint32_t sourceBegin = 0, sourceEnd = 0;  // donor table entries
};

class Follow;
struct Inputs {
  DonorTable coverage;
  std::int64_t targetStart = 0;
  std::size_t targetCount = 0;
  Rate targetFps;
  std::unique_ptr<Follow,void(*)(Follow*)> follow{nullptr, +[](Follow*){}};
  std::vector<std::uint8_t> targetAdjacent;  // 0/1
  std::vector<std::uint8_t> sourceVeto;      // 0/1
  std::vector<Shot> shots;
  bool mask = false;
};

// Reads every Target row, its mask and every donor table frame; every read frame is reported to `identity` (M-3). The
// analysis consumers (Face measurement, cut and veto proxies, Match mask plane) take canvas pictures (plan R4 C2/C5, D1);
// an empty canvas or identity placements analyse the native pictures unchanged. Face/Lips refuses an animated Source
// placement before any read.
Inputs collectShots(const Timeline& target, const Timeline& source, const AnalysisCanvas& canvas, bool mask,
                    bool detectCuts, bool veto, std::uint64_t budget, const FaceProvision& face, FrameReader& reader,
                    InputIdentity& identity, const CancelFn& cancelled, const std::function<void(float)>& progress);

}  // namespace shiftloom::ma::perf
