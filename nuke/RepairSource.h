#pragma once
#include "framerepair/FrameRepair.h"
#include "nuke/MotionAlignNuke.h"

namespace shiftloom::ma::nuke {

// Owned by a single execute() invocation. Only identities survive a read.
class RepairSource final : public fr::Source {
public:
  RepairSource(DD::Image::Op *owner, int view, int first, Rational fps, std::uint64_t revision, fr::Job &job);
  std::size_t count() override { return evidence_.size(); }
  fr::SourceTime time() const override { return {probe_.range.first, fps_.num, fps_.den, revision_}; }
  fr::Frame read(std::size_t ordinal, const fr::Admit &admit) override;
  Digest digest(std::size_t ordinal, const fr::Frame &) override;
  void verify();
  const AcquiredFrame &evidence(size_t index) const { return evidence_.at(index); }
  fr::RepairMemory &budget() { return *budget_; }

private:
  HostFrameRequest request(std::size_t ordinal);
  void check(const FrameMeta &meta);
  fr::Job &job_;
  HostFrameAcquirer reader_;
  int view_;
  Rational fps_;
  std::uint64_t revision_;
  HostFrameAcquirer::Probe probe_;
  std::string channels_;
  std::vector<AcquiredFrame> evidence_;
  std::unique_ptr<fr::RepairMemory> budget_;
};
} // namespace shiftloom::ma::nuke
