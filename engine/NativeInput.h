// Bounded native-frame storage and reads (plan R6 sec. 8.2 / T08).
//
// A native frame file holds one full-format frame as little-endian interleaved
// RGBA32F, rows bottom-to-top in host coordinates (row 0 = format y), columns
// left-to-right; exactly 16*w*h bytes. Reads address absolute host
// coordinates, are limited to kMaxChunkPixels per call and use checked 64-bit
// offset arithmetic.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>

#include "engine/ContentIdentity.h"

namespace shiftloom::ma {

constexpr std::size_t kMaxChunkPixels = 1024;

// Cooperative cancellation shared by every long loop (set from signal handlers).
std::atomic<bool>& cancelFlag();
struct Cancelled {};
void throwIfCancelled();  // throws Cancelled

std::uint64_t checkedMul(std::uint64_t a, std::uint64_t b);
std::uint64_t checkedAdd(std::uint64_t a, std::uint64_t b);
// Exact byte length of a native frame file for this format (checked).
std::uint64_t nativeFrameBytes(std::int64_t width, std::int64_t height);

class NativeFrameReader {
public:
  // Opens `file` and requires its length to equal 16*w*h exactly.
  NativeFrameReader(const std::filesystem::path& file, const FrameMeta& meta);

  // Reads `pixels` (<= kMaxChunkPixels) pixels of host row `y` starting at host
  // column `x` into out[16*pixels].
  void readChunk(std::int64_t x, std::int64_t y, std::size_t pixels, std::uint8_t* out);

  using RowCallback = std::function<void(std::int64_t y, std::int64_t x, const std::uint8_t* rgbaLE, std::size_t pixels)>;
  // Visits the half-open absolute region [l,r) x [b,t): rows bottom-to-top,
  // each row in ordered chunks of at most kMaxChunkPixels pixels.
  void readRegion(std::int64_t l, std::int64_t b, std::int64_t r, std::int64_t t, const RowCallback& cb);

private:
  std::ifstream in_;
  std::filesystem::path path_;
  std::int64_t fx_, fy_, w_, h_;
};

class NativeFrameWriter {
public:
  NativeFrameWriter(const std::filesystem::path& file, std::int64_t width, std::int64_t height);
  void write(const void* data, std::size_t bytes);  // sequential
  void finish();  // verifies the exact length, flushes and closes

private:
  std::ofstream out_;
  std::filesystem::path path_;
  std::uint64_t expected_;
  std::uint64_t written_ = 0;
};

// Streaming SHA-256 of a whole file.
Digest hashFile(const std::filesystem::path& file);

}  // namespace shiftloom::ma
