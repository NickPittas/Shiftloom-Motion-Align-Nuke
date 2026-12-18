// Motion Align performance port (plan R3.1 T13): host-independent types shared by every file under engine/perf/.
// Rasters are interleaved RGBA32F, TOP ROW FIRST, covering one data window placed on a format grid (the app's convention).
// Hosts convert bottom-up buffers exactly once when they build a Picture and once when they consume an output.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "engine/ContentIdentity.h"

namespace shiftloom::ma::perf {

enum class Alpha : std::uint8_t { None = 0, Straight = 1, Premultiplied = 2 };
enum class Role : std::uint8_t { Target = 0, Source = 1, Mask = 2 };

struct Rate {
  std::int64_t num = 0, den = 1;
  bool operator==(const Rate& o) const { return num == o.num && den == o.den; }
  bool operator!=(const Rate& o) const { return !(*this == o); }
};

// One evaluated host picture. originX/originY place data pixel (0,0) on the format grid (top-down).
struct Picture {
  std::vector<float> rgba;  // width*height*4
  std::uint32_t width = 0, height = 0;
  std::int64_t originX = 0, originY = 0;
  std::uint32_t formatWidth = 0, formatHeight = 0;
  Alpha alpha = Alpha::Straight;
  bool scalarMask = false;  // Match mask only: the routed single channel (rgba[..+0]) is the coverage

  bool isFormatGrid() const { return originX == 0 && originY == 0 && width == formatWidth && height == formatHeight; }
  bool wellFormed() const {
    return width > 0 && height > 0 && formatWidth > 0 && formatHeight > 0 &&
           rgba.size() == static_cast<std::size_t>(width) * height * 4;
  }
};

enum class Status : std::uint8_t { Ok = 0, Cancelled, InvalidInput, Failed };
struct Failure {
  Status status = Status::Ok;
  std::string message;
  bool workerExitUnconfirmed = false;
};

// Thrown inside engine/perf only; the public entry points (Dispatch.h) turn it into a Failure.
struct Error : std::runtime_error {
  Error(Status s, const std::string& m) : std::runtime_error(m), status(s) {}
  Status status;
};
[[noreturn]] inline void refuse(const std::string& m) { throw Error(Status::InvalidInput, m); }
[[noreturn]] inline void broke(const std::string& m) { throw Error(Status::Failed, m); }
[[noreturn]] inline void cancelledError() { throw Error(Status::Cancelled, "cancelled"); }

using CancelFn = std::function<bool()>;
inline bool isCancelled(const CancelFn& c) { return c && c(); }
inline void checkCancel(const CancelFn& c) {
  if (isCancelled(c)) cancelledError();
}

enum class Stage : std::uint8_t { Opening = 0, Reading, Solving };
using ProgressFn = std::function<void(Stage, float)>;

// The host supplies full evaluated frames. `frame` is the role's own graph/clip frame number. false + `error` on failure.
class FrameReader {
 public:
  virtual ~FrameReader() = default;
  virtual bool read(Role role, std::int64_t frame, Picture& out, std::string& error) = 0;
};

// Immutable input identity, bound by the host to the result store (plan S-2/M-3).
class InputIdentity {
 public:
  virtual ~InputIdentity() = default;
  // Analysis: every full evaluated frame the result depends on.
  virtual bool record(Role role, std::int64_t frame, const Picture& picture, std::string& error) = 0;
  // true: record() of a Target or Source frame may run on another thread, one call at a time, while the next frame is read.
  virtual bool recordsAside() const { return false; }
  // Render: whether the full frame still matches what record() saw.
  virtual bool verify(Role role, std::int64_t frame, const Picture& picture) = 0;
};

// Immutable storage of synthesized samples (RGBA32F little-endian, top-down), keyed by slot index.
class SlotStore {
 public:
  virtual ~SlotStore() = default;
  // Bounded destination capacity preflight: whether the destination can still hold `bytes`. false with a named
  // `error`: "unavailable" when the bound cannot be inspected, "insufficient" when the bytes would exceed it.
  virtual bool reserve(std::uint64_t bytes, std::string& error) = 0;
  virtual bool put(std::uint32_t slot, const std::uint8_t* bytes, std::size_t size, std::string& error) = 0;
  virtual bool get(std::uint32_t slot, std::vector<std::uint8_t>& bytes, std::string& error) = 0;
};

inline std::string sha256Hex(const void* data, std::size_t size) {
  Sha256 sha;
  sha.update(data, size);
  return toHex(sha.finish());
}

}  // namespace shiftloom::ma::perf
