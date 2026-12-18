// Keys.h: stage M5-M6 of the MA2 two-pass method (plan r4 M5, M6, M6b, D5, Appendix D items 11 and 13). Turns the final choice of
// every plate row (an AI file, or none) into the time keys the Retimer draws straight lines between. Each step names its script
// line in Keys.cpp. Standard library only; the limits come from Limits.h in Keys.cpp.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace shiftloom::ma::twopass {

enum class RowKind : std::uint8_t { Keep, Fill, Frozen, NoAi };

struct KeyInput {
  struct Row {
    bool frozen = false;
    int file = -1;     // chosen AI file, -1 = none
    bool manual = false;  // the user matched this row by hand
  };
  std::vector<Row> rows;             // one per plate row
  std::vector<int> groupOfFile;      // picture of each AI file: never falling, starts at 0, steps of at most 1
  std::vector<bool> rawFile;         // AI files that must never be used as an end key
  double filesPerRow = 1.0;          // source rate / target rate (r); the script's 24/25
  std::function<double(int row, int file)> edge;  // first-pass edge difference; a pair without a value returns a very large number
  std::function<std::string(int row)> rowName;    // how the host names a plate frame in messages; empty = the row number
};

struct KeyRow {
  RowKind kind = RowKind::Fill;
  double aiTime = 0;          // always set, inside 0 .. last AI file
  bool fullKey = false;       // key before cleaning (the script's has_key)
  bool key = false;           // key that is written
  bool repeatDropped = false; // lost its key to no-repeat
};

struct KeyResult {
  std::vector<KeyRow> rows;
  std::vector<std::pair<int, int>> noAi;  // first and last row of each stretch without an AI picture
};

// Throws perf::Error: refuse for bad input or contradicting manual matches, broke when no key is left or the time does not rise.
KeyResult buildKeys(const KeyInput& input);

}  // namespace shiftloom::ma::twopass
