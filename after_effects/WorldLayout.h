#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>

namespace shiftloom::ae {
// AEGP receipts use unsigned rowbytes. SmartFX can supply signed row steps.
// Check both the source address envelope and the expanded float RGBA size.
inline bool validWorld(const void* data, std::int64_t width, std::int64_t height,
                       std::int64_t step, std::size_t pixelBytes) {
  if (!data || width <= 0 || height <= 0 || !pixelBytes || !step ||
      step == (std::numeric_limits<std::int64_t>::min)()) return false;
  const auto limit = static_cast<std::uint64_t>((std::numeric_limits<std::ptrdiff_t>::max)());
  const auto w = static_cast<std::uint64_t>(width);
  const auto rows = static_cast<std::uint64_t>(height);
  const auto stride = static_cast<std::uint64_t>(step < 0 ? -step : step);
  if (w > limit / (4 * sizeof(float)) / rows || w > stride / pixelBytes) return false;
  const auto lastByte = w * pixelBytes - 1;
  if (lastByte > limit || rows - 1 > (limit - lastByte) / stride) return false;
  const auto offset = (rows - 1) * stride;
  const auto base = reinterpret_cast<std::uintptr_t>(data);
  // Packed ARGB has four equally sized, naturally aligned components.
  const auto alignment = pixelBytes / 4;
  if (!alignment || base % alignment || stride % alignment) return false;
  const auto room = (std::numeric_limits<std::uintptr_t>::max)() - base;
  return step < 0 ? base > offset && room >= lastByte : room >= offset + lastByte;
}
}  // namespace shiftloom::ae
