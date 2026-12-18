// SecondPass.h: check of certain frames of the MA2 two-pass method (plan r4 M3, M4): Part A moving tiles, Part B fine
// correlation of a (plate row, AI file) pair and the per-tile test of Part C. Port of n10_verify.py; every function names
// its script line in SecondPass.cpp. Not ported: clusters, count_independent_windows, silence, lag, across, Part D, Part E,
// debug output and npz files.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>

#include "engine/twopass/Frames.h"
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

  // Part A job, same order.
  std::vector<MovingTiles> movingTiles(const std::vector<TileJob>& jobs);

  // Part B and per-tile test pair. moving[i] belongs pairs[i].first.
  std::vector<PairCheck> check(const std::vector<std::pair<int, int>>& pairs,
                               const std::vector<const MovingTiles*>& moving);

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
  void compute(const std::vector<CorrRequest>& requests);
  // Part A of one job, from the calling thread inside a parallelFor item.
  void runJob(int i, const std::vector<TileJob>& jobs, std::vector<MovingTiles>& out);
  // Shared-area tile map of one pair (n10_verify.py:189-232, :287-294), built once from the store and kept.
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

}  // namespace shiftloom::ma::twopass