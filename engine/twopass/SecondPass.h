// SecondPass.h: check of certain frames and second pass of the MA2 two-pass method (plan r4 M3, M4, M5, M6b): Part A moving
// tiles, Part B fine correlation of a (plate row, AI file) pair, the per-tile test of Part C, silence and lag, Part E, and the
// decision of p3_final.py. Port of n10_verify.py and p3_final.py; every function names its script line in SecondPass.cpp. Not
// ported: clusters, the bidirectional veto, no_oc_on_motion, count_independent_windows, across, Part D, debug output, npz files.
#pragma once

#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>

#include "engine/twopass/FirstPass.h"
#include "engine/twopass/Frames.h"
#include "engine/twopass/Keys.h"
#include "engine/twopass/Look.h"
#include "engine/twopass/Oc.h"

namespace shiftloom::ma::twopass {

// Regular grid of tile centres (n10_verify.py:156-166).
struct TileGrid {
  std::vector<int> xs, ys; // tile centres
  int small = 0, large = 0; // window sides
  int search = 0; // correlation search radius
};

TileGrid makeTileGrid(cv::Size canvas);

// One plate row and its nearest certain neighbours (-1 = none).
struct TileJob {
  int t = -1;
  int tL = -1, kL = -1, tR = -1, kR = -1;
};

// Part A result of one job; all Mats rows = ys.size(), cols = xs.size().
struct MovingTiles {
  cv::Mat timing; // CV_8U 0/1: moving tiles
  cv::Mat vx, vy, m; // CV_32F: plate movement tile and its length, 0 where timing 0
  int count = 0; // number moving tiles
};

// Part B and per-tile test result of one (t, k) pair.
struct PairCheck {
  cv::Mat failTa, failAt; // CV_8U 0/1
  cv::Mat validTa, validAt; // CV_8U 0/1
  cv::Mat alongTa, fracTa; // CV_32F
};

class Tiles {
 public:
  // area: optional, CV_8U canvas mask row (non-zero = inside); an empty function or empty Mat = no limit.
  Tiles(const Frames& frames, RowPool& pool, cv::Size canvas, std::function<cv::Mat(int row)> area = {});

  const TileGrid& grid() const;
  cv::Size canvas() const { return canvas_; }

  // Part A job, same order. span: optional progress of this call (plan D12), two parallelFors.
  std::vector<MovingTiles> movingTiles(const std::vector<TileJob>& jobs, const StepSpan& span = StepSpan());

  // Part B and per-tile test pair. moving[i] belongs pairs[i].first. span: optional progress and live picture (the pair is
  // offered to span.hooks->look while it is correlated).
  std::vector<PairCheck> check(const std::vector<std::pair<int, int>>& pairs, const std::vector<const MovingTiles*>& moving,
                               const StepSpan& span = StepSpan());

 private:
  // One correlation key (n10_verify.py:212 window, :445-446 direction): window 0 = small, 1 = large; dir 0 = TA
  // (plate window searched in the AI frame), 1 = AT (AI window searched in the plate frame).
  struct CorrKey {
    int t = 0, k = 0, window = 0, dir = 0;
    bool operator<(const CorrKey& o) const {
      if (t != o.t) return t < o.t;
      if (k != o.k) return k < o.k;
      if (window != o.window) return window < o.window;
      return dir < o.dir;
    }
  };
  // Tiles to score for one key.
  struct CorrRequest {
    CorrKey key;
    std::vector<int> tiles;
  };

  // Correlation store (n10_verify.py:189-232 shared pass, :439-460 Part B): every requested key scored once and kept.
  // Calling thread only: creates missing entries, then one pool.parallelFor over chunks of at most 64 tiles; each item
  // scores its tiles and writes only its own elements; done is marked after the parallelFor.
  void compute(const std::vector<CorrRequest>& requests, const StepSpan& span = StepSpan(), bool offerLook = false);
  // Part A of one job, from the calling thread inside a parallelFor item.
  void runJob(int i, const std::vector<TileJob>& jobs, std::vector<MovingTiles>& out);
  // Shared-area tile map of one pair (n10_verify.py:189-232, :287-294), built once from the store and kept. Calling thread
  // only, from movingTiles() before the parallelFor; the workers read sharedMaps_ with at() and never insert.
  const cv::Mat& sharedMap(int t, int k);

  const Frames& frames_;
  RowPool& pool_;
  cv::Size canvas_;
  TileGrid grid_;
  std::function<cv::Mat(int row)> area_;
  // One pair of OcScorers per worker (small window kOcSigmaSmall, large window kOcSigmaLarge), made once, index = worker.
  std::vector<std::unique_ptr<OcScorer>> smallScorers_, largeScorers_;
  // key -> (results, done), both of ys.size() * xs.size() entries.
  std::map<CorrKey, std::pair<std::vector<OcResult>, std::vector<std::uint8_t>>> corr_;
  std::map<std::pair<int, int>, cv::Mat> sharedMaps_;
};

// Block rule (M3, p2_apply.py:4-13): share of the moving tiles that lie in the largest solid bad block of one pair.
// bad = timing AND (failTa OR failAt OR NOT validTa OR NOT validAt), opened with a kBlockOpenSize square, largest
// 8-connected area; 0 when there is none. Divided by max(number of timing tiles, 1).
double blockShare(const MovingTiles& moving, const PairCheck& pair);

// One tested certain row (p2_stage.py:9-13).
struct CertainCheck {
  int row = -1;
  int file = -1;
  double share = 0;
  bool failed = false;  // share > kBlockCut
};

// M3: tests every certain row against its own file (n10_verify.py:115-127). Certain rows are taken once, before any change;
// the neighbours of a row are the nearest OTHER certain rows before and after it (-1 when none). A failing row gets
// FirstAction::Flag and keeps its slot, file and centre. Returns one entry per tested row, in row order.
// manual (plan M6b, row -> user's file): a manual row is never tested and never changed; it is a certain neighbour with the user's
// file (a manual row whose first-pass action is Frozen is no neighbour). Without manual rows nothing changes.
// hooks: optional live picture and progress of the stage (plan D12).
std::vector<CertainCheck> checkCertainRows(Tiles& tiles, FirstPassResult& first, const std::map<int, int>& manual = {},
                                           const LookHooks* hooks = nullptr);

// ---- Second pass (plan M4, M5, M6) -----------------------------------------------------------------------------------------

enum class RowSource : std::uint8_t { Certain, SecondPass, Manual, None };  // None: frozen or without an AI frame
enum class PartEState : std::uint8_t { NotApplicable, Pass, Fail };

// One tested candidate file of one uncertain row.
struct CandidateResult {
  int file = -1;
  int timingTiles = 0;                // n_timing: moving tiles of the row
  int usableTa = 0;                   // valid TA tiles
  double usableShare = std::numeric_limits<double>::quiet_NaN();  // usableTa / timingTiles; NaN without moving tiles
  bool silence = false;
  bool lag = false;
  double medAlongPx = std::numeric_limits<double>::quiet_NaN();   // median |along| of the valid TA tiles; NaN when none
  double medAlongFrac = std::numeric_limits<double>::quiet_NaN();
  double blockShare = 0;              // share of the moving tiles in the largest solid bad block
  PartEState partE = PartEState::NotApplicable;
  char partESide = '-';               // 'L', 'R' or '-'
  char partEBroken = '-';             // side skipped as broken
  double partEScore = std::numeric_limits<double>::quiet_NaN();
  double partERef = std::numeric_limits<double>::quiet_NaN();
  double partERatio = std::numeric_limits<double>::quiet_NaN();   // best side
  double partERatioL = std::numeric_limits<double>::quiet_NaN();
  double partERatioR = std::numeric_limits<double>::quiet_NaN();
  bool passed = false;                // silence no, lag no, Part E not failed, blockShare <= kBlockCut
};

struct SecondPassRow {
  RowSource source = RowSource::None;
  int file = -1;                      // file handed to the key builder, -1 = none (interpolate)
  std::vector<CandidateResult> candidates;  // uncertain rows only, ascending file
  std::string reason;                 // short text for the report
};

struct SecondPassResult {
  KeyResult keys;
  std::vector<SecondPassRow> rows;    // one per plate row
};

// M4 + M5 + M6 (n10_verify.py:106-153, :820-925, :980-1185; p3_final.py:28-33; then buildKeys). first = after checkCertainRows.
// frames after finish() (and warpAiForAnalysis when used). manual: row -> AI file, never tested, never dropped. rowName: how the
// host names a plate row in messages (may be empty). hooks: optional. Throws perf::Error (refuse / broke / cancel).
SecondPassResult runSecondPass(const Frames& frames, Tiles& tiles, const FirstPassResult& first, double filesPerRow,
                               const std::map<int, int>& manual, const std::function<std::string(int)>& rowName, RowPool& pool,
                               const LookHooks* hooks = nullptr);

}  // namespace shiftloom::ma::twopass
