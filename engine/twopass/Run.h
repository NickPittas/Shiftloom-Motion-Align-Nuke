// Run.h: the one entry of the MA2 two-pass method (plan r4 D0, M2b, M6b, M7). Chains the finished stages: frames, line-up, first
// pass, joint choice, check of certain rows, second pass and keys. The caller makes the RowPool and the Frames and hands over every
// picture first (so hosts can stream them); run() starts at Frames::finish(). Standard library and OpenCV only.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include <opencv2/core.hpp>

#include "engine/perf/TrackerPool.h"
#include "engine/twopass/FirstPass.h"
#include "engine/twopass/Frames.h"
#include "engine/twopass/Keys.h"
#include "engine/twopass/LineUp.h"
#include "engine/twopass/Look.h"
#include "engine/twopass/SecondPass.h"

namespace shiftloom::ma::twopass {

// Off: no line-up. Option: line up whenever a clear person is found (General, Custom Mask with the checkbox). People: the person
// area limits the first pass (M2b) and the line-up runs only when its mismatch test says so (M7).
enum class LineUpMode : std::uint8_t { Off, Option, People };

struct RunInput {
  cv::Size canvas;
  int plateRows = 0;
  int aiFiles = 0;
  double filesPerRow = 1.0;                         // source rate / target rate
  std::function<cv::Mat(int row)> firstPassArea;    // optional first-pass limit (CV_8U canvas mask); not used in People with a person area
  std::function<cv::Mat(int row)> tileArea;         // optional limit of the tiles of the check and the second pass
  std::map<int, int> manual;                        // plate row -> AI file
  std::function<std::string(int row)> rowName;      // how the host names a plate row; empty = the row number
  LineUpMode lineUp = LineUpMode::Off;
  // Only for Option and People: one entry per plate row / per AI file, largest person first, boxes set.
  std::vector<perf::TrackedPeople> platePeople;
  std::vector<perf::TrackedPeople> aiPeople;
};

// D0: one entry per plate row.
struct RunRow {
  RowKind kind = RowKind::Fill;  // Keep, Fill, Frozen, NoAi
  double aiTime = 0;             // always set
  bool key = false;              // key that is written (after cleaning)
  bool fullKey = false;          // key before cleaning
  double share = 0;              // block share of the kept file (certain rows: the check; tested rows: the winner)
  std::string reason;
};

// REPORT ONLY, never to a host record (the line-up is for the analysis; see LineUp.h).
struct LineUpReport {
  bool used = false;
  bool found = false;
  int offset = 0;
  double size = 1.0;
  cv::Point2d shift;             // of the middle AI file
  double usableShare = 0;
};

struct RunResult {
  std::vector<RunRow> rows;
  FirstPassResult first;              // after the joint choice, before the check
  FirstPassResult checked;            // after the check (failed certain rows are Flag)
  std::vector<CertainCheck> checks;
  std::vector<JointChange> joint;
  SecondPassResult second;
  std::vector<std::string> notices;
  int kept = 0, filled = 0;           // rows by kind
  LineUpReport lineUp;
  double secondsFinish = 0, secondsLineUp = 0, secondsFirst = 0, secondsCheck = 0, secondsSecond = 0;
};

// Throws perf::Error (refuse / broke / cancel). hooks: optional live picture and progress; the result is the same without.
RunResult run(Frames& frames, const RunInput& input, RowPool& pool, const LookHooks* hooks = nullptr);

}  // namespace shiftloom::ma::twopass
