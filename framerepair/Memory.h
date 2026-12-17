// Host-side free memory sampling for the RIFE reserve checks. No fallback: a
// missing or ambiguous reading is reported as unmeasurable.
#pragma once

#include <cstdint>
#include <string>

namespace shiftloom::fr {

struct MemoryReading {
  bool measured = false;
  std::uint64_t bytes = 0;
  std::string reason;  // why there is no reading
};

// Per-action reservation, exclusive of the worker's independent admission.
class RepairMemory {
 public:
  explicit RepairMemory(std::uint64_t count, std::uint64_t ceiling = 2ull << 30, std::uint64_t (*live)() = nullptr);
  void admit(std::uint32_t width, std::uint32_t height, std::uint32_t proxy,
             bool solving, bool ffmpeg, std::uint64_t returned, std::uint64_t extra) const;
  void publish(std::uint32_t width, std::uint32_t height, std::uint64_t receipt) const;
  void retain(std::uint64_t bytes);
 private:
  std::uint64_t remaining_, initial_;
  std::uint64_t (*live_)();
  std::uint64_t available() const;
};

MemoryReading availableRam();  // MemAvailable / ullAvailPhys
MemoryReading freeVram();      // NVML, only for one unambiguous device

}  // namespace shiftloom::fr
