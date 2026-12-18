// Portable MA1E content identity (plan R6 sec. 3 / 8.7). T08.
//
// A frame identity (record version 2) is SHA-256 over a versioned canonical
// record: fixed-width signed little-endian integers (timing as reduced
// rational pairs), length-prefixed UTF-8 names, an explicit channel presence
// mask and the presented float32 bit patterns of EVERY present channel at
// EVERY full-format coordinate (row-major, rows bottom-to-top in host
// coordinates, columns left-to-right, R,G,B,A order). Pixels outside
// bbox ∩ format hash as +0 whatever the supplied bytes hold; the full reported
// bbox (overhang included) is part of the metadata. File names, host topology
// and JSON formatting never enter the hash.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace shiftloom::ma {

using Digest = std::array<std::uint8_t, 32>;

std::string toHex(const Digest& digest);

class Sha256 {
public:
  Sha256();
  void update(const void* data, std::size_t size);
  Digest finish();

private:
  void blocks(const std::uint8_t* chunk, std::size_t count);  // count blocks of 64 bytes
  void block(const std::uint8_t* chunk);
  std::uint32_t h_[8];
  std::uint8_t buf_[64];
  std::uint64_t total_;
  std::size_t fill_;
};

struct Rational {
  std::int64_t num = 1;
  std::int64_t den = 1;
};

// Complete per-frame context ("meta" in the package/descriptor JSON).
struct FrameMeta {
  std::string role;  // "target" or "source"
  std::int64_t frame = 0;
  std::int64_t rangeFirst = 0;  // inclusive
  std::int64_t rangeLast = 0;   // inclusive
  // Reduced rationals. time/timeOrigin: seconds, signed num, den>0, zero=[0,1].
  // fps: frames/second, positive. Independent per role; never recomputed.
  Rational time;
  Rational timeOrigin;
  Rational fps;
  Rational par;                 // reduced, positive
  std::string view;             // actual host view name (UTF-8)
  Rational proxy[2];            // both 1/1 in the canonical package
  std::int64_t format[4] = {0, 0, 0, 0};  // x, y, w, h
  std::int64_t bbox[4] = {0, 0, 0, 0};    // l, b, r, t half-open
  std::string channels;                   // "RGB" or "RGBA"
};

// Throws std::runtime_error naming the offending field.
void validateMeta(const FrameMeta& meta);

constexpr std::size_t kBytesPerNativePixel = 16;  // RGBA32F

class FrameIdentity {
public:
  explicit FrameIdentity(const FrameMeta& meta);
  ~FrameIdentity();
  FrameIdentity(const FrameIdentity&) = delete;
  FrameIdentity& operator=(const FrameIdentity&) = delete;
  // Hash backend of THIS instance, fixed at construction before any byte is hashed: "af_alg-sha256" (Linux kernel crypto
  // socket) or "scalar-sha256" (portable software SHA-256). Both give the identical canonical digest. Telemetry only.
  const char* backendName() const noexcept;
  // Streams the FULL-FORMAT raster (w*h pixels in host order); chunks may cross
  // scanlines. `rgbaLE` holds `pixels` interleaved little-endian RGBA32F pixels
  // (16 bytes each). Bytes outside bbox ∩ format are replaced by +0; the A lane
  // is omitted from the digest when alpha is absent.
  void addPixels(const std::uint8_t* rgbaLE, std::size_t pixels);
  // Throws unless exactly the bbox pixel count was supplied.
  Digest finish();

private:
  struct Accel;  // Linux AF_ALG streaming sha256 (defined in the .cpp; absent elsewhere)
  void feed(const void* data, std::size_t size);
  void zeros(std::uint64_t pixels);
  void verbatim(const std::uint8_t* rgbaLE, std::uint64_t pixels);
  Sha256 sha_;  // scalar backend (unused once accel_ owns the stream)
  std::unique_ptr<Accel> accel_;
  bool hasAlpha_;
  std::uint64_t expected_;
  std::uint64_t seen_ = 0;
  std::int64_t fx_, fy_, w_, h_;
  std::int64_t l_, b_, r_, t_;  // bbox
  std::int64_t col_ = 0, row_ = 0;  // cursor inside the format
};

// Sequence digest over ordered frame identities with role/count framing.
Digest sequenceDigest(const std::string& role, const std::vector<Digest>& frames);

}  // namespace shiftloom::ma
