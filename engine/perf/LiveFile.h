// Live picture file for the host panels: a 24 bit BMP followed by a 48 byte caption trailer that image readers ignore.
// The write goes through a temporary file and a rename, so a reader never sees a half-written picture.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include "engine/perf/Dispatch.h"

namespace shiftloom::ma::perf {

// Bytes of the caption trailer after the pixels: "Plate <target> - AI <source>", space padded.
constexpr std::size_t kLiveTrailerBytes = 48;

// Appends the low `bytes` bytes of `value`, least significant first.
inline void liveAppendLe(std::string& out, std::uint64_t value, int bytes) {
  for (int i = 0; i < bytes; ++i) out.push_back(static_cast<char>((value >> (8 * i)) & 0xFFu));
}

inline std::filesystem::path liveTempPath(const std::filesystem::path& path) {
  std::filesystem::path tmp = path;
  tmp += ".tmp";
  return tmp;
}

// The complete file bytes, or an empty string when the picture is unusable (empty or over 4096 pixels per side, or the
// pixel buffer does not match its size).
inline std::string liveBmp(const LivePicture& p) {
  constexpr std::uint32_t kMaxSide = 4096;
  if (p.width == 0 || p.height == 0 || p.width > kMaxSide || p.height > kMaxSide) return {};
  const std::size_t rowStride = static_cast<std::size_t>(p.width) * 3;
  if (p.rgb.size() != rowStride * p.height) return {};

  const std::size_t rowBytes = (rowStride + 3) / 4 * 4;  // rows padded to a multiple of 4
  const std::size_t pixelBytes = rowBytes * p.height;
  const std::size_t headerBytes = 54;

  std::string out;
  out.reserve(headerBytes + pixelBytes + kLiveTrailerBytes);
  // BITMAPFILEHEADER
  out += "BM";
  liveAppendLe(out, headerBytes + pixelBytes, 4);  // bfSize
  liveAppendLe(out, 0, 4);                         // reserved
  liveAppendLe(out, headerBytes, 4);               // bfOffBits
  // BITMAPINFOHEADER
  liveAppendLe(out, 40, 4);                        // biSize
  liveAppendLe(out, p.width, 4);                   // biWidth
  liveAppendLe(out, p.height, 4);                  // biHeight, positive: bottom-up rows
  liveAppendLe(out, 1, 2);                         // biPlanes
  liveAppendLe(out, 24, 2);                        // biBitCount
  liveAppendLe(out, 0, 4);                         // biCompression, BI_RGB
  liveAppendLe(out, pixelBytes, 4);                // biSizeImage
  liveAppendLe(out, 0, 4);                         // biXPelsPerMeter
  liveAppendLe(out, 0, 4);                         // biYPelsPerMeter
  liveAppendLe(out, 0, 4);                         // biClrUsed
  liveAppendLe(out, 0, 4);                         // biClrImportant

  // Pixels: the last picture row first, BGR order, zero padding to a multiple of 4.
  for (std::uint32_t row = 0; row < p.height; ++row) {
    const std::size_t source = static_cast<std::size_t>(p.height - 1 - row) * rowStride;
    for (std::uint32_t x = 0; x < p.width; ++x) {
      const std::size_t i = source + static_cast<std::size_t>(x) * 3;
      out.push_back(static_cast<char>(p.rgb[i + 2]));
      out.push_back(static_cast<char>(p.rgb[i + 1]));
      out.push_back(static_cast<char>(p.rgb[i]));
    }
    out.append(rowBytes - rowStride, '\0');
  }

  // Caption trailer: resize cuts a long caption and pads a short one with spaces.
  std::string caption = "Plate " + std::to_string(p.targetFrame) + " - AI " + std::to_string(p.sourceFrame);
  caption.resize(kLiveTrailerBytes, ' ');
  out += caption;
  return out;
}

// Replaces `path` with the picture: writes `path` + ".tmp", then renames it over `path`. Returns false on any failure
// and removes the temporary file. Never throws.
inline bool writeLiveFile(const LivePicture& p, const std::filesystem::path& path) noexcept {
  std::filesystem::path tmp;
  try {
    if (path.empty()) return false;
    const std::string bytes = liveBmp(p);
    if (bytes.empty()) return false;

    tmp = liveTempPath(path);
    std::error_code ec;
    {
      std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
      out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
      out.close();
      if (!out) {
        std::filesystem::remove(tmp, ec);
        return false;
      }
    }

    std::filesystem::rename(tmp, path, ec);  // replaces an existing file
    if (ec) {
      std::filesystem::remove(tmp, ec);
      return false;
    }
    return true;
  } catch (...) {
    std::error_code ec;
    if (!tmp.empty()) std::filesystem::remove(tmp, ec);
    return false;
  }
}

// Removes `path` and its ".tmp" twin. Missing files are not an error. Never throws.
inline void removeLiveFile(const std::filesystem::path& path) noexcept {
  try {
    if (path.empty()) return;
    std::error_code ec;
    std::filesystem::remove(path, ec);
    std::filesystem::remove(liveTempPath(path), ec);
  } catch (...) {
  }
}

}  // namespace shiftloom::ma::perf
