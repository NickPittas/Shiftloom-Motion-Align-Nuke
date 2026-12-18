// LineUp.h: stage M7 of the MA2 two-pass method (plan r4 M7, D2, Appendix C line-up part, Appendix D items 10 and 12). Finds start
// offset, size and position of the AI video against the plate from the body points (mp_line.py, mp_follow.py), refines them on
// the pictures (refine.py), builds the matrices of the analysis warp (mp_apply.py) and corrects the first-pass files with the
// tracked time (mp_witness3.py). Each step names its script line in LineUp.cpp (folder ma2-precision-test/results-ref/scripts).
// Standard library and OpenCV (core, imgproc) only; no calib3d, no SciPy.
//
// THE WARP IS FOR ANALYSIS ONLY. Size and position of the AI against the plate are used to warp the AI pictures for the
// analysis (Frames::warpAiForAnalysis) and nowhere else. No type in this file is an output, a key, a knob or a layer; nothing
// here may be written to one, shown, or stored.
#pragma once

#include <cstdint>
#include <vector>

#include <opencv2/core.hpp>

#include "engine/perf/TrackerPool.h"
#include "engine/twopass/FirstPass.h"
#include "engine/twopass/Frames.h"

namespace shiftloom::ma::twopass {

enum class LineUpSkip : std::uint8_t {
  None = 0,       // line-up is usable
  NoPeople,       // no plate or no AI picture with a person (the scripts would crash)
  NoFit,          // no start offset gave a fit
  TooFewUsable    // under kLineUpUsableSkip of the AI files are usable
};

// Result of steps 1 and 2 (start/size/position and follow). Everything is in canvas pixels, index coordinates.
struct LineUpTrack {
  bool found = false;                 // false = skipped, `skipped` says why; the normal analysis runs
  LineUpSkip skipped = LineUpSkip::NoPeople;
  cv::Size canvas;
  int offset = 0;                     // start offset in plate rows (mp_line.py:7 d)
  cv::Matx23d M;                      // step 1 similarity AI -> plate, [a -b tx; b a ty]
  double size = 1.0;                  // hypot(M00, M10) of step 1
  double distance = 0.0;              // length of (M applied to the picture centre - the centre), mp_line.py:24 (o)
  double bodyHeight = 0.0;            // median body height S
  double usableShare = 0.0;           // share of AI files with a matched person and cost < kFollowUsableFrac x S
  bool followsPosition = false;       // true: position per file from the smoothed line; false: one fixed position
  double scale = 1.0;                 // size used for the analysis warp (follow size, or the step 1 size when fixed)
  std::vector<int> slip;              // per AI file, plate rows (mp_follow.py:44 p-R)
  std::vector<cv::Point2d> shift;     // per AI file, translation of the pure scale `scale`
};

// Steps 1-2. plate: people per plate row (all rows, frozen ones too); ai: people per AI file; both largest first.
// rowsPerFile = 1 / filesPerRow = plate rows per AI file (the scripts' r). Never throws for "nothing found"; cancel and
// invalid arguments as RowPool and perf::refuse do.
LineUpTrack trackLineUp(const std::vector<perf::TrackedPeople>& plate, const std::vector<perf::TrackedPeople>& ai,
                        cv::Size canvas, double rowsPerFile, RowPool& pool);

// Step 3 (plan M7): true when the line-up is usable with a followed position, the body is visible enough (the caller decides,
// see bodyVisibleEnough) and size, position or start differ from "same video" by more than the gates.
bool lineUpMismatch(const LineUpTrack& track, int canvasHeight, bool bodyVisible);

// Step 4 result: size and one position per AI file after the fine-tune.
struct LineUpFit {
  double scale = 1.0;
  std::vector<cv::Point2d> shift;
  int framesUsed = 0;                 // frames that took part; 0 = none usable, the step 2 values are kept (noted here)
  bool tuned = false;                 // false when framesUsed == 0
};

// Step 4 (refine.py). Needs the placed AI pictures BEFORE warpAiForAnalysis. plateRows = number of plate rows.
// The track must be found.
LineUpFit refineLineUp(const Frames& frames, const LineUpTrack& track, int plateRows, double rowsPerFile, RowPool& pool);

// Step 5 (mp_apply.py:4): one matrix per AI file [size 0 x; 0 size y] for Frames::warpAiForAnalysis (analysis only).
std::vector<cv::Matx23d> analysisWarp(const LineUpFit& fit);
// Slot offset for the first pass: offset if offset > kSlotMoveFrames, else 0 (mp_apply.py:2).
int lineUpSlotOffset(const LineUpTrack& track);

// Step 6 (mp_witness3.py:3-23). Tracked AI position of every plate row (no trim: rows are the uncut plate rows).
std::vector<double> trackedFiles(const LineUpTrack& track, double rowsPerFile, int plateRows);

struct JointChange {
  int row = 0, was = 0, now = 0;
};
// Changes ONLY FirstRow::file of real rows with a first-pass file (action, slot and centre stay). Returns the changed rows.
std::vector<JointChange> jointChoice(FirstPassResult& first, const std::vector<double>& tracked, int aiFiles);

}  // namespace shiftloom::ma::twopass
