// The one analysis entry point shared by the OFX and AEX adapters and their worker clients. Host-independent: the host
// supplies evaluated full frames, timeline metadata, immutable identity/sample storage, progress and cancellation.
// `progress` and `cancelled` may be called from solver threads: they must be thread-safe and must not call the host.
// `callerCheckpoint` is the opposite: it is invoked synchronously only on the thread that entered analyse().
// Rendering always uses a saved Analysis (and its own Settings), so pending setting edits keep the active result.
#pragma once

#include <functional>
#include <string>

#include "engine/perf/Analysis.h"

namespace shiftloom::ma::perf {

struct Request {
  Settings settings;
  Timeline target, source;  // source frames are the Generated donor input; target sets output timing and placement
  FaceProvision face;       // Follow Performance only
  std::string expectedOpenCvDir;  // FastPolicyRequest; empty = derived from the bound libraries
  std::uint64_t fastBudgetBytes = ~std::uint64_t(0);  // input planes and solver scratch
  std::uint64_t followBudgetBytes = 0;
  std::function<void()> verifyDirectSource;
  bool sampleFast = false;  // Adapter opts into fractional sampling outside Follow Performance.
};

struct Hooks {
  FrameReader* reader = nullptr;
  InputIdentity* identity = nullptr;
  SlotStore* slots = nullptr;  // fractional sampling only
  RifeFactory rife;            // fractional sampling only
  CancelFn cancelled;
  ProgressFn progress;
  // Optional host checkpoint. Invoked synchronously only on the thread that entered analyse(); solver lanes never
  // invoke it and it stays synchronous and short. If it throws, the first exception is retained,
  // stop is signalled across solver lanes, and the failure surfaces as Status::Failed before any result is
  // interpreted — even when the stage itself already failed; `out` stays untouched. Empty (default): no checkpoints.
  std::function<void()> callerCheckpoint;
};

// On Ok `out` is the complete new result; otherwise it is untouched and `failure` names the refusal. Never throws.
// A host `callerCheckpoint` exception surfaces as Status::Failed ("the host checkpoint failed: ..."), not Cancelled.
Status analyse(const Request& request, Hooks& hooks, Analysis& out, Failure& failure);

}  // namespace shiftloom::ma::perf
