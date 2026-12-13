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

MemoryReading availableRam();  // MemAvailable / ullAvailPhys
MemoryReading freeVram();      // NVML, only for one unambiguous device

}  // namespace shiftloom::fr
