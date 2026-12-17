// Port of src/comp/motion_align/timing.rs: the whole-Source timing solve and the separate fractional output map.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "engine/perf/Shots.h"

namespace shiftloom::ma::perf {

// One manual matching pair: a Target frame directed onto an addressable Source frame.
struct Anchor {
  std::int64_t target = 0, source = 0;
};

enum class Sampling : std::uint8_t { Whole = 0, RifeCpu = 1, RifeCuda = 2, Ffmpeg = 3, Gimm = 4, Bim = 5 };

struct PerformanceOptions {
  Priority priority = Priority::Face;
  std::vector<Anchor> anchors;  // enabled pairs only
  std::optional<std::int64_t> holdAfter;  // last active Target frame, inclusive
  Sampling sampling = Sampling::Whole;
};

enum class RowStatus : std::uint8_t { Manual = 0, Strict = 1, Approximate = 2, Unresolved = 3 };

struct Channel {
  std::optional<std::uint32_t> fwdWinner, fwdRunner, revWinner, revRunner;
  std::optional<float> gapFwd, gapRev;
};

struct Decision {
  std::int64_t graph = 0;
  std::uint32_t shot = 0;
  double phase = 0.0;
  std::uint32_t donor = 0;
  std::int64_t native = 0;
  std::int64_t frame = 0;
  std::optional<float> patch, landmark;
  std::optional<std::array<std::optional<std::array<float, 2>>, 4>> offsets;
  std::array<float, 4> support{};
  std::uint16_t flags = 0;
  Channel patchChannel, landmarkChannel;
  RowStatus status = RowStatus::Unresolved;
  bool anchor = false, conflict = false, cadence = false, clamped = false, hold = false;
};

enum class SampleOpKind : std::uint8_t { Direct = 0, Between = 1, Hold = 2 };
struct SampleOp {
  SampleOpKind kind = SampleOpKind::Direct;
  std::uint32_t a = 0;  // Direct: donor; Between: lo; Hold: active row
  std::uint32_t b = 0;  // Between: hi
  double fraction = 0.0;
};

enum class SampleReason : std::uint8_t { Manual = 0, Strict, Singleton, ShotEdge, ActiveEnd, Refined, Protected, Unresolved, Held,
                                    MeasuredRepeat = 9, GapScored = 10 };  // 9 and 10 are valid only in v2 records
enum class Protect : std::uint8_t { None = 0, NoAssociation, NoPriorityEvidence, NoAdjacency, NoCost, Veto, NotNeighbour,
                                 MeasuredRepeat = 7 };  // 7 is valid only in v2 records

struct ResolvedSample {
  double phase = 0.0;
  std::uint32_t shot = 0;
  SampleOp op;
  SampleReason reason = SampleReason::Unresolved;
  Protect protect = Protect::None;
  bool constrained = false;
};

// Exactly one decision per Target row, or a named refusal. Selects and normalizes `inputs` samples per shot.
std::vector<Decision> solveTiming(Inputs& inputs, const PerformanceOptions& options, const CancelFn& cancelled,
                                  const std::function<void(float)>& progress);
// Refines a completed solve into one output sample per Target row; never re-solves. Call only for RIFE sampling.
std::vector<ResolvedSample> resolveSamples(const Inputs& inputs, const std::vector<Decision>& decisions,
                                           const PerformanceOptions& options, const CancelFn& cancelled);

}  // namespace shiftloom::ma::perf
