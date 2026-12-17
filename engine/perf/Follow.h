#pragma once
#include "bridge/ShiftloomEngine.h"
#include "engine/perf/Timing.h"
#include <exception>

namespace shiftloom::ma::perf {
class Follow {
public:
  Follow(const Inputs &, const Timeline &, const Timeline &, const CancelFn &);
  ~Follow();
  Follow(const Follow &) = delete;
  Follow &operator=(const Follow &) = delete;
  void push(const FaceKey &, size_t, const Measurement *,
            const std::vector<float> *);
  void solve(const Inputs &, const PerformanceOptions &,
             std::vector<Decision> &, std::vector<ResolvedSample> &,
             const std::function<void(float)> &);

private:
  SlFollow job{};
  void *state = nullptr;
  uint8_t error[1024]{};
  std::exception_ptr failure;
  CancelFn cancel;
  std::function<void(float)> progress;
  std::vector<Decision> *decisions = nullptr;
  std::vector<ResolvedSample> *samples = nullptr;
  void check(uint8_t);
  static uint8_t poll(void *, float) noexcept;
  static uint8_t receive(void *, const SlDecision *) noexcept;
};
} // namespace shiftloom::ma::perf
