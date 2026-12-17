// Port of src/comp/motion_align/features.rs: independent subject and speech measurement.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "engine/perf/Face.h"

namespace shiftloom::ma::perf {

enum class Priority : std::uint8_t { Face = 0, Lips = 1 };

constexpr std::uint16_t kFlagMissing = 1 << 0;
constexpr std::uint16_t kFlagAmbiguous = 1 << 1;
constexpr std::uint16_t kFlagUnassociated = 1 << 2;
constexpr std::uint16_t kFlagDiscontinuity = 1 << 3;
constexpr std::uint16_t kFlagUnsupportedMask = 1 << 4;
constexpr std::uint16_t kFlagOutside = 1 << 5;
constexpr std::uint16_t kFlagLowDetail = 1 << 6;
constexpr std::uint16_t kFlagMissingCue = 1 << 7;

constexpr std::size_t kGridCells = 81;

struct Raw {
  std::optional<std::array<float, 3>> lipGeom;
  std::optional<std::array<float, 2>> expression;
  std::optional<std::array<float, 5>> head;
  std::optional<float> mouth2;
};

struct Norm {
  std::optional<std::array<float, 3>> lipGeom;
  std::optional<float> change;
  std::optional<std::array<float, 2>> expression;
  std::optional<std::array<float, 5>> head;
};

struct Patch {
  std::array<float, kGridCells> luma{};
  std::array<bool, kGridCells> support{};
};

struct Sample {
  FaceKey key;
  std::uint8_t candidates = 0;
  std::uint16_t flags = 0;
  bool eligible = false;
  std::optional<std::array<float, 2>> center;
  std::optional<float> eye, eye3;
  bool mouthSupported = false;
  std::optional<Raw> raw;
  std::optional<Norm> norm;
  bool derivativeBroken = false;
  std::vector<Patch> grids;    // Target: 4; Source: 36 (feature*9 + shift)
  std::vector<float> maskWeight;  // Target only, 4*81; empty without a mask

  static Sample unavailable(const FaceKey& key);
};

struct PairCost {
  std::optional<float> patch, landmark;
  std::optional<std::array<std::optional<std::array<float, 2>>, 4>> offsets;
  std::array<float, 4> support{};
  std::uint16_t flags = 0;
};

// `mask` is the Target-space Match mask plane at the format size, or null; ignored for Source measurements.
Sample extractSample(const Measurement& m, const std::vector<float>* mask);
void selectSubject(Sample* samples, std::size_t count, const std::int64_t* native);
void normalizeSamples(Sample* samples, std::size_t count, const std::int64_t* native, const Rate& fps);
PairCost scorePair(const Sample& target, const Sample& source, Priority priority);

}  // namespace shiftloom::ma::perf
