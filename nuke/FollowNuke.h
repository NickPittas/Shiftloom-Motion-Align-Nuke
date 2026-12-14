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
void verifyFollowMovies(const RenderJob &job);
void restoreFollow(ViewRecord &record, Rational fps);
} // namespace shiftloom::ma::nuke
