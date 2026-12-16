#pragma once
#include <DDImage/Memory.h>
#include <DDImage/Op.h>
#include <DDImage/Knob.h>
#include <stdexcept>
#include <string>
#include <algorithm>
#include <atomic>
#include <cstdint>

namespace shiftloom::ma::nuke {
// Read only during main-thread setup and completion. Node lifetime and
// generation checks separately reject a detached or reopened document.
struct JobScript {
  std::uintptr_t rootId{};
  std::string name;

  static JobScript capture(DD::Image::Op &owner) {
    auto *root = owner.rootOp();
    auto *field = root ? root->knob("name") : nullptr;
    if (!field)
      throw std::runtime_error("Cannot identify the current Nuke script.");
    const char *path = field->get_text();
    return {reinterpret_cast<std::uintptr_t>(root), path ? path : ""};
  }

  void requireCurrent(DD::Image::Op &owner) const {
    const auto now = capture(owner);
    // First save gives an untitled script a name without switching projects.
    if (rootId != now.rootId || (!name.empty() && name != "Root" && name != now.name))
      throw std::runtime_error("Script changed during processing. Previous result unchanged.");
  }
};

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

inline std::uint64_t analysisAllowance(std::uint64_t ceiling) {
  using DD::Image::Memory;
  const std::uint64_t cap = Memory::max_usage(), used = Memory::current_usage();
  return std::min<std::uint64_t>({Memory::total_ram_64() / 8, ceiling, cap > used ? (cap - used) / 2 : 0});
}
inline std::uint64_t analysisAllowance() { return analysisAllowance(1ULL << 30); }
} // namespace shiftloom::ma::nuke
