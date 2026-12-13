// The one analysis entry point shared by the OFX and AEX adapters and their worker clients. Host-independent: the host
// supplies evaluated full frames, timeline metadata, immutable identity/sample storage, progress and cancellation.
// `progress` and `cancelled` may be called from solver threads: they must be thread-safe and must not call the host.
// Rendering always uses a saved Analysis (and its own Settings), so pending setting edits keep the active result.
#pragma once

#include <string>

#include "engine/perf/Analysis.h"

namespace shiftloom::ma::perf {

struct Request {
  Settings settings;
  Timeline target, source;  // source frames are the Generated donor input; target sets output timing and placement
  FaceProvision face;       // Follow Performance only
  std::string expectedOpenCvDir;  // FastPolicyRequest; empty = derived from the bound libraries
};

struct Hooks {
  FrameReader* reader = nullptr;
  InputIdentity* identity = nullptr;
  SlotStore* slots = nullptr;  // fractional sampling only
  RifeFactory rife;            // fractional sampling only
  CancelFn cancelled;
  ProgressFn progress;
};

// On Ok `out` is the complete new result; otherwise it is untouched and `failure` names the refusal. Never throws.
Status analyse(const Request& request, Hooks& hooks, Analysis& out, Failure& failure);

}  // namespace shiftloom::ma::perf
