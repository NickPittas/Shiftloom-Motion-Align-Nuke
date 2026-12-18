// The one analysis entry point shared by the OFX and AEX adapters and their worker clients. Host-independent: the host
// supplies evaluated full frames, timeline metadata, immutable identity/sample storage, progress and cancellation.
// `progress` and `cancelled` may be called from solver threads: they must be thread-safe and must not call the host.
// `callerCheckpoint` is the opposite: it is invoked synchronously only on the thread that entered analyse().
// Rendering always uses a saved Analysis (and its own Settings), so pending setting edits keep the active result.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "engine/perf/Analysis.h"
#include "engine/perf/Reuse.h"

namespace shiftloom::ma::perf {

// Host-resolved locations of the provisioned pose runtime (People mode; all UTF-8 paths). Nothing is installed.
struct PoseProvision {
  std::string root;     // the Face runtime root (holds ready.json and venv/)
  std::string worker;   // tools/motion_align_pose.py
  std::string lock;     // tools/motion-align-face-lock.txt
  std::string model;    // <data dir>/models/motion-align-pose/e356612/pose_landmarker_full.task
  std::string scratch;  // optional folder for the child's TMP/TEMP/TMPDIR
};

struct Request {
  Settings settings;
  Timeline target, source;  // source frames are the Generated donor input; target sets output timing and placement
  FaceProvision face;       // Follow Performance only
  PoseProvision pose;       // People mode only
  AnalysisCanvas canvas;    // analysis reference grid and per-tick placements; origin 0 with no placements = identity
  std::string expectedOpenCvDir;  // FastPolicyRequest; empty = derived from the bound libraries
  std::uint64_t fastBudgetBytes = ~std::uint64_t(0);  // input planes and solver scratch
  std::uint64_t followBudgetBytes = 0;
  std::function<void()> verifyDirectSource;
  TimingKeyInputs timingKeyInputs;  // host-reread inputs of the v2 timing key (Reuse.h); filled into timingKeySha256
  bool sampleFast = false;  // Adapter opts into fractional sampling outside Follow Performance.
  // Whether the host's pictures are linear light. The analysis then looks at them through the sRGB curve; without it a plain
  // 0..1 scale. The hosts set it in a later task.
  bool linearInput = true;
};

// One live picture for the host to show: the difference of a plate frame and an AI frame as placed, RGB 8 bit, tightly packed rows
// (width * height * 3 bytes), at most 480 pixels wide.
struct LivePicture {
  std::vector<std::uint8_t> rgb;
  std::uint32_t width = 0, height = 0;
  std::int64_t targetFrame = 0, sourceFrame = 0;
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
  // Optional user-visible notices of a successful analysis (People/Custom Mask frames that used General, Automatic using
  // whole Source frames). Invoked synchronously on the analyse() thread just before it returns Ok; texts are final.
  std::function<void(const std::string&)> notice;
  // Optional live picture while the two-pass method works. Called only on the thread that entered analyse(), never after
  // analyse() returned; the result is the same without it. An exception of this hook is swallowed.
  std::function<void(const LivePicture&)> look;
};

// Per-shot Custom Mask absence (plan R4 C7, corrections D6), shared by the Fast path and the Nuke Warp/blend path.
// `maskAbsentRows` holds one 0/1 flag per Target row. A shot whose every row is mask-absent gives `refusal`
// ("Custom Mask: the mask is empty in shot N."); otherwise `warning` carries "Custom Mask: empty on K frames; General used
// there." when K > 0. N is 1-based. Call it only after the shots exist.
struct MaskAbsence {
  std::string refusal, warning;
  std::uint32_t rows = 0;  // K
};
MaskAbsence decideMaskAbsence(const std::vector<Shot>& shots, const std::vector<std::uint8_t>& maskAbsentRows);

// On Ok `out` is the complete new result; otherwise it is untouched and `failure` names the refusal. Never throws.
// A host `callerCheckpoint` exception surfaces as Status::Failed ("the host checkpoint failed: ..."), not Cancelled.
Status analyse(const Request& request, Hooks& hooks, Analysis& out, Failure& failure);

}  // namespace shiftloom::ma::perf
