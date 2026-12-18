// SecondPass.cpp: check of certain frames of the MA2 two-pass method, port of n10_verify.py Parts A, B and the per-tile
// test of Part C. Each step names its script line. Not ported: clusters, count_independent_windows, silence, lag, across,
// Part D, Part E, debug output and npz files.
#include "engine/twopass/SecondPass.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <set>

#include <opencv2/imgproc.hpp>

#include "engine/twopass/Limits.h"

namespace shiftloom::ma::twopass {

TileGrid makeTileGrid(cv::Size canvas) {
  // n10_verify.py:156-166
  TileGrid g;
  const int H = canvas.height;
  g.small = limits::smallWindow(H);
  g.large = limits::largeWindow(H);
  g.search = limits::ocSearchRadius(H);
  const int margin = limits::tileMargin(H);
  for (int x = margin; x <= canvas.width - margin; x += limits::kTileStridePx) g.xs.push_back(x);
  for (int y = margin; y <= H - margin; y += limits::kTileStridePx) g.ys.push_back(y);
  return g;
}

namespace {

// numpy median of a sorted weighted value list: odd total = the middle value, even = mean of the two middle values
// (n10_verify.py:239-242 and :345-346).
double weightedMedian(const std::vector<std::pair<double, long>>& vc, long total) {
  if (total <= 0) return 0;
  const long lo = (total - 1) / 2, hi = total / 2;
  long acc = 0;
  double vlo = 0, vhi = 0;
  bool gotLo = false, gotHi = false;
  for (const auto& v : vc) {
    if (!gotLo && acc + v.second > lo) { vlo = v.first; gotLo = true; }
    if (!gotHi && acc + v.second > hi) { vhi = v.first; break; }
    acc += v.second;
  }
  return total % 2 ? vlo : 0.5 * (vlo + vhi);
}

// numpy median of a float32 sample: odd = middle, even = mean of the two middle values (n10_verify.py:345-346).
float medianOf(std::vector<float>& v) {
  const size_t n = v.size();
  if (n == 0) return 0;
  const size_t mid = n / 2;
  std::nth_element(v.begin(), v.begin() + mid, v.end());
  if (n % 2) return v[mid];
  const float lo = *std::max_element(v.begin(), v.begin() + mid);
  return 0.5f * (lo + v[mid]);
}

// luma_change_mask (n10_verify.py:234-243): both pictures blurred Gaussian kChangeBlurKsize sigma 0, absolute difference
// (8-bit stays 8-bit, 0..255), threshold = max(kChangeFloor, med + kChangeMadMult * kChangeMadScale * median|diff-med|),
// both medians from the histogram. Returns CV_8U 0/1.
cv::Mat lumaChangeMask(const cv::Mat& a, const cv::Mat& b) {
  cv::Mat ba, bb, diff;
  const cv::Size k(limits::kChangeBlurKsize, limits::kChangeBlurKsize);
  cv::GaussianBlur(a, ba, k, 0);
  cv::GaussianBlur(b, bb, k, 0);
  cv::absdiff(ba, bb, diff);
  long hist[256] = {0};
  for (int y = 0; y < diff.rows; ++y) {
    const unsigned char* p = diff.ptr<unsigned char>(y);
    for (int x = 0; x < diff.cols; ++x) ++hist[p[x]];
  }
  const long total = static_cast<long>(diff.rows) * diff.cols;
  std::vector<std::pair<double, long>> hv;
  for (int v = 0; v < 256; ++v)
    if (hist[v]) hv.push_back({static_cast<double>(v), hist[v]});
  const double med = weightedMedian(hv, total);
  std::vector<std::pair<double, long>> av;
  for (int v = 0; v < 256; ++v)
    if (hist[v]) av.push_back({std::fabs(v - med), hist[v]});
  std::sort(av.begin(), av.end());
  const double mad = limits::kChangeMadScale * weightedMedian(av, total);
  const double limit = std::max(limits::kChangeFloor, med + limits::kChangeMadMult * mad);
  cv::Mat out(diff.size(), CV_8U);
  cv::threshold(diff, out, limit, 1, cv::THRESH_BINARY);  // diff > limit
  return out;
}

}  // namespace

Tiles::Tiles(const Frames& frames, RowPool& pool, cv::Size canvas, std::function<cv::Mat(int row)> area)
    : frames_(frames), pool_(pool), canvas_(canvas), area_(std::move(area)) {
  grid_ = makeTileGrid(canvas);
}

const TileGrid& Tiles::grid() const { return grid_; }

void Tiles::compute(const std::vector<CorrRequest>& requests) {
  // STEP 2 (correlation store). Calling thread: create missing entries, collect the tiles not done, split into work
  // items of at most 64 tiles; the map itself is never changed while workers run.
  const int W = static_cast<int>(grid_.xs.size());
  const std::size_t n = grid_.xs.size() * grid_.ys.size();
  if (n == 0) return;
  const int nw = pool_.threads();
  if (smallScorers_.size() != static_cast<std::size_t>(nw)) {
    smallScorers_.clear();
    smallScorers_.reserve(static_cast<std::size_t>(nw));
    largeScorers_.clear();
    largeScorers_.reserve(static_cast<std::size_t>(nw));
    for (int i = 0; i < nw; ++i) {
      smallScorers_.push_back(std::make_unique<OcScorer>(grid_.small, grid_.search, limits::kOcSigmaSmall));
      largeScorers_.push_back(std::make_unique<OcScorer>(grid_.large, grid_.search, limits::kOcSigmaLarge));
    }
  }

  std::map<CorrKey, std::set<int>> pending;  // key -> tiles not done; a set, so a tile of one key is scored once
  std::map<CorrKey, std::vector<OcResult>*> outs;
  for (const CorrRequest& r : requests) {
    auto it = corr_.find(r.key);
    if (it == corr_.end())
      it = corr_.emplace(r.key, std::make_pair(std::vector<OcResult>(n), std::vector<std::uint8_t>(n, 0))).first;
    std::vector<std::uint8_t>& done = it->second.second;
    auto pi = pending.find(r.key);
    if (pi == pending.end()) {
      pi = pending.emplace(r.key, std::set<int>()).first;
      outs[r.key] = &it->second.first;
    }
    for (int tile : r.tiles)
      if (!done[static_cast<std::size_t>(tile)]) pi->second.insert(tile);
  }

  struct Item {
    std::vector<OcResult>* out;
    CorrKey key;
    std::vector<int> tiles;
  };
  std::vector<Item> items;
  for (auto& p : pending) {
    const std::vector<int> ts(p.second.begin(), p.second.end());
    for (std::size_t i = 0; i < ts.size(); i += 64) {
      Item item;
      item.out = outs[p.first];
      item.key = p.first;
      item.tiles.assign(ts.begin() + i, ts.begin() + std::min(i + 64, ts.size()));
      items.push_back(std::move(item));
    }
  }

  pool_.parallelFor(static_cast<int>(items.size()), [&](int i, int worker) {
    const Item& it = items[static_cast<std::size_t>(i)];
    OcScorer& sc = it.key.window == 0 ? *smallScorers_[static_cast<std::size_t>(worker)]
                                      : *largeScorers_[static_cast<std::size_t>(worker)];
    // TA: plate window searched in the AI frame; AT: the other way round.
    const cv::Mat from = it.key.dir == 0 ? frames_.plateGrey(it.key.t) : frames_.aiGrey(it.key.k);
    const cv::Mat to = it.key.dir == 0 ? frames_.aiGrey(it.key.k) : frames_.plateGrey(it.key.t);
    for (int tile : it.tiles) {
      const int gy = tile / W, gx = tile - gy * W;
      (*it.out)[static_cast<std::size_t>(tile)] = sc.score(from, to, grid_.xs[static_cast<std::size_t>(gx)],
                                                           grid_.ys[static_cast<std::size_t>(gy)]);
    }
  });

  // Mark done after the workers ended.
  for (auto& p : pending) {
    auto it = corr_.find(p.first);
    for (int tile : p.second) it->second.second[static_cast<std::size_t>(tile)] = 1;
  }
}

const cv::Mat& Tiles::sharedMap(int t, int k) {
  // STEP 3 (n10_verify.py:189-232, :287-294): small window, TA; shared when ok, c >= kOcMinCorr, not edge and
  // hypot(rx, ry) <= kOcSharedMaxShift.
  const std::pair<int, int> key(t, k);
  auto it = sharedMaps_.find(key);
  if (it != sharedMaps_.end()) return it->second;
  cv::Mat m(static_cast<int>(grid_.ys.size()), static_cast<int>(grid_.xs.size()), CV_8U, cv::Scalar(0));
  const CorrKey ck{t, k, 0, 0};
  auto ci = corr_.find(ck);
  if (ci != corr_.end()) {
    const std::vector<OcResult>& res = ci->second.first;
    for (std::size_t i = 0; i < res.size(); ++i) {
      const OcResult& r = res[i];
      if (r.ok && r.c >= limits::kOcMinCorr && !r.edge && std::hypot(r.rx, r.ry) <= limits::kOcSharedMaxShift)
        m.at<unsigned char>(static_cast<int>(i / grid_.xs.size()), static_cast<int>(i % grid_.xs.size())) = 1;
    }
  }
  return sharedMaps_.emplace(key, std::move(m)).first->second;
}

std::vector<MovingTiles> Tiles::movingTiles(const std::vector<TileJob>& jobs) {
  std::vector<MovingTiles> out(jobs.size());
  for (MovingTiles& mt : out) {
    const int Hg = static_cast<int>(grid_.ys.size()), W = static_cast<int>(grid_.xs.size());
    mt.timing = cv::Mat(Hg, W, CV_8U, cv::Scalar(0));
    mt.vx = cv::Mat(Hg, W, CV_32F, cv::Scalar(0));
    mt.vy = cv::Mat(Hg, W, CV_32F, cv::Scalar(0));
    mt.m = cv::Mat(Hg, W, CV_32F, cv::Scalar(0));
  }

  // STEP 3: the shared maps of all neighbour pairs first (small window, TA, all tiles), one compute() call. Each different
  // pair is requested once (n10_verify.py:269-274, sorted({pairs})).
  const std::size_t n = grid_.xs.size() * grid_.ys.size();
  std::vector<int> allTiles(n);
  for (std::size_t i = 0; i < n; ++i) allTiles[static_cast<std::size_t>(i)] = static_cast<int>(i);
  std::set<std::pair<int, int>> pairs;
  for (const TileJob& j : jobs) {
    if (j.tL >= 0 && j.kL >= 0) pairs.insert(std::make_pair(j.tL, j.kL));
    if (j.tR >= 0 && j.kR >= 0) pairs.insert(std::make_pair(j.tR, j.kR));
  }
  std::vector<CorrRequest> reqs;
  for (const auto& p : pairs) reqs.push_back(CorrRequest{CorrKey{p.first, p.second, 0, 0}, allTiles});
  compute(reqs);
  // Shared maps are built here on the calling thread (sharedMap inserts); the workers below only read them with at().
  for (const auto& p : pairs) sharedMap(p.first, p.second);

  // STEP 4: one parallelFor over jobs.
  pool_.parallelFor(static_cast<int>(jobs.size()), [&](int i, int) { runJob(i, jobs, out); });
  return out;
}

void Tiles::runJob(int i, const std::vector<TileJob>& jobs, std::vector<MovingTiles>& out) {
  // STEP 4 (n10_verify.py:296-372), one job.
  const TileJob& j = jobs[static_cast<std::size_t>(i)];
  MovingTiles& mt = out[static_cast<std::size_t>(i)];
  const int Hg = static_cast<int>(grid_.ys.size()), W = static_cast<int>(grid_.xs.size());
  const int hs = grid_.small / 2;

  // a. Shared grid = OR of the two neighbour maps; S0 = every shared tile square (centre - small/2 .. + small/2).
  // Lookup only: movingTiles() built these maps before the workers started.
  cv::Mat shared(Hg, W, CV_8U, cv::Scalar(0));
  if (j.tL >= 0 && j.kL >= 0) cv::bitwise_or(shared, sharedMaps_.at(std::make_pair(j.tL, j.kL)), shared);
  if (j.tR >= 0 && j.kR >= 0) cv::bitwise_or(shared, sharedMaps_.at(std::make_pair(j.tR, j.kR)), shared);
  if (cv::countNonZero(shared) == 0) return;  // no shared tile: no moving tiles, done with this job.

  cv::Mat s0(canvas_, CV_8U, cv::Scalar(0));
  for (int gy = 0; gy < Hg; ++gy) {
    for (int gx = 0; gx < W; ++gx) {
      if (shared.at<unsigned char>(gy, gx) == 0) continue;
      const int cy = grid_.ys[static_cast<std::size_t>(gy)], cx = grid_.xs[static_cast<std::size_t>(gx)];
      s0(cv::Range(cy - hs, cy + hs + 1), cv::Range(cx - hs, cx + hs + 1)).setTo(cv::Scalar::all(1));
    }
  }

  // b. Changed: plate changed between tL and t, OR between t and tR (n10_verify.py:234-243, :300-306).
  const cv::Mat lumaT = frames_.plateGrey(j.t);
  cv::Mat changed(canvas_, CV_8U, cv::Scalar(0));
  if (j.tL >= 0) {
    const cv::Mat ch = lumaChangeMask(frames_.plateGrey(j.tL), lumaT);
    cv::bitwise_or(changed, ch, changed);
  }
  if (j.tR >= 0) {
    const cv::Mat ch = lumaChangeMask(lumaT, frames_.plateGrey(j.tR));
    cv::bitwise_or(changed, ch, changed);
  }

  // c. Changed pixels within kChangedWithinWindows * small of S0, then area = (S0 OR near) dilated.
  // src: 0 inside S0, 255 outside (n10_verify.py:309, (~S0_pix) is non-zero only outside). s0 holds 0/1, so threshold.
  cv::Mat src;
  cv::threshold(s0, src, 0.5, 255, cv::THRESH_BINARY_INV);
  cv::Mat dist;
  cv::distanceTransform(src, dist, cv::DIST_L2, limits::kDistanceMaskSize);
  cv::Mat nearM;
  cv::compare(dist, limits::kChangedWithinWindows * grid_.small, nearM, cv::CMP_LE);
  cv::bitwise_and(nearM, changed, nearM);
  cv::Mat base;
  cv::bitwise_or(s0, nearM, base);
  const int dil = limits::changedDilateSize(grid_.small);
  const cv::Mat kernel = cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(dil, dil));
  cv::Mat area(canvas_, CV_8U);
  cv::dilate(base, area, kernel);

  // d. Evidence = area AND changed.
  cv::Mat evidence;
  cv::bitwise_and(area, changed, evidence);

  // e. Plate movement (n10_verify.py:246-264, :318-323): in = -plateFlow(t, prev), out = plateFlow(t, next).
  const std::vector<int>& real = frames_.realRows();
  int pos = -1;
  for (std::size_t p = 0; p < real.size(); ++p)
    if (real[p] == j.t) { pos = static_cast<int>(p); break; }
  const int tPrev = pos > 0 ? real[static_cast<std::size_t>(pos - 1)] : -1;
  const int tNext = (pos >= 0 && pos + 1 < static_cast<int>(real.size())) ? real[static_cast<std::size_t>(pos + 1)] : -1;
  if (tPrev < 0 && tNext < 0) return;  // no flow neighbour: no moving tiles.
  const cv::Mat vIn = tPrev >= 0 ? -frames_.plateFlow(j.t, tPrev) : cv::Mat();
  const cv::Mat vOut = tNext >= 0 ? frames_.plateFlow(j.t, tNext) : cv::Mat();

  cv::Mat vxPix(canvas_, CV_32F), vyPix(canvas_, CV_32F);
  {
    const float* in = vIn.empty() ? nullptr : vIn.ptr<float>();
    const float* out2 = vOut.empty() ? nullptr : vOut.ptr<float>();
    for (int y = 0; y < canvas_.height; ++y) {
      const float* rowIn = in ? in + 2 * static_cast<std::size_t>(y) * canvas_.width : nullptr;
      const float* rowOut = out2 ? out2 + 2 * static_cast<std::size_t>(y) * canvas_.width : nullptr;
      float* rowX = vxPix.ptr<float>(y);
      float* rowY = vyPix.ptr<float>(y);
      for (int x = 0; x < canvas_.width; ++x) {
        const float ix = rowIn ? rowIn[2 * x] : 0.0f, iy = rowIn ? rowIn[2 * x + 1] : 0.0f;
        const float ox = rowOut ? rowOut[2 * x] : 0.0f, oy = rowOut ? rowOut[2 * x + 1] : 0.0f;
        if (rowIn && rowOut) {
          const float mIn = std::hypot(ix, iy), mOut = std::hypot(ox, oy);
          const float dot = ix * ox + iy * oy;
          const float mx = std::max(mIn, mOut), mn = std::min(mIn, mOut);
          const bool agree = dot > limits::kFlowAgreeMinDot && mn >= limits::kFlowAgreeRatio * mx;
          const bool useIn = mIn >= mOut;
          rowX[x] = agree ? limits::kFlowMeanFactor * (ix + ox) : (useIn ? ix : ox);
          rowY[x] = agree ? limits::kFlowMeanFactor * (iy + oy) : (useIn ? iy : oy);
        } else if (rowOut) {
          rowX[x] = ox;
          rowY[x] = oy;
        } else {
          rowX[x] = ix;
          rowY[x] = iy;
        }
      }
    }
  }

  // f. Per tile (n10_verify.py:334-358): skip where area 0 at the centre or fewer than kTimingMinChangedFrac of the
  // small square is evidence; median movement over the evidence pixels; moving when mag >= kTimingMinFlowPx.
  cv::Mat integ;
  cv::integral(evidence, integ, CV_32F);
  std::vector<int> mov;
  std::vector<float> vxv, vyv;
  for (int gy = 0; gy < Hg; ++gy) {
    const int cy = grid_.ys[static_cast<std::size_t>(gy)];
    for (int gx = 0; gx < W; ++gx) {
      const int cx = grid_.xs[static_cast<std::size_t>(gx)];
      if (area.at<unsigned char>(cy, cx) == 0) continue;
      const int x0 = cx - hs, y0 = cy - hs;  // always inside the canvas: margin > hs (n10_verify.py:162)
      const float cnt = integ.at<float>(y0 + grid_.small, x0 + grid_.small) - integ.at<float>(y0, x0 + grid_.small) -
                        integ.at<float>(y0 + grid_.small, x0) + integ.at<float>(y0, x0);
      if (static_cast<double>(cnt) / (grid_.small * grid_.small) < limits::kTimingMinChangedFrac) continue;
      vxv.clear();
      vyv.clear();
      for (int y = y0; y < y0 + grid_.small; ++y) {
        const unsigned char* ev = evidence.ptr<unsigned char>(y);
        const float* px = vxPix.ptr<float>(y);
        const float* py = vyPix.ptr<float>(y);
        for (int x = x0; x < x0 + grid_.small; ++x)
          if (ev[x]) {
            vxv.push_back(px[x]);
            vyv.push_back(py[x]);
          }
      }
      const float vxm = medianOf(vxv), vym = medianOf(vyv);
      // float(np.hypot(vx_m, vy_m)) (n10_verify.py:349): the script computes it on Python floats, i.e. float64. The test
      // (n10_verify.py:350) uses that value; only the stored magnitude is float32.
      const double magD = std::hypot(static_cast<double>(vxm), static_cast<double>(vym));
      if (magD >= limits::kTimingMinFlowPx) {
        const float mag = static_cast<float>(magD);
        mov.push_back(gy * W + gx);
        mt.vx.at<float>(gy, gx) = vxm;
        mt.vy.at<float>(gy, gx) = vym;
        mt.m.at<float>(gy, gx) = mag;
      }
    }
  }

  // g. Area filter (n10_verify.py:360-365): keep only moving tiles whose centre is inside the area row; if that leaves
  // none, keep them all. vx, vy, m of removed tiles may stay.
  if (area_) {
    const cv::Mat am = area_(j.t);
    if (!am.empty()) {
      std::vector<int> keep;
      for (int idx : mov) {
        const int gy = idx / W, gx = idx - gy * W;
        if (am.at<unsigned char>(grid_.ys[static_cast<std::size_t>(gy)], grid_.xs[static_cast<std::size_t>(gx)]) != 0)
          keep.push_back(idx);
      }
      if (!keep.empty()) mov.swap(keep);
    }
  }

  // h. Count and timing.
  for (int idx : mov) mt.timing.at<unsigned char>(idx / W, idx - (idx / W) * W) = 1;
  mt.count = static_cast<int>(mov.size());
}

std::vector<PairCheck> Tiles::check(const std::vector<std::pair<int, int>>& pairs,
                                    const std::vector<const MovingTiles*>& moving) {
  // STEP 5 (n10_verify.py:753-780, :439-460): moving tiles only, one compute() call for all pairs and both directions
  // and both window sizes.
  std::vector<PairCheck> out(pairs.size());
  const int Hg = static_cast<int>(grid_.ys.size()), W = static_cast<int>(grid_.xs.size());
  std::vector<CorrRequest> reqs;
  std::vector<std::vector<int>> tiles(pairs.size());
  for (std::size_t i = 0; i < pairs.size(); ++i) {
    const MovingTiles* mt = moving[static_cast<std::size_t>(i)];
    if (mt == nullptr) continue;
    for (int gy = 0; gy < Hg; ++gy)
      for (int gx = 0; gx < W; ++gx)
        if (mt->timing.at<unsigned char>(gy, gx) != 0) tiles[i].push_back(gy * W + gx);
    if (tiles[i].empty()) continue;
    const int t = pairs[i].first, k = pairs[i].second;
    reqs.push_back(CorrRequest{CorrKey{t, k, 0, 0}, tiles[i]});
    reqs.push_back(CorrRequest{CorrKey{t, k, 1, 0}, tiles[i]});
    reqs.push_back(CorrRequest{CorrKey{t, k, 0, 1}, tiles[i]});
    reqs.push_back(CorrRequest{CorrKey{t, k, 1, 1}, tiles[i]});
  }
  compute(reqs);

  // STEP 6 (n10_verify.py:799-860): per-tile test, float, moving tiles only, everything else 0.
  const double scale = limits::pixelScale1080(canvas_.height);
  const float loc = static_cast<float>(limits::kLocAllowancePx1080 * scale);
  const float ceilMin = static_cast<float>(limits::kAbsCeilPx1080 * scale);
  for (std::size_t i = 0; i < pairs.size(); ++i) {
    PairCheck& pc = out[i];
    pc.validTa = cv::Mat(Hg, W, CV_8U, cv::Scalar(0));
    pc.validAt = cv::Mat(Hg, W, CV_8U, cv::Scalar(0));
    pc.failTa = cv::Mat(Hg, W, CV_8U, cv::Scalar(0));
    pc.failAt = cv::Mat(Hg, W, CV_8U, cv::Scalar(0));
    pc.alongTa = cv::Mat(Hg, W, CV_32F, cv::Scalar(0));
    pc.fracTa = cv::Mat(Hg, W, CV_32F, cv::Scalar(0));
    const MovingTiles* mt = moving[static_cast<std::size_t>(i)];
    if (mt == nullptr || tiles[i].empty()) continue;
    const int t = pairs[i].first, k = pairs[i].second;
    const auto& smallTA = corr_.find(CorrKey{t, k, 0, 0})->second.first;
    const auto& largeTA = corr_.find(CorrKey{t, k, 1, 0})->second.first;
    const auto& smallAT = corr_.find(CorrKey{t, k, 0, 1})->second.first;
    const auto& largeAT = corr_.find(CorrKey{t, k, 1, 1})->second.first;
    for (int idx : tiles[i]) {
      const int gy = idx / W, gx = idx - gy * W;
      const float m = mt->m.at<float>(gy, gx);
      const float guard = static_cast<float>(limits::kMotionGuard);
      const float ux = m > limits::kMotionGuard ? mt->vx.at<float>(gy, gx) / std::max(m, guard) : 1.0f;
      const float uy = m > limits::kMotionGuard ? mt->vy.at<float>(gy, gx) / std::max(m, guard) : 0.0f;
      const float thr1 = loc + static_cast<float>(limits::kTimingAllowanceFrac) * m;
      const float thr2 = std::max(ceilMin, static_cast<float>(limits::kAbsCeilFrac) * m);

      // TA (n10_verify.py:442-458): valid = f0 or f1; use the large one when f1 and (not f0 or large.c > small.c).
      const OcResult& s0 = smallTA[static_cast<std::size_t>(idx)];
      const OcResult& l0 = largeTA[static_cast<std::size_t>(idx)];
      const bool f0 = s0.ok && s0.c >= limits::kOcMinCorr && !s0.edge;
      const bool f1 = l0.ok && l0.c >= limits::kOcMinCorr && !l0.edge;
      const OcResult& use = (f1 && (!f0 || l0.c > s0.c)) ? l0 : s0;
      const float rx = use.ok ? use.rx : 0.0f, ry = use.ok ? use.ry : 0.0f;
      const float along = rx * ux + ry * uy;
      const float frac = std::fabs(along) / std::max(m, guard);
      pc.validTa.at<unsigned char>(gy, gx) = (f0 || f1) ? 1 : 0;
      pc.failTa.at<unsigned char>(gy, gx) =
          ((f0 || f1) && (std::fabs(along) > thr1 || std::fabs(along) > thr2)) ? 1 : 0;
      pc.alongTa.at<float>(gy, gx) = along;
      pc.fracTa.at<float>(gy, gx) = frac;

      // AT: the sign of rx and ry is flipped (n10_verify.py:780); not ok counts as 0.
      const OcResult& s1 = smallAT[static_cast<std::size_t>(idx)];
      const OcResult& l1 = largeAT[static_cast<std::size_t>(idx)];
      const bool g0 = s1.ok && s1.c >= limits::kOcMinCorr && !s1.edge;
      const bool g1 = l1.ok && l1.c >= limits::kOcMinCorr && !l1.edge;
      const OcResult& useAt = (g1 && (!g0 || l1.c > s1.c)) ? l1 : s1;
      const float rxAt = useAt.ok ? -useAt.rx : 0.0f, ryAt = useAt.ok ? -useAt.ry : 0.0f;
      const float alongAt = rxAt * ux + ryAt * uy;
      pc.validAt.at<unsigned char>(gy, gx) = (g0 || g1) ? 1 : 0;
      pc.failAt.at<unsigned char>(gy, gx) = ((g0 || g1) && (std::fabs(alongAt) > thr1 || std::fabs(alongAt) > thr2)) ? 1 : 0;
    }
  }
  return out;
}

double blockShare(const MovingTiles& moving, const PairCheck& pair) {
  // p2_apply.py:11: bad = tt & (ta | at | ~vta | ~vat). All masks are 0/1, so NOT is 1 - valid.
  cv::Mat ones(moving.timing.size(), CV_8U, cv::Scalar(1));
  cv::Mat notValidTa, notValidAt;
  cv::subtract(ones, pair.validTa, notValidTa);
  cv::subtract(ones, pair.validAt, notValidAt);
  cv::Mat any;
  cv::bitwise_or(pair.failTa, pair.failAt, any);
  cv::bitwise_or(any, notValidTa, any);
  cv::bitwise_or(any, notValidAt, any);
  cv::Mat bad;
  cv::bitwise_and(any, moving.timing, bad);
  // p2_apply.py:5: opening with a square kBlockOpenSize kernel (cv2.morphologyEx MORPH_OPEN, default border).
  const cv::Mat kernel = cv::Mat::ones(limits::kBlockOpenSize, limits::kBlockOpenSize, CV_8U);
  cv::Mat opened;
  cv::morphologyEx(bad, opened, cv::MORPH_OPEN, kernel);
  // p2_apply.py:6-7: largest connected area (background is label 0); 0 when there is none.
  cv::Mat labels, stats, centroids;
  const int count = cv::connectedComponentsWithStats(opened, labels, stats, centroids, limits::kBlockConnectivity);
  int largest = 0;
  for (int i = 1; i < count; ++i) largest = std::max(largest, stats.at<int>(i, cv::CC_STAT_AREA));
  // p2_apply.py:12: divided by the number of timing tiles, at least 1.
  const int timing = std::max(cv::countNonZero(moving.timing), 1);
  return static_cast<double>(largest) / timing;
}

std::vector<CertainCheck> checkCertainRows(Tiles& tiles, FirstPassResult& first) {
  // n10_verify.py:111, :115-125: certain rows and their files, taken once before any label changes.
  std::vector<int> certain;
  for (std::size_t r = 0; r < first.rows.size(); ++r)
    if (first.rows[r].certain() && first.rows[r].file >= 0) certain.push_back(static_cast<int>(r));
  std::vector<CertainCheck> out;
  if (certain.empty()) return out;

  // n10_verify.py:120-121, :124-125: the nearest OTHER certain row before and after, with its own file (-1 when none).
  std::vector<TileJob> jobs;
  std::vector<std::pair<int, int>> pairs;
  for (std::size_t i = 0; i < certain.size(); ++i) {
    TileJob j;
    j.t = certain[i];
    if (i > 0) {
      j.tL = certain[i - 1];
      j.kL = first.rows[static_cast<std::size_t>(j.tL)].file;
    }
    if (i + 1 < certain.size()) {
      j.tR = certain[i + 1];
      j.kR = first.rows[static_cast<std::size_t>(j.tR)].file;
    }
    jobs.push_back(j);
    pairs.push_back(std::make_pair(j.t, first.rows[static_cast<std::size_t>(j.t)].file));
  }

  // Part A for all rows in one call, then the per-tile test for all (row, own file) pairs in one call.
  std::vector<MovingTiles> moving = tiles.movingTiles(jobs);
  std::vector<const MovingTiles*> movingPtrs;
  movingPtrs.reserve(moving.size());
  for (const MovingTiles& m : moving) movingPtrs.push_back(&m);
  const std::vector<PairCheck> checks = tiles.check(pairs, movingPtrs);

  // p2_stage.py:9-13, p2_apply.py:18: share above kBlockCut fails; the failing row becomes FLAG and keeps its slot,
  // file and centre. A row without moving tiles has share 0 and stays certain.
  for (std::size_t i = 0; i < certain.size(); ++i) {
    CertainCheck c;
    c.row = certain[i];
    c.file = first.rows[static_cast<std::size_t>(c.row)].file;
    c.share = blockShare(moving[i], checks[i]);
    c.failed = c.share > limits::kBlockCut;
    if (c.failed) first.rows[static_cast<std::size_t>(c.row)].action = FirstAction::Flag;
    out.push_back(c);
  }
  return out;
}

}  // namespace shiftloom::ma::twopass
