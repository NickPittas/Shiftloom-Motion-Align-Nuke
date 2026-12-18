// Run.cpp: the one entry of the MA2 two-pass method (plan r4 D0, M2b, M6b, M7). Order: finish, line-up, first pass, joint choice,
// check of certain rows, second pass (which builds the keys). No threads of its own.
#include "engine/twopass/Run.h"

#include <chrono>
#include <cstddef>
#include <string>
#include <utility>

#include "engine/perf/Common.h"

namespace shiftloom::ma::twopass {
namespace {

using Clock = std::chrono::steady_clock;
double secondsSince(Clock::time_point t0) { return std::chrono::duration<double>(Clock::now() - t0).count(); }

// Start of timed step `n` (the host's pump reads it with the shared fraction).
void markStep(const LookHooks* hooks, int n) {
  if (!hooks) return;
  if (hooks->stage) hooks->stage->store(n);
  beginStage(hooks);
}

std::vector<PersonBox> boxesOf(const perf::TrackedPeople& people) {
  std::vector<PersonBox> out;
  for (const perf::TrackedPerson& p : people) out.push_back(PersonBox{p.x0, p.y0, p.x1, p.y1});
  return out;
}

}  // namespace

RunResult run(Frames& frames, const RunInput& in, RowPool& pool, const LookHooks* hooks) {
  const int n = in.plateRows, nFiles = in.aiFiles;
  if (n <= 0 || nFiles <= 0) perf::refuse("There are no frames to match.");
  if (!(in.filesPerRow > 0)) perf::refuse("The frame rate ratio must be above zero.");
  const bool needPeople = in.lineUp != LineUpMode::Off;
  if (needPeople && (static_cast<int>(in.platePeople.size()) != n || static_cast<int>(in.aiPeople.size()) != nFiles))
    perf::refuse("The tracked people do not match the frames.");
  RunResult res;
  const double rowsPerFile = 1.0 / in.filesPerRow;

  // a. Every picture is in.
  markStep(hooks, 0);
  auto t0 = Clock::now();
  frames.finish();
  res.secondsFinish = secondsSince(t0);

  // b. Line-up (M7) and the person area (M2b).
  markStep(hooks, 1);
  t0 = Clock::now();
  LineUpTrack track;
  bool lining = false;
  bool personArea_ = false;  // People: the person area limits the first pass
  if (in.lineUp != LineUpMode::Off) {
    track = trackLineUp(in.platePeople, in.aiPeople, in.canvas, rowsPerFile, pool);
    if (in.lineUp == LineUpMode::Option) {
      if (track.found) {
        lining = true;
      } else {
        res.notices.push_back("No clear person to line up. Normal analysis used.");
      }
    } else {
      const std::vector<int>& real = frames.realRows();
      int withBody = 0;
      for (int r : real)
        if (!in.platePeople[static_cast<std::size_t>(r)].empty()) ++withBody;
      const bool bodyVisible = bodyVisibleEnough(withBody, static_cast<int>(real.size()));
      personArea_ = bodyVisible;
      if (!bodyVisible) res.notices.push_back("Body not visible enough. All movement used.");
      lining = lineUpMismatch(track, in.canvas.height, bodyVisible);
    }
  }
  res.lineUp.found = track.found;
  if (track.found) {
    res.lineUp.offset = track.offset;
    res.lineUp.size = track.size;
    res.lineUp.usableShare = track.usableShare;
    if (!track.shift.empty()) res.lineUp.shift = track.shift[track.shift.size() / 2];
  }

  // c. Fine-tune and analysis warp (before the warp, the pictures are as placed).
  int slotOffset = 0;
  if (lining) {
    const LineUpFit fit = refineLineUp(frames, track, n, rowsPerFile, pool);
    frames.warpAiForAnalysis(analysisWarp(fit));
    slotOffset = lineUpSlotOffset(track);
    res.lineUp.used = true;
    res.lineUp.size = fit.scale;
    if (!fit.shift.empty()) res.lineUp.shift = fit.shift[fit.shift.size() / 2];
  }
  res.secondsLineUp = secondsSince(t0);

  // d. First pass; with a line-up the joint choice follows before the check.
  markStep(hooks, 2);
  t0 = Clock::now();
  FirstPassInput fin;
  fin.filesPerRow = in.filesPerRow;
  fin.slotOffset = slotOffset;
  fin.hooks = hooks;
  if (personArea_) {
    // M2b: the person area alone; a row without a person has no limit (empty mask).
    const std::vector<perf::TrackedPeople>& people = in.platePeople;
    const cv::Size canvas = in.canvas;
    fin.area = [&people, canvas](int row) { return personArea(boxesOf(people[static_cast<std::size_t>(row)]), canvas); };
  } else {
    fin.area = in.firstPassArea;
  }
  FirstPassResult first = runFirstPass(frames, n, nFiles, fin, pool);
  if (lining) res.joint = jointChoice(first, trackedFiles(track, rowsPerFile, n), nFiles);
  res.secondsFirst = secondsSince(t0);
  res.first = first;

  // e. Check of the certain rows, then the second pass and the keys.
  markStep(hooks, 3);
  t0 = Clock::now();
  Tiles tiles(frames, pool, in.canvas, in.tileArea);
  res.checks = checkCertainRows(tiles, first, in.manual, hooks);
  res.checked = first;
  res.secondsCheck = secondsSince(t0);
  markStep(hooks, 4);
  t0 = Clock::now();
  res.second = runSecondPass(frames, tiles, first, in.filesPerRow, in.manual, in.rowName, pool, hooks);
  res.secondsSecond = secondsSince(t0);

  // Rows (D0).
  std::vector<double> shareOfCheck(static_cast<std::size_t>(n), 0.0);
  for (const CertainCheck& c : res.checks)
    if (c.row >= 0 && c.row < n) shareOfCheck[static_cast<std::size_t>(c.row)] = c.share;
  res.rows.resize(static_cast<std::size_t>(n));
  for (int t = 0; t < n; ++t) {
    RunRow& r = res.rows[static_cast<std::size_t>(t)];
    const KeyRow& k = res.second.keys.rows[static_cast<std::size_t>(t)];
    const SecondPassRow& s = res.second.rows[static_cast<std::size_t>(t)];
    r.kind = k.kind;
    r.aiTime = k.aiTime;
    r.key = k.key;
    r.fullKey = k.fullKey;
    r.reason = s.reason;
    if (s.source == RowSource::Certain) {
      r.share = shareOfCheck[static_cast<std::size_t>(t)];
    } else if (s.source == RowSource::SecondPass && s.file >= 0) {
      for (const CandidateResult& c : s.candidates)
        if (c.file == s.file) r.share = c.blockShare;
    }
    if (r.kind == RowKind::Keep) ++res.kept;
    if (r.kind == RowKind::Fill) ++res.filled;
  }

  // Notices of the keys (M6.3).
  auto nameOf = [&in](int t) { return in.rowName ? in.rowName(t) : std::to_string(t); };
  for (const auto& span : res.second.keys.noAi) {
    if (span.first == span.second)
      res.notices.push_back("No AI frame for plate " + nameOf(span.first));
    else
      res.notices.push_back("No AI frame for plates " + nameOf(span.first) + "-" + nameOf(span.second));
  }
  return res;
}

}  // namespace shiftloom::ma::twopass
