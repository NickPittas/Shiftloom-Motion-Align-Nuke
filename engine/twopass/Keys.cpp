// Keys.cpp: stage M5-M6 of the MA2 two-pass method (plan r4 M5, M6, M6b, D5). Each step names the script line it ports
// (folder ma2-precision-test/results-ref/scripts). Plain double arithmetic, no threads, no files.
#include "engine/twopass/Keys.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#include "engine/perf/Common.h"
#include "engine/twopass/Limits.h"

namespace shiftloom::ma::twopass {
namespace {

using limits::kFractionalKeyEps;
using limits::kRisingEps;
using limits::kWholeFileTolerance;

// clean_keys.py:5 whole(): within kWholeFileTolerance of a whole AI file.
bool isWhole(double v) { return std::fabs(v - std::round(v)) < kWholeFileTolerance; }

// Straight line through points keyed by row number. Before the first and after the last point: the value of that point.
double lineAt(const std::map<int, double>& pts, int t) {
  const auto hi = pts.lower_bound(t);
  if (hi != pts.end() && hi->first == t) return hi->second;
  if (hi == pts.begin()) return pts.begin()->second;
  if (hi == pts.end()) return std::prev(hi)->second;
  const auto lo = std::prev(hi);
  return lo->second + (hi->second - lo->second) * static_cast<double>(t - lo->first) /
                          static_cast<double>(hi->first - lo->first);
}

// p3_curve.py:21. Picture position u -> AI time: the last file of picture i, plus the fraction u - i when it is above the
// fractional tolerance. i = int(u + kWholeFileTolerance), so a position that is whole maps to exactly that file.
double aiOfPicture(double u, const std::vector<int>& lastOfPicture) {
  const int i = static_cast<int>(u + kWholeFileTolerance);
  const double frac = u - i;
  const double last = static_cast<double>(lastOfPicture[static_cast<std::size_t>(i)]);
  return frac > kFractionalKeyEps ? last + frac : last;
}

}  // namespace

KeyResult buildKeys(const KeyInput& in) {
  const int n = static_cast<int>(in.rows.size());
  const int nFiles = static_cast<int>(in.groupOfFile.size());
  auto nameOf = [&in](int t) -> std::string { return in.rowName ? in.rowName(t) : std::to_string(t); };

  // Step 0: input. The per-file lists agree, every file exists, the rate is positive, a manual match names its file.
  if (in.rawFile.size() != in.groupOfFile.size()) perf::refuse("The AI file lists must have one entry per AI file.");
  if (!(in.filesPerRow > 0)) perf::refuse("The frame rate ratio must be above zero.");
  for (int t = 0; t < n; ++t) {
    const auto& row = in.rows[static_cast<std::size_t>(t)];
    if (row.file < -1 || row.file >= nFiles) perf::refuse("Plate " + nameOf(t) + " names an AI file that is not in the list.");
    if (row.manual && row.file < 0) perf::refuse("Manual match on plate " + nameOf(t) + " names no AI file.");
  }

  // Working state. A real row is not frozen, or is manual. A frozen row that is not manual ignores its file.
  std::vector<bool> real(n), manual(n), dropped(n, false);
  std::vector<int> file(n);
  for (int t = 0; t < n; ++t) {
    const auto& row = in.rows[static_cast<std::size_t>(t)];
    manual[t] = row.manual;
    real[t] = !row.frozen || row.manual;
    file[t] = real[t] ? row.file : -1;
  }
  int firstReal = -1, lastReal = -1;
  for (int t = 0; t < n; ++t) {
    if (!real[t]) continue;
    if (firstReal < 0) firstReal = t;
    lastReal = t;
  }
  auto picture = [&](int t) { return in.groupOfFile[static_cast<std::size_t>(file[t])]; };
  // Real rows that still hold an AI file, in row order.
  auto keptRows = [&]() {
    std::vector<int> kept;
    for (int t = 0; t < n; ++t)
      if (real[t] && file[t] >= 0) kept.push_back(t);
    return kept;
  };

  // Step 1: no-repeat (p3_final.py:35-39). The first neighbouring pair whose picture does not rise loses one file, then the
  // search starts again from the top, as the script does.
  for (;;) {
    const std::vector<int> kept = keptRows();
    std::size_t hit = kept.size();
    for (std::size_t i = 0; i + 1 < kept.size(); ++i) {
      if (picture(kept[i + 1]) <= picture(kept[i])) {
        hit = i;
        break;
      }
    }
    if (hit == kept.size()) break;
    const int a = kept[hit], b = kept[hit + 1];
    int loser = a;
    if (manual[a] && manual[b]) {
      perf::refuse("Manual matches contradict each other on plates " + nameOf(a) + " and " + nameOf(b) + ".");
    } else if (manual[a]) {
      loser = b;
    } else if (manual[b]) {
      loser = a;
    } else if (a == firstReal) {  // p3_final.py:39 min(out) counts every real row
      loser = b;
    } else if (b == lastReal) {  // p3_final.py:39 max(out)
      loser = a;
    } else {
      loser = in.edge(a, file[a]) > in.edge(b, file[b]) ? a : b;  // a tie drops b
    }
    file[loser] = -1;
    dropped[loser] = true;
  }

  // Step 2: nothing left to key.
  const std::vector<int> kept = keptRows();
  if (kept.empty()) perf::broke("No matching frames found. Keys were not changed.");
  const int firstKept = kept.front(), lastKept = kept.back();

  // Step 3: picture positions K and the end and start keys (p3_curve.py:8-19). nP is the highest picture with a file that is
  // not raw; lastOfPicture gives the last file of each picture.
  int maxPicture = 0;
  for (int f = 0; f < nFiles; ++f) maxPicture = std::max(maxPicture, in.groupOfFile[static_cast<std::size_t>(f)]);
  std::vector<int> lastOfPicture(static_cast<std::size_t>(maxPicture) + 1, -1);
  for (int f = 0; f < nFiles; ++f) lastOfPicture[static_cast<std::size_t>(in.groupOfFile[static_cast<std::size_t>(f)])] = f;
  int nP = -1;
  for (int f = 0; f < nFiles; ++f) {
    if (!in.rawFile[static_cast<std::size_t>(f)]) nP = std::max(nP, in.groupOfFile[static_cast<std::size_t>(f)]);
  }

  std::map<int, double> pos;  // row -> picture position K
  for (int t : kept) pos[t] = static_cast<double>(picture(t));
  bool hasEnd = false, hasStart = false;
  if (lastKept < lastReal) {  // p3_curve.py:10-13
    const double k = pos[lastKept];
    const double v = std::min(static_cast<double>(nP), k + (lastReal - lastKept) * in.filesPerRow);
    if (v > k) {
      pos[lastReal] = v;
      hasEnd = true;
    }
  }
  if (firstKept > firstReal) {  // p3_curve.py:14-16 (the NoAi case below is our addition)
    const double k = pos[firstKept];
    const double v = std::max(0.0, k - (firstKept - firstReal) * in.filesPerRow);
    if (v < k) {
      pos[firstReal] = v;
      hasStart = true;
    }
  }
  // Real rows after the last kept row without an end key, and before the first kept row without a start key, have no AI
  // picture and take no further part.
  std::vector<bool> noAi(n, false);
  for (int t = 0; t < n; ++t) {
    if (!real[t]) continue;
    if (!hasEnd && t > lastKept) noAi[t] = true;
    if (!hasStart && t < firstKept) noAi[t] = true;
  }
  std::vector<int> rem;  // remaining real rows
  for (int t = 0; t < n; ++t)
    if (real[t] && !noAi[t]) rem.push_back(t);

  // Step 4: picture position on every remaining real row, straight through K over the row number (p3_curve.py:20).
  std::vector<double> u(n, 0.0);
  for (int t : rem) u[t] = lineAt(pos, t);

  // Step 5: AI time (p3_curve.py:21). A kept row is its own file; any other row maps its picture position.
  std::vector<double> y(n, 0.0);
  for (int t : rem) y[t] = file[t] >= 0 ? static_cast<double>(file[t]) : aiOfPicture(u[t], lastOfPicture);

  // Step 6: over the remaining real rows, the picture position and the AI time must rise by more than kRisingEps on every
  // row (p3_curve.py:20, M6.5). Checked here on the full list, before cleaning.
  for (std::size_t i = 1; i < rem.size(); ++i) {
    const int prev = rem[i - 1], t = rem[i];
    if (!(u[t] - u[prev] > kRisingEps) || !(y[t] - y[prev] > kRisingEps)) {
      perf::broke("The matched time does not rise at plate " + nameOf(t) + ". Keys were not changed.");
    }
  }

  // Step 7: full keys (p3_curve.py:22-28). Every positioned row is a key; then a remaining row becomes a fractional key where
  // the straight line between the keys around it, in AI time, differs from its own value. The walk repeats until it adds
  // nothing, because a new key changes the lines of the rows before it.
  std::map<int, double> full;  // row -> AI time of every full key
  for (const auto& kv : pos) full[kv.first] = y[kv.first];
  bool added = true;
  while (added) {
    added = false;
    for (int t : rem) {
      if (full.count(t) != 0) continue;
      const auto hi = full.upper_bound(t);
      if (hi == full.end() || hi == full.begin()) continue;
      const auto lo = std::prev(hi);
      const double line = lo->second + (hi->second - lo->second) * static_cast<double>(t - lo->first) /
                                           static_cast<double>(hi->first - lo->first);
      if (std::fabs(line - y[t]) > kFractionalKeyEps) {
        full[t] = y[t];
        added = true;
      }
    }
  }

  // Step 8: clean keys (clean_keys.py:5-6, M6.6), decided for all rows from the full list at once. A full key is dropped when it
  // is not manual, it and both neighbouring rows are full keys whose values are whole, and the neighbours are exactly one file
  // before and one after. The straight line then gives the same values.
  std::vector<bool> cleaned(n, false);
  for (const auto& kv : full) {
    const int t = kv.first;
    if (manual[t]) continue;
    const auto prevIt = full.find(t - 1), nextIt = full.find(t + 1);
    if (prevIt == full.end() || nextIt == full.end()) continue;
    const double v = kv.second, vp = prevIt->second, vn = nextIt->second;
    if (isWhole(v) && isWhole(vp) && isWhole(vn) && std::fabs(v - vp - 1.0) < kWholeFileTolerance &&
        std::fabs(vn - v - 1.0) < kWholeFileTolerance) {
      cleaned[t] = true;
    }
  }

  // Step 9: the result for every row. Frozen and NoAi rows never carry a key; their AI time is the straight line through the
  // full keys at that row, held at the first and last key outside them.
  KeyResult res;
  res.rows.resize(static_cast<std::size_t>(n));
  for (int t = 0; t < n; ++t) {
    KeyRow& r = res.rows[static_cast<std::size_t>(t)];
    r.repeatDropped = dropped[t];
    if (!real[t]) {
      r.kind = RowKind::Frozen;
    } else if (noAi[t]) {
      r.kind = RowKind::NoAi;
    } else if (file[t] >= 0) {
      r.kind = RowKind::Keep;
    } else {
      r.kind = RowKind::Fill;
    }
    r.aiTime = (r.kind == RowKind::Keep || r.kind == RowKind::Fill) ? y[t] : lineAt(full, t);
    r.fullKey = full.count(t) != 0;
    r.key = r.fullKey && !cleaned[t];
  }
  // noAi: the stretches of NoAi rows (at most one at the start and one at the end).
  int runStart = -1, runEnd = -1;
  for (int t = 0; t < n; ++t) {
    const RowKind kind = res.rows[static_cast<std::size_t>(t)].kind;
    if (kind == RowKind::NoAi) {
      if (runStart < 0) runStart = t;
      runEnd = t;
    } else if ((kind == RowKind::Keep || kind == RowKind::Fill) && runStart >= 0) {
      res.noAi.emplace_back(runStart, runEnd);
      runStart = -1;
    }
  }
  if (runStart >= 0) res.noAi.emplace_back(runStart, runEnd);
  return res;
}

}  // namespace shiftloom::ma::twopass
