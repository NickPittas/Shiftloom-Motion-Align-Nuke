// Analysis modes, the shared analysis canvas and the bounded per-shot timing report (data only; plan R4 C1, C2, C5, C9).
// The canvas is the reference grid analysis compares on: AE composition ticks or the evaluated Nuke Target format. It
// never reaches output pixels; rendering keeps native pictures and native donor times.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "engine/perf/Common.h"

namespace shiftloom::ma::perf {

// The five engine modes, in dropdown order. The native "Use saved settings" display of a legacy instance is a UI-only
// sentinel owned by the hosts: it never enters this enum, a record or a key.
enum class AnalysisMode : std::uint8_t { General = 0, People = 1, Face = 2, Lips = 3, CustomMask = 4 };
enum class MaskChannel : std::uint8_t { Alpha = 0, Luma = 1 };

// canvas = [a b; c d] * p + t, p = role-native pixel coords (top-left origin, y down, pixel centre = x + 0.5, y + 0.5).
struct Affine2 {
  double a = 1, b = 0, c = 0, d = 1, tx = 0, ty = 0;
};

// Convex canvas-space clip, n <= 8; n = 0 means the whole canvas rectangle.
struct ClipPoly {
  std::uint8_t n = 0;
  double x[8]{}, y[8]{};
};

struct Placement {
  Affine2 m;
  ClipPoly clip;
};

constexpr std::uint8_t kCanvasOriginLegacy = 0, kCanvasOriginNuke = 1, kCanvasOriginAe = 2;

struct AnalysisCanvas {
  std::uint32_t width = 0, height = 0;
  Rate par{1, 1};
  Rate tick{0, 1};
  std::vector<Placement> target;         // one per Target row (tick)
  std::vector<Placement> source;         // one per Target row: the Source layer placement AT THAT TICK
  std::vector<Placement> mask;           // one per Target row, Custom Mask only
  std::vector<Placement> sourceNominal;  // one per donor: placement at its own nominal tick (initial FastSolve proxy only)
  std::uint8_t origin = kCanvasOriginLegacy;  // 0 legacy/identity, 1 Nuke evaluated, 2 AE comp
};

// Canvas px box of cov >= 0.5 (x1/y1 exclusive); empty when x1 <= x0 or y1 <= y0.
struct SupportBox {
  std::int32_t x0 = 0, y0 = 0, x1 = 0, y1 = 0;
};

// A refined row that differs from its prior (D8): reported, never silent.
struct RowChange {
  std::uint32_t row = 0;
  double prior = 0, value = 0, margin = 0;
};

// People proof for a printed row (D7): detected areas and the kept (largest four) areas, as canvas px^2.
struct PeopleRowAreas {
  std::uint32_t row = 0;
  std::vector<double> detected, kept;  // detected <= 8, kept <= 4
};

constexpr std::size_t kFingerprintCells = 16 * 9;
constexpr std::size_t kReportRows = 3;  // first, middle, last row of the shot

// One per shot, in the v2 record and one info/log line.
struct RefineReport {
  std::uint32_t shot = 0, kT = 0, kS = 0;
  bool reducedFromBudget = false;
  std::uint32_t gapsAccepted = 0, measuredRepeats = 0, keptPrior = 0, absentRows = 0;
  std::uint32_t peopleTargetFrames = 0, peopleSourceFrames = 0, peopleMaxDetected = 0, peopleFallbackRows = 0;
  std::uint32_t maskAbsentRows = 0, confidenceAbsent = 0;
  std::uint32_t reportRow[kReportRows]{};            // Target rows the proof boxes belong to
  SupportBox supportBoxes[kReportRows][2];           // [row][0 = Target, 1 = chosen donor]
  SupportBox maskBoxes[kReportRows];                 // Custom Mask edge box (cov * mask >= 0.5)
  std::array<std::uint8_t, kFingerprintCells> fingerprints[kReportRows][2];  // 16x9 block means (A23)
  double termMean[4]{};                              // People E, D, V, M mean contributions
  double motionShare = 0;                            // 0.2 * mean M / mean cost
  std::vector<RowChange> changes;                    // rows changed vs prior
  std::vector<PeopleRowAreas> peopleRows;            // <= 3 printed rows
};

// Mask identity saved with a Custom Mask result (C8). Nuke: present = input 2 connected, layerId 0.
struct MaskBinding {
  bool present = false;
  std::int64_t layerId = 0;  // AE layer id
  std::int32_t stage = 0;    // AE layer-param stage value
};
struct MaskRow {
  bool present = false;      // false: the mask is absent on this row
  std::string planeSha256;   // post-channel plane digest, 64 lowercase hex when present
};

}  // namespace shiftloom::ma::perf
