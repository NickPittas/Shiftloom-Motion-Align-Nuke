#pragma once
#include "engine/perf/Dispatch.h"
#include "nuke/MotionAlignNuke.h"

namespace shiftloom::ma::nuke {
struct UnsettledWorker : HostAcquireError {
  using HostAcquireError::HostAcquireError;
};
struct Clip {
  HostRange display, original;
  bool reformatted = false;
  std::uint64_t nodeEdit = 0;
  Rational rate{};
  std::string file;
  std::uintmax_t bytes = 0;
  std::int64_t modified = 0;
};
Clip snapshotClip(DD::Image::Op &owner, int input);
struct SampleFiles : perf::SlotStore {
  virtual void publish() = 0;
  virtual std::string destination() const = 0;  // the directory the slots are published to
};
struct FollowCapture {
  Clip clips[2];
  HostFrameAcquirer::Probe geometry[2];
  std::uint64_t pixels = 0, rows = 0;
  std::string record, scratch, results;
  std::unique_ptr<SampleFiles> samples;
  void inspect(HostFrameAcquirer &acq);
  std::uint64_t budget() const;
};
struct FollowInputs {
  HostRoleCapture &target;
  HostRoleCapture &source;
  std::vector<FrameMeta> &targetMeta;
  std::vector<FrameMeta> &sourceMeta;
  std::vector<HostFrameAcquirer::MaskFrame> &masks;
};
void solveFollow(FollowCapture &capture, HostFrameAcquirer &acq, FollowInputs inputs, int view, Rational fps,
                 const perf::Settings &settings, const std::function<bool()> &cancel,
                 const std::function<void(double)> &progress);
// Host provisioning shared with the evaluated (E) route; the module folder and data dir are resolved exactly as for Follow.
perf::PoseProvision poseProvision(const std::string &scratch);
perf::FaceProvision faceProvision(const std::string &scratch);
#ifdef SHIFTLOOM_NUKE_REPAIR_RESULTS
std::unique_ptr<SampleFiles> makeSampleFiles(const std::string &results);
perf::RifeFactory siblingRifeFactory();
#endif
void verifyFollowMovies(const RenderJob &job);
void restoreFollow(ViewRecord &record, Rational fps);
// Evaluated-input (E) records: header evaluated-fast-v1 / evaluated-fast-ffmpeg-v1 / evaluated-fast-cuda-v1 / -gimm-v1 / -bim-v1. No movie checks.
bool isEvaluatedFastRecord(const std::string &followRecord);
// The envelope text of one view: header (+ destination line when sampled) + the v2 analysis payload.
std::string evaluatedFastRecord(const ViewRecord &view, const perf::Analysis &analysis, const std::string &destination);
void restoreFast(ViewRecord &record, Rational fps);
// The v2 analysis payload of a restored E view.
bool savedFastAnalysis(const ViewRecord &view, perf::Analysis &analysis);
} // namespace shiftloom::ma::nuke
