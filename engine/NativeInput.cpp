#include "engine/NativeInput.h"

#include <limits>
#include <stdexcept>
#include <vector>

namespace shiftloom::ma {

namespace fs = std::filesystem;

std::atomic<bool>& cancelFlag() {
  static std::atomic<bool> flag{false};
  return flag;
}

void throwIfCancelled() {
  if (cancelFlag().load(std::memory_order_relaxed)) throw Cancelled{};
}

std::uint64_t checkedMul(std::uint64_t a, std::uint64_t b) {
  if (a != 0 && b > std::numeric_limits<std::uint64_t>::max() / a)
    throw std::runtime_error("size arithmetic overflow");
  return a * b;
}

std::uint64_t checkedAdd(std::uint64_t a, std::uint64_t b) {
  if (b > std::numeric_limits<std::uint64_t>::max() - a) throw std::runtime_error("size arithmetic overflow");
  return a + b;
}

std::uint64_t nativeFrameBytes(std::int64_t width, std::int64_t height) {
  if (width <= 0 || height <= 0) throw std::runtime_error("native frame size must be positive");
  std::uint64_t bytes = checkedMul(checkedMul(static_cast<std::uint64_t>(width), static_cast<std::uint64_t>(height)),
                                   kBytesPerNativePixel);
  if (bytes > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))
    throw std::runtime_error("native frame exceeds addressable file size");
  return bytes;
}

NativeFrameReader::NativeFrameReader(const fs::path& file, const FrameMeta& meta)
    : path_(file), fx_(meta.format[0]), fy_(meta.format[1]), w_(meta.format[2]), h_(meta.format[3]) {
  const std::uint64_t expected = nativeFrameBytes(w_, h_);
  std::error_code ec;
  if (!fs::is_regular_file(file, ec)) throw std::runtime_error("native frame is not a regular file: " + file.u8string());
  const std::uint64_t actual = fs::file_size(file, ec);
  if (ec) throw std::runtime_error("cannot stat native frame: " + file.u8string());
  if (actual != expected) throw std::runtime_error("native frame has wrong length: " + file.u8string());
  in_.open(file, std::ios::binary);
  if (!in_) throw std::runtime_error("cannot open native frame: " + file.u8string());
}

void NativeFrameReader::readChunk(std::int64_t x, std::int64_t y, std::size_t pixels, std::uint8_t* out) {
  if (pixels == 0 || pixels > kMaxChunkPixels) throw std::runtime_error("native read exceeds chunk cap");
  if (y < fy_ || y >= fy_ + h_ || x < fx_ || x + static_cast<std::int64_t>(pixels) > fx_ + w_)
    throw std::runtime_error("native read outside frame format");
  const std::uint64_t row = static_cast<std::uint64_t>(y - fy_);
  const std::uint64_t col = static_cast<std::uint64_t>(x - fx_);
  const std::uint64_t index = checkedAdd(checkedMul(row, static_cast<std::uint64_t>(w_)), col);
  const std::uint64_t offset = checkedMul(index, kBytesPerNativePixel);
  const std::uint64_t bytes = checkedMul(pixels, kBytesPerNativePixel);
  if (checkedAdd(offset, bytes) > nativeFrameBytes(w_, h_)) throw std::runtime_error("native read beyond file length");
  in_.clear();
  in_.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
  in_.read(reinterpret_cast<char*>(out), static_cast<std::streamsize>(bytes));
  if (!in_ || static_cast<std::uint64_t>(in_.gcount()) != bytes)
    throw std::runtime_error("truncated native frame: " + path_.u8string());
}

void NativeFrameReader::readRegion(std::int64_t l, std::int64_t b, std::int64_t r, std::int64_t t, const RowCallback& cb) {
  if (l > r || b > t || l < fx_ || r > fx_ + w_ || b < fy_ || t > fy_ + h_)
    throw std::runtime_error("native region outside frame format");
  std::vector<std::uint8_t> buf(kMaxChunkPixels * kBytesPerNativePixel);
  for (std::int64_t y = b; y < t; ++y) {
    for (std::int64_t x = l; x < r;) {
      throwIfCancelled();
      const std::size_t n = static_cast<std::size_t>(std::min<std::int64_t>(static_cast<std::int64_t>(kMaxChunkPixels), r - x));
      readChunk(x, y, n, buf.data());
      cb(y, x, buf.data(), n);
      x += static_cast<std::int64_t>(n);
    }
  }
}

NativeFrameWriter::NativeFrameWriter(const fs::path& file, std::int64_t width, std::int64_t height)
    : path_(file), expected_(nativeFrameBytes(width, height)) {
  out_.open(file, std::ios::binary | std::ios::trunc);
  if (!out_) throw std::runtime_error("cannot create native frame: " + file.u8string());
}

void NativeFrameWriter::write(const void* data, std::size_t bytes) {
  written_ = checkedAdd(written_, bytes);
  if (written_ > expected_) throw std::runtime_error("native frame write exceeds its length");
  out_.write(static_cast<const char*>(data), static_cast<std::streamsize>(bytes));
  if (!out_) throw std::runtime_error("write failed (disk full?): " + path_.u8string());
}

void NativeFrameWriter::finish() {
  if (written_ != expected_) throw std::runtime_error("native frame incomplete: " + path_.u8string());
  out_.flush();
  if (!out_) throw std::runtime_error("flush failed: " + path_.u8string());
  out_.close();
  if (out_.fail()) throw std::runtime_error("close failed: " + path_.u8string());
}

Digest hashFile(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  if (!in) throw std::runtime_error("cannot open file for hashing: " + file.u8string());
  Sha256 sha;
  std::vector<char> buf(1 << 20);
  while (in) {
    throwIfCancelled();
    in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
    const std::streamsize n = in.gcount();
    if (n > 0) sha.update(buf.data(), static_cast<std::size_t>(n));
  }
  if (!in.eof()) throw std::runtime_error("read error while hashing: " + file.u8string());
  return sha.finish();
}

}  // namespace shiftloom::ma
