#pragma once
#include <DDImage/Memory.h>
#include <algorithm>
#include <atomic>
#include <cstdint>

namespace shiftloom::ma::nuke {
// All native analyses in this module share one nonblocking permit.
class CapturePermit {
  inline static std::atomic_flag busy = ATOMIC_FLAG_INIT;
  const bool held = !busy.test_and_set();

public:
  CapturePermit() = default;
  CapturePermit(const CapturePermit &) = delete;
  CapturePermit &operator=(const CapturePermit &) = delete;
  explicit operator bool() const { return held; }
  ~CapturePermit() {
    if (held)
      busy.clear();
  }
};

inline std::uint64_t analysisAllowance() {
  using DD::Image::Memory;
  const std::uint64_t cap = Memory::max_usage(), used = Memory::current_usage();
  return std::min<std::uint64_t>({Memory::total_ram_64() / 8, 1ULL << 30, cap > used ? (cap - used) / 2 : 0});
}
} // namespace shiftloom::ma::nuke
