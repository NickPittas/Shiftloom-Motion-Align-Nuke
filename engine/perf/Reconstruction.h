// Port of the app's Motion Align render node (src/comp/nodes_core.rs align_node/flow_warp_cpu): reconstructs one Target
// frame from a saved Analysis and verified full inputs. CPU, deterministic, reflect101 donor sampling.
#pragma once

#include <string>

#include "engine/perf/Analysis.h"

namespace shiftloom::ma::perf {

struct RenderSources {
  FrameReader* reader = nullptr;
  InputIdentity* identity = nullptr;
  SlotStore* slots = nullptr;  // fractional sampling only
  CancelFn cancelled;
  std::string expectedOpenCvDir;
  bool sourceFormat = false;
  bool verifyMask = true;  // render-time Match mask check; AE sets false (mask is analysis-only)
};

// Frames outside the analysed range return the Source picture of that frame. Inside it the whole Target, every donor
// and the recorded Match mask are verified before anything is produced. Direct rows on an identical format grid are
// bit copies (the donor's own alpha state); every other row is premultiplied at the Target format. Never throws.
Status render(const Analysis& analysis, std::int64_t frame, RenderSources& sources, Picture& out, Failure& failure);

}  // namespace shiftloom::ma::perf
