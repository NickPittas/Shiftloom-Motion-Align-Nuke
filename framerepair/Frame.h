// Frame Repair core (R3.1 F-1..F-3): shared picture, error and job types.
//
// A Picture is a row-major interleaved RGBA float32 raster, rows TOP to
// BOTTOM (the Shiftloom app's order). Hosts whose native rows run bottom-up
// flip before handing frames in and flip results back: the cut series and the
// FFmpeg motion search are not orientation-neutral.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

#include "engine/ContentIdentity.h"

namespace shiftloom::fr {

using Digest = ::shiftloom::ma::Digest;

struct Image {
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  std::vector<std::array<float, 4>> data;

  Image() = default;
  Image(std::uint32_t w, std::uint32_t h)
      : width(w), height(h), data(static_cast<std::size_t>(w) * h, std::array<float, 4>{0.f, 0.f, 0.f, 0.f}) {}
  bool empty() const { return width == 0 || height == 0; }
};

enum class AlphaState : std::uint8_t { None, Straight, Premultiplied };

// Where the picture sits: the full format and the data window origin.
struct Placement {
  std::uint32_t formatWidth = 0;
  std::uint32_t formatHeight = 0;
  std::int64_t originX = 0;
  std::int64_t originY = 0;
  bool operator==(const Placement& o) const {
    return formatWidth == o.formatWidth && formatHeight == o.formatHeight && originX == o.originX &&
           originY == o.originY;
  }
  bool operator!=(const Placement& o) const { return !(*this == o); }
};

// One stored frame exactly as the host evaluated it.
struct Frame {
  Image image;
  AlphaState alpha = AlphaState::Straight;
  Placement placement;
};

enum class ErrorKind {
  Input,      // the request or the frames cannot be used
  Engine,     // the engine is unavailable, refused or failed
  Sink,       // the host's staging refused a result
  Cancelled,  // the job was cancelled
};

class Error : public std::runtime_error {
public:
  Error(ErrorKind kind, const std::string& message) : std::runtime_error(message), kind_(kind) {}
  ErrorKind kind() const { return kind_; }

private:
  ErrorKind kind_;
};

using CancelFn = std::function<bool()>;

// Host job context. Both calls are made only on the thread that called
// analyse() / generate(), never from a worker thread.
class Job {
public:
  virtual ~Job() = default;
  virtual bool cancelled() = 0;
  // stage is "analysing" (frames) or "interpolating" (requested frames).
  virtual void progress(const char* stage, std::size_t done, std::size_t total) = 0;
};

// Host frame access over the usable range: ordinals 0..count()-1.
struct SourceTime {
  std::int64_t first, numerator, denominator;
  std::uint64_t revision;
};

using Admit = std::function<void(std::uint32_t,std::uint32_t,std::uint64_t)>;
class Source {
public:
  virtual ~Source() = default;
  virtual std::size_t count() = 0;
  virtual SourceTime time() const = 0;
  // The full frame at `ordinal`; throws on a read failure.
  virtual Frame read(std::size_t ordinal, const Admit& admit) = 0;
  // The host's saved-result identity digest (S-2, engine/ContentIdentity) of
  // exactly the frame just returned by read(ordinal).
  virtual Digest digest(std::size_t ordinal, const Frame& frame) = 0;
};

}  // namespace shiftloom::fr
