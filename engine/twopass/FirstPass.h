// FirstPass.h: stage M2 and M2b of the MA2 two-pass method (plan r4 M2, M2b, D3, Appendix D items 1-6). Gives every real plate row
// a first-pass label and an AI file, and the edge difference of every (row, file) pair for the later stages. Each step names its
// script line in FirstPass.cpp (folder ma2-precision-test/results-ref/scripts). Standard library and OpenCV only.
#pragma once

#include <cstdint>
#include <functional>
#include <vector>

#include <opencv2/core.hpp>

#include "engine/twopass/Frames.h"
#include "engine/twopass/Look.h"

namespace shiftloom::ma::twopass {

// Label of one plate row after the first pass. Only Keep is certain (plan M5/M2: only B_action == KEEP is certain).
enum class FirstAction : std::uint8_t { Frozen, Keep, Move, Slip, Flag, BackNew, BackCut, NoAiFrame };

struct FirstRow {
  FirstAction action = FirstAction::Frozen;
  int slot = -1;     // chosen slot, -1 = none
  int file = -1;     // file of that slot, -1 = none
  int centre = -1;   // the script's log 'centre', -1 = none
  bool certain() const { return action == FirstAction::Keep; }
};

struct FirstPassInput {
  double filesPerRow = 1.0;   // r = source rate / target rate
  int slotOffset = 0;         // home slot of row t = t - slotOffset; 0 unless the line-up moved it
  // Optional limit of the region (M2b person area, D3 weight plane): CV_8U canvas mask, non-zero = inside. An empty Mat = no limit
  // on this row. Called from several threads.
  std::function<cv::Mat(int row)> area;
  // Optional live picture and progress (plan D12). Null = no picture and no progress; the result is the same either way.
  const LookHooks* hooks = nullptr;
};

struct FirstPassResult {
  std::vector<FirstRow> rows;      // one per plate row
  std::vector<int> fileOfSlot;     // the script's fmap
  int slotOffset = 0;
  double margin = 0;               // margin of the MOVE rule
  cv::Mat cost;                    // CV_32F, rows x (2*kSlotRange+1); NaN = no candidate (the script's B)
  // p3_final.py:17-18: smallest finite cost of the row over the slots that show this file; 1e9 when there is none.
  double edge(int row, int file) const;
};

FirstPassResult runFirstPass(const Frames& frames, int plateRows, int aiFiles, const FirstPassInput& input, RowPool& pool);

// M2b, person_area.py kind 'wide': union of the boxes, each grown by kPersonBoxGrow x its height. A box is the smallest and largest
// x and y of one person's visible points.
struct PersonBox {
  double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
};
// CV_8U mask of the canvas, 255 inside the boxes. Empty Mat when there is no box.
cv::Mat personArea(const std::vector<PersonBox>& boxes, cv::Size canvas);
// M2b rule 1: the person area is used when at least kBodyVisibleShare of the real plate rows have a body.
bool bodyVisibleEnough(int realRowsWithBody, int realRows);

}  // namespace shiftloom::ma::twopass
