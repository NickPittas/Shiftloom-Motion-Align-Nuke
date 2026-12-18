// SecondPass.cpp: check of certain frames and second pass of the MA2 two-pass method, port of n10_verify.py Parts A, B, the
// per-tile test of Part C, silence, lag and Part E, and of p3_final.py. Each step names its script line. Not ported: clusters, the
// bidirectional veto, no_oc_on_motion, count_independent_windows, across, Part D, debug output and npz files.
#include "engine/twopass/SecondPass.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <set>
#include <tuple>

#include <opencv2/imgproc.hpp>

#include "engine/perf/Common.h"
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

void Tiles::compute(const std::vector<CorrRequest>& requests, const StepSpan& span, bool offerLook) {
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

  StepTicker ticker(span, static_cast<int>(items.size()));
  pool_.parallelFor(static_cast<int>(items.size()), [&](int i, int worker) {
    const Item& it = items[static_cast<std::size_t>(i)];
    // Plan D12: the (row, file) pair being judged is offered as the live picture; a losing thread returns at once.
    if (offerLook && span.hooks && span.hooks->look) span.hooks->look->offer(frames_, it.key.t, it.key.k);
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
    ticker.tick();
  });
  ticker.finish();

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

std::vector<MovingTiles> Tiles::movingTiles(const std::vector<TileJob>& jobs, const StepSpan& span) {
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
  compute(reqs, span.part(0, 2));
  // Shared maps are built here on the calling thread (sharedMap inserts); the workers below only read them with at().
  for (const auto& p : pairs) sharedMap(p.first, p.second);

  // STEP 4: one parallelFor over jobs.
  StepTicker ticker(span.part(1, 2), static_cast<int>(jobs.size()));
  pool_.parallelFor(static_cast<int>(jobs.size()), [&](int i, int) {
    runJob(i, jobs, out);
    ticker.tick();
  });
  ticker.finish();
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
  cv::integral(evidence, integ, CV_32S);  // exact above 2^24 pixels, where CV_32F is not
  std::vector<int> mov;
  std::vector<float> vxv, vyv;
  for (int gy = 0; gy < Hg; ++gy) {
    const int cy = grid_.ys[static_cast<std::size_t>(gy)];
    for (int gx = 0; gx < W; ++gx) {
      const int cx = grid_.xs[static_cast<std::size_t>(gx)];
      if (area.at<unsigned char>(cy, cx) == 0) continue;
      const int x0 = cx - hs, y0 = cy - hs;  // always inside the canvas: margin > hs (n10_verify.py:162)
      const int cnt = integ.at<int>(y0 + grid_.small, x0 + grid_.small) - integ.at<int>(y0, x0 + grid_.small) -
                      integ.at<int>(y0 + grid_.small, x0) + integ.at<int>(y0, x0);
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
                                    const std::vector<const MovingTiles*>& moving, const StepSpan& span) {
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
  compute(reqs, span, true);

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

std::vector<CertainCheck> checkCertainRows(Tiles& tiles, FirstPassResult& first, const std::map<int, int>& manual,
                                           const LookHooks* hooks) {
  // n10_verify.py:111, :115-125: certain rows and their files, taken once before any label changes. A manual row (plan M6b) is a
  // certain neighbour with the user's file and is not tested; one whose first-pass action is Frozen is no neighbour.
  const int nRows = static_cast<int>(first.rows.size());
  struct Entry {
    int row;
    int file;
    bool manual;
  };
  std::map<int, Entry> byRow;
  for (int r = 0; r < nRows; ++r)
    if (first.rows[static_cast<std::size_t>(r)].certain() && first.rows[static_cast<std::size_t>(r)].file >= 0)
      byRow[r] = Entry{r, first.rows[static_cast<std::size_t>(r)].file, false};
  for (const auto& m : manual) {
    if (m.first < 0 || m.first >= nRows) perf::refuse("A manual match names a plate frame that does not exist.");
    if (first.rows[static_cast<std::size_t>(m.first)].action == FirstAction::Frozen) {
      byRow.erase(m.first);
      continue;
    }
    byRow[m.first] = Entry{m.first, m.second, true};
  }
  std::vector<Entry> certain;
  for (const auto& e : byRow) certain.push_back(e.second);
  std::vector<CertainCheck> out;
  beginStage(hooks);
  if (certain.empty()) return out;

  // n10_verify.py:120-121, :124-125: the nearest OTHER certain row before and after, with its own file (-1 when none).
  std::vector<TileJob> jobs;
  std::vector<std::pair<int, int>> pairs;
  std::vector<std::size_t> tested;  // index into `certain` of each job
  for (std::size_t i = 0; i < certain.size(); ++i) {
    if (certain[i].manual) continue;
    TileJob j;
    j.t = certain[i].row;
    if (i > 0) {
      j.tL = certain[i - 1].row;
      j.kL = certain[i - 1].file;
    }
    if (i + 1 < certain.size()) {
      j.tR = certain[i + 1].row;
      j.kR = certain[i + 1].file;
    }
    jobs.push_back(j);
    pairs.push_back(std::make_pair(j.t, certain[i].file));
    tested.push_back(i);
  }
  if (jobs.empty()) return out;

  // Part A for all rows in one call, then the per-tile test for all (row, own file) pairs in one call.
  const StepSpan span{hooks, 0.0, 1.0};
  std::vector<MovingTiles> moving = tiles.movingTiles(jobs, span.part(0, 2));
  std::vector<const MovingTiles*> movingPtrs;
  movingPtrs.reserve(moving.size());
  for (const MovingTiles& m : moving) movingPtrs.push_back(&m);
  const std::vector<PairCheck> checks = tiles.check(pairs, movingPtrs, span.part(1, 2));

  // p2_stage.py:9-13, p2_apply.py:18: share above kBlockCut fails; the failing row becomes FLAG and keeps its slot,
  // file and centre. A row without moving tiles has share 0 and stays certain.
  for (std::size_t i = 0; i < jobs.size(); ++i) {
    CertainCheck c;
    c.row = jobs[i].t;
    c.file = certain[tested[i]].file;
    c.share = blockShare(moving[i], checks[i]);
    c.failed = c.share > limits::kBlockCut;
    if (c.failed) first.rows[static_cast<std::size_t>(c.row)].action = FirstAction::Flag;
    out.push_back(c);
  }
  return out;
}

// ---- Second pass -----------------------------------------------------------------------------------------------------

namespace {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

// numpy add.reduce on a contiguous float32 array (loops.c.src pairwise_sum, block size 128), so np.mean(float32) is the same.
float pairwiseSum(const float* a, std::size_t n) {
  if (n < 8) {
    float res = 0.0f;
    for (std::size_t i = 0; i < n; ++i) res += a[i];
    return res;
  }
  if (n <= 128) {
    float r[8];
    for (int j = 0; j < 8; ++j) r[j] = a[j];
    std::size_t i = 8;
    for (; i < n - (n % 8); i += 8)
      for (int j = 0; j < 8; ++j) r[j] += a[i + static_cast<std::size_t>(j)];
    float res = ((r[0] + r[1]) + (r[2] + r[3])) + ((r[4] + r[5]) + (r[6] + r[7]));
    for (; i < n; ++i) res += a[i];
    return res;
  }
  std::size_t n2 = n / 2;
  n2 -= n2 % 8;
  return pairwiseSum(a, n2) + pairwiseSum(a + n2, n - n2);
}

// float(np.mean(float32 array)) (n10_verify.py:1148, :1157): float32 pairwise sum divided by the count, in float32.
double meanF32(const std::vector<float>& v) {
  return static_cast<double>(pairwiseSum(v.data(), v.size()) / static_cast<float>(v.size()));
}

// grad_xy (n10_verify.py:513-518): luma of the RGB picture (8 bit) as float32, Gaussian sigma, Sobel (ksize 3) divided by 8.
struct Grad {
  cv::Mat gx, gy;
};
Grad gradXY(const cv::Mat& rgb, double sigma) {
  cv::Mat g8, g;
  cv::cvtColor(rgb, g8, cv::COLOR_RGB2GRAY);
  g8.convertTo(g, CV_32F);
  cv::GaussianBlur(g, g, cv::Size(0, 0), sigma);
  Grad r;
  cv::Sobel(g, r.gx, CV_32F, 1, 0, limits::kSobelKsize);
  cv::Sobel(g, r.gy, CV_32F, 0, 1, limits::kSobelKsize);
  for (cv::Mat* m : {&r.gx, &r.gy})
    for (int y = 0; y < m->rows; ++y) {
      float* p = m->ptr<float>(y);
      for (int x = 0; x < m->cols; ++x) p[x] /= limits::kOcSobelScale;
    }
  return r;
}

// chain_flow (n10_verify.py:521-533): X, Y start at the pixel grid; each step adds the flow of the next pair, read at the
// current position (first step: as it is), linear interpolation, replicated border.
void chainFlow(const Frames& frames, const std::vector<int>& seq, const cv::Mat& gridX, const cv::Mat& gridY, cv::Mat& X,
               cv::Mat& Y) {
  X = gridX.clone();
  Y = gridY.clone();
  for (std::size_t i = 0; i + 1 < seq.size(); ++i) {
    const cv::Mat F = frames.plateFlow(seq[i], seq[i + 1]);
    cv::Mat ch[2];
    cv::split(F, ch);
    if (i == 0) {
      cv::add(X, ch[0], X);
      cv::add(Y, ch[1], Y);
    } else {
      cv::Mat dx, dy;
      cv::remap(ch[0], dx, X, Y, cv::INTER_LINEAR, cv::BORDER_REPLICATE);
      cv::remap(ch[1], dy, X, Y, cv::INTER_LINEAR, cv::BORDER_REPLICATE);
      cv::add(X, dx, X);
      cv::add(Y, dy, Y);
    }
  }
}

// fb_valid_mask (n10_verify.py:536-548): the map stays inside the picture and the way back (read with constant border
// kPartEBorderValue) lands within kPartEFbBasePx + kPartEFbFlowFrac x the length of the way there. float32 as numpy; CV_8U 0/1.
cv::Mat fbValid(const cv::Mat& mapX, const cv::Mat& mapY, const cv::Mat& revX, const cv::Mat& revY, const cv::Mat& gridX,
                const cv::Mat& gridY) {
  const int H = gridX.rows, W = gridX.cols;
  cv::Mat revDx, revDy, rx, ry;
  cv::subtract(revX, gridX, revDx);
  cv::subtract(revY, gridY, revDy);
  const cv::Scalar border = cv::Scalar::all(limits::kPartEBorderValue);
  cv::remap(revDx, rx, mapX, mapY, cv::INTER_LINEAR, cv::BORDER_CONSTANT, border);
  cv::remap(revDy, ry, mapX, mapY, cv::INTER_LINEAR, cv::BORDER_CONSTANT, border);
  cv::Mat out(H, W, CV_8U);
  for (int y = 0; y < H; ++y) {
    const float* mx = mapX.ptr<float>(y);
    const float* my = mapY.ptr<float>(y);
    const float* gx = gridX.ptr<float>(y);
    const float* gy = gridY.ptr<float>(y);
    const float* px = rx.ptr<float>(y);
    const float* py = ry.ptr<float>(y);
    unsigned char* o = out.ptr<unsigned char>(y);
    for (int x = 0; x < W; ++x) {
      const bool inB = mx[x] >= 0 && mx[x] <= static_cast<float>(W - 1) && my[x] >= 0 && my[x] <= static_cast<float>(H - 1);
      const float dx = mx[x] - gx[x], dy = my[x] - gy[x];
      const float fbErr = std::hypot(dx + px[x], dy + py[x]);
      const float fmag = std::hypot(dx, dy);
      const float thr = limits::kPartEFbBasePx + limits::kPartEFbFlowFrac * fmag;
      o[x] = (inB && fbErr <= thr) ? 1 : 0;
    }
  }
  return out;
}

// active_tile_pixel_mask (n10_verify.py:177-184): the small square of every active tile, cut at the picture edge. CV_8U 0/1.
cv::Mat tilePixels(const cv::Mat& tiles01, const TileGrid& g, cv::Size canvas) {
  cv::Mat mask = cv::Mat::zeros(canvas, CV_8U);
  const int hs = g.small / 2;
  for (int gy = 0; gy < tiles01.rows; ++gy)
    for (int gx = 0; gx < tiles01.cols; ++gx) {
      if (!tiles01.at<unsigned char>(gy, gx)) continue;
      const int cy = g.ys[static_cast<std::size_t>(gy)], cx = g.xs[static_cast<std::size_t>(gx)];
      mask(cv::Range(std::max(0, cy - hs), std::min(canvas.height, cy + hs + 1)),
           cv::Range(std::max(0, cx - hs), std::min(canvas.width, cx + hs + 1))).setTo(cv::Scalar::all(1));
    }
  return mask;
}

// mean over the mask (row-major, as numpy boolean indexing) of hypot(a1 - b1, a2 - b2), float32 (n10_verify.py:1042-1044, :1148).
bool maskedMean(const cv::Mat& a1, const cv::Mat& a2, const cv::Mat& b1, const cv::Mat& b2, const cv::Mat& mask, double& out) {
  std::vector<float> v;
  for (int y = 0; y < mask.rows; ++y) {
    const unsigned char* m = mask.ptr<unsigned char>(y);
    const float* pa1 = a1.ptr<float>(y);
    const float* pa2 = a2.ptr<float>(y);
    const float* pb1 = b1.ptr<float>(y);
    const float* pb2 = b2.ptr<float>(y);
    for (int x = 0; x < mask.cols; ++x)
      if (m[x]) v.push_back(std::hypot(pa1[x] - pb1[x], pa2[x] - pb2[x]));
  }
  if (v.empty()) return false;
  out = meanF32(v);
  return true;
}

// "%.2f" of Python (cand_details writes med_along with :.2f), parsed back: the value p3_final.py:28 compares.
double roundLag(double v) {
  const int digits = static_cast<int>(std::lround(-std::log10(limits::kLagRoundingPx)));
  char buf[400];
  std::snprintf(buf, sizeof buf, "%.*f", digits, v);
  return std::strtod(buf, nullptr);
}

std::string num(double v, int digits) {
  char buf[64];
  std::snprintf(buf, sizeof buf, "%.*f", digits, v);
  return buf;
}

// Everything the second pass knows about one uncertain row.
struct Plan {
  int t = -1, posT = -1;
  int tL = -1, kL = -1, tR = -1, kR = -1;
  int mi = -1;                 // index into the moving-tiles list
  std::vector<int> cands;      // ascending, unique files
  int dL = -1, dR = -1;        // distances in real-row positions
  bool eApplicable = false;
};

// Read-only data of Part E, built before any worker starts.
struct EShared {
  const Frames* frames = nullptr;
  const std::vector<int>* real = nullptr;
  const std::vector<int>* realPos = nullptr;
  const std::vector<int>* certFile = nullptr;  // file of every certain row, -1 otherwise
  cv::Mat gridX, gridY;                        // meshgrid of the picture (n10_verify.py:709)
};

using SideKey = std::tuple<int, int, char, int>;  // (tL, tR, side, step) as the script's side_ref_cache

// get_side_ref (n10_verify.py:1000-1060): how well the neighbour's own AI picture is predicted from the certain row `step`
// real positions beyond it, over the gap's timing tiles. NaN when unavailable. Pure function of its inputs.
double sideRef(const EShared& e, char side, int tN, int kN, int step, const cv::Mat& gapPix, const Grad& gN) {
  const std::vector<int>& real = *e.real;
  const int posN = (*e.realPos)[static_cast<std::size_t>(tN)];
  const int posO = side == 'L' ? posN - step : posN + step;
  if (posO < 0 || posO >= static_cast<int>(real.size())) return kNaN;
  const int tO = real[static_cast<std::size_t>(posO)];
  const int kO = (*e.certFile)[static_cast<std::size_t>(tO)];
  if (kO < 0) return kNaN;  // only a certain row serves as reference
  (void)kN;
  std::vector<int> seq;  // from the neighbour outwards
  if (side == 'L')
    for (int p = posN; p >= posO; --p) seq.push_back(real[static_cast<std::size_t>(p)]);
  else
    for (int p = posN; p <= posO; ++p) seq.push_back(real[static_cast<std::size_t>(p)]);
  const std::vector<int> back(seq.rbegin(), seq.rend());
  cv::Mat fx, fy, bx, by;
  chainFlow(*e.frames, seq, e.gridX, e.gridY, fx, fy);
  chainFlow(*e.frames, back, e.gridX, e.gridY, bx, by);
  cv::Mat fb = fbValid(fx, fy, bx, by, e.gridX, e.gridY);
  cv::Mat pred;
  cv::remap(e.frames->ai(kO), pred, fx, fy, cv::INTER_LINEAR, cv::BORDER_REPLICATE);
  const Grad gp = gradXY(pred, limits::kPartEGradSigma);
  cv::bitwise_and(fb, gapPix, fb);
  double v = kNaN;
  if (!maskedMean(gN.gx, gN.gy, gp.gx, gp.gy, fb, v)) return kNaN;
  return v;
}

}  // namespace

SecondPassResult runSecondPass(const Frames& frames, Tiles& tiles, const FirstPassResult& first, double filesPerRow,
                               const std::map<int, int>& manual, const std::function<std::string(int)>& rowName, RowPool& pool,
                               const LookHooks* hooks) {
  const int n = static_cast<int>(first.rows.size());
  if (n <= 0) perf::refuse("There are no plate frames.");
  auto nameOf = [&](int t) { return rowName ? rowName(t) : std::to_string(t); };
  const int nPictures = frames.pictureCount();
  if (nPictures <= 0) perf::refuse("There are no AI frames.");
  const int aiFiles = frames.lastFile(nPictures - 1) + 1;
  const std::vector<int>& real = frames.realRows();
  std::vector<int> realPos(static_cast<std::size_t>(n), -1);
  for (std::size_t i = 0; i < real.size(); ++i) {
    if (real[i] < 0 || real[i] >= n) perf::refuse("The plate frame lists do not agree.");
    realPos[static_cast<std::size_t>(real[i])] = static_cast<int>(i);
  }
  beginStage(hooks);
  const StepSpan span{hooks, 0.0, 1.0};

  // Certain rows: first pass Keep with a file (n10_verify.py:111) and manual rows with the user's file (plan M6b). A manual row
  // on a frozen row is no neighbour (it only goes to the key builder).
  std::vector<int> certFile(static_cast<std::size_t>(n), -1);
  std::vector<char> isManual(static_cast<std::size_t>(n), 0);
  for (int r : real) {
    const FirstRow& fr = first.rows[static_cast<std::size_t>(r)];
    if (fr.certain() && fr.file >= 0) certFile[static_cast<std::size_t>(r)] = fr.file;
  }
  for (const auto& m : manual) {
    if (m.first < 0 || m.first >= n) perf::refuse("A manual match names a plate frame that does not exist.");
    if (m.second < 0 || m.second >= aiFiles)
      perf::refuse("The manual match on plate " + nameOf(m.first) + " names an AI frame that does not exist.");
    isManual[static_cast<std::size_t>(m.first)] = 1;
    certFile[static_cast<std::size_t>(m.first)] = realPos[static_cast<std::size_t>(m.first)] >= 0 ? m.second : -1;
  }

  // Nearest certain row before and after every row (n10_verify.py:120-121, :132-133).
  std::vector<int> prevCertain(static_cast<std::size_t>(n), -1), nextCertain(static_cast<std::size_t>(n), -1);
  for (int r = 0, last = -1; r < n; ++r) {
    prevCertain[static_cast<std::size_t>(r)] = last;
    if (certFile[static_cast<std::size_t>(r)] >= 0) last = r;
  }
  for (int r = n - 1, next = -1; r >= 0; --r) {
    nextCertain[static_cast<std::size_t>(r)] = next;
    if (certFile[static_cast<std::size_t>(r)] >= 0) next = r;
  }

  // 1. Uncertain rows and their candidates (n10_verify.py:112, :128-151).
  std::vector<Plan> plans;
  for (int t : real) {
    const FirstRow& fr = first.rows[static_cast<std::size_t>(t)];
    if (certFile[static_cast<std::size_t>(t)] >= 0 || isManual[static_cast<std::size_t>(t)] || fr.action == FirstAction::NoAiFrame)
      continue;
    Plan p;
    p.t = t;
    p.posT = realPos[static_cast<std::size_t>(t)];
    p.tL = prevCertain[static_cast<std::size_t>(t)];
    p.tR = nextCertain[static_cast<std::size_t>(t)];
    p.kL = p.tL >= 0 ? certFile[static_cast<std::size_t>(p.tL)] : -1;
    p.kR = p.tR >= 0 ? certFile[static_cast<std::size_t>(p.tR)] : -1;
    std::set<int> g;
    if (p.kL >= 0 && p.kR >= 0) {
      const int gL = frames.groupOfFile(p.kL), gR = frames.groupOfFile(p.kR);
      for (int q = std::min(gL, gR); q <= std::max(gL, gR); ++q) g.insert(q);
    } else if (p.kL >= 0) {
      const int gL = frames.groupOfFile(p.kL);
      for (int q = gL; q < std::min(nPictures, gL + limits::kOpenSidePictures); ++q) g.insert(q);
    } else if (p.kR >= 0) {
      const int gR = frames.groupOfFile(p.kR);
      for (int q = std::max(0, gR - (limits::kOpenSidePictures - 1)); q <= gR; ++q) g.insert(q);
    }
    if (fr.file >= 0) g.insert(frames.groupOfFile(fr.file));
    for (int q : g) {
      const int f = frames.firstFile(q);
      if (!frames.rawFile(f)) p.cands.push_back(f);
    }
    if (p.tL >= 0) p.dL = p.posT - realPos[static_cast<std::size_t>(p.tL)];
    if (p.tR >= 0) p.dR = realPos[static_cast<std::size_t>(p.tR)] - p.posT;
    plans.push_back(std::move(p));
  }

  SecondPassResult result;
  result.rows.assign(static_cast<std::size_t>(n), SecondPassRow());

  // 2. Part A for every uncertain row in one call, Part B and the per-tile test for every (row, candidate) pair in one call.
  std::vector<TileJob> jobs;
  jobs.reserve(plans.size());
  for (std::size_t i = 0; i < plans.size(); ++i) {
    plans[i].mi = static_cast<int>(i);
    jobs.push_back(TileJob{plans[i].t, plans[i].tL, plans[i].kL, plans[i].tR, plans[i].kR});
  }
  std::vector<MovingTiles> moving = tiles.movingTiles(jobs, span.part(0, 3));
  std::vector<std::pair<int, int>> pairs;
  std::vector<const MovingTiles*> movingPtrs;
  std::vector<std::size_t> pairStart(plans.size() + 1, 0);
  for (std::size_t i = 0; i < plans.size(); ++i) {
    pairStart[i] = pairs.size();
    for (int k : plans[i].cands) {
      pairs.push_back(std::make_pair(plans[i].t, k));
      movingPtrs.push_back(&moving[i]);
    }
  }
  pairStart[plans.size()] = pairs.size();
  const std::vector<PairCheck> checks = tiles.check(pairs, movingPtrs, span.part(1, 3));
  pool.poll();

  // 3. Silence, lag and block share per candidate (n10_verify.py:820-925). H of the lag limit is the picture height.
  const int canvasH = tiles.canvas().height;
  const double lagPx = limits::kLagMaxPx1080 * limits::pixelScale1080(canvasH);
  for (std::size_t i = 0; i < plans.size(); ++i) {
    const Plan& p = plans[i];
    const MovingTiles& mt = moving[i];
    std::vector<CandidateResult>& out = result.rows[static_cast<std::size_t>(p.t)].candidates;
    out.assign(p.cands.size(), CandidateResult());
    for (std::size_t j = 0; j < p.cands.size(); ++j) {
      const PairCheck& pc = checks[pairStart[i] + j];
      CandidateResult& cr = out[j];
      cr.file = p.cands[j];
      cr.timingTiles = mt.count;
      cr.blockShare = blockShare(mt, pc);  // p3_final.py:11-12 shares(); 0 without moving tiles
      // Valid TA tiles: |along| and the share of the local motion, float32 (n10_verify.py:849-851, :913-916).
      std::vector<float> absAlong, frac;
      for (int gy = 0; gy < pc.validTa.rows; ++gy)
        for (int gx = 0; gx < pc.validTa.cols; ++gx)
          if (pc.validTa.at<unsigned char>(gy, gx)) {
            absAlong.push_back(std::fabs(pc.alongTa.at<float>(gy, gx)));
            frac.push_back(pc.fracTa.at<float>(gy, gx));
          }
      cr.usableTa = static_cast<int>(absAlong.size());
      if (!absAlong.empty()) {
        cr.medAlongPx = static_cast<double>(medianOf(absAlong));
        cr.medAlongFrac = static_cast<double>(medianOf(frac));
      }
      if (cr.timingTiles > 0) {
        cr.usableShare = static_cast<double>(cr.usableTa) / static_cast<double>(cr.timingTiles);  // :893
        cr.silence = cr.usableShare < limits::kMinUsableFrac;                                    // :907
        cr.lag = std::isfinite(cr.medAlongPx) && std::isfinite(cr.medAlongFrac) && cr.medAlongFrac > limits::kLagMaxFrac &&
                 cr.medAlongPx > lagPx;                                                          // :912-917
      }
    }
  }

  // 4. Part E (n10_verify.py:980-1185).
  EShared es;
  es.frames = &frames;
  es.real = &real;
  es.realPos = &realPos;
  es.certFile = &certFile;
  const cv::Size canvas = tiles.canvas();
  es.gridX = cv::Mat(canvas, CV_32F);
  es.gridY = cv::Mat(canvas, CV_32F);
  for (int y = 0; y < canvas.height; ++y) {
    float* gx = es.gridX.ptr<float>(y);
    float* gy = es.gridY.ptr<float>(y);
    for (int x = 0; x < canvas.width; ++x) {
      gx[x] = static_cast<float>(x);
      gy[x] = static_cast<float>(y);
    }
  }
  const TileGrid& grid = tiles.grid();

  // Union of the moving tiles of every uncertain row per gap (n10_verify.py:1000-1008), at tile level (small).
  std::map<std::pair<int, int>, cv::Mat> gapTiles;
  for (const Plan& p : plans) {
    const std::pair<int, int> key(p.tL, p.tR);
    auto it = gapTiles.find(key);
    if (it == gapTiles.end())
      gapTiles.emplace(key, moving[static_cast<std::size_t>(p.mi)].timing.clone());
    else
      cv::bitwise_or(it->second, moving[static_cast<std::size_t>(p.mi)].timing, it->second);
  }

  // Skip rules (n10_verify.py:1075-1083); a skipped row passes with "not applicable".
  std::vector<std::size_t> appl;  // rows that run Part E and have candidates
  for (std::size_t i = 0; i < plans.size(); ++i) {
    Plan& p = plans[i];
    const bool hasL = p.tL >= 0, hasR = p.tR >= 0;
    const int gap = hasL && hasR ? p.tR - p.tL : 999;
    const bool skip = moving[i].count == 0 || (!hasL && !hasR) || (hasL && hasR && gap > limits::kPartEMaxGap) ||
                      (hasL && !hasR && p.dL > limits::kPartEMaxGap) || (hasR && !hasL && p.dR > limits::kPartEMaxGap);
    p.eApplicable = !skip;
    if (!skip && !p.cands.empty()) appl.push_back(i);
  }

  StepTicker eTicker(span.part(2, 3), static_cast<int>(appl.size()));
  std::map<int, Grad> gradCache;       // candidate and neighbour gradients, kept while the next batch still needs them
  std::map<SideKey, double> refCache;  // side references, computed once
  const std::size_t batchRows = static_cast<std::size_t>(std::max(1, pool.threads()));
  auto sameGap = [&](const Plan& a, const Plan& b) { return a.tL == b.tL && a.tR == b.tR; };
  for (std::size_t b = 0; b < appl.size();) {
    // A batch is whole gaps, at least one worker's worth of rows: peak memory follows the batch, not the shot.
    std::size_t e = b;
    while (e < appl.size() && e - b < batchRows) {
      std::size_t g = e;
      while (g < appl.size() && sameGap(plans[appl[g]], plans[appl[e]])) ++g;
      e = g;
    }
    // Pixel mask of the gap union (n10_verify.py:1010-1013).
    std::map<std::pair<int, int>, cv::Mat> gapPix;
    std::set<int> need;
    for (std::size_t q = b; q < e; ++q) {
      const Plan& p = plans[appl[q]];
      const std::pair<int, int> key(p.tL, p.tR);
      if (!gapPix.count(key)) gapPix.emplace(key, tilePixels(gapTiles.at(key), grid, canvas));
      need.insert(p.cands.begin(), p.cands.end());
      if (p.kL >= 0) need.insert(p.kL);
      if (p.kR >= 0) need.insert(p.kR);
    }
    // Gradients of the files this batch uses (get_a_grad, :991-995); missing ones in one parallelFor, one element each.
    for (auto it = gradCache.begin(); it != gradCache.end();) it = need.count(it->first) ? std::next(it) : gradCache.erase(it);
    std::vector<int> missing;
    for (int f : need)
      if (!gradCache.count(f)) missing.push_back(f);
    std::vector<Grad> made(missing.size());
    pool.parallelFor(static_cast<int>(missing.size()), [&](int i, int) {
      made[static_cast<std::size_t>(i)] = gradXY(frames.ai(missing[static_cast<std::size_t>(i)]), limits::kPartEGradSigma);
    });
    for (std::size_t i = 0; i < missing.size(); ++i) gradCache.emplace(missing[i], std::move(made[i]));

    // Side references not seen yet (:1115-1116 get_side_ref), one parallelFor, one double each.
    struct RefJob {
      SideKey key;
      int tN, kN, step;
    };
    std::vector<RefJob> refJobs;
    std::set<SideKey> queued;
    for (std::size_t q = b; q < e; ++q) {
      const Plan& p = plans[appl[q]];
      if (p.tL >= 0) {
        const SideKey k(p.tL, p.tR, 'L', p.dL);
        if (!refCache.count(k) && queued.insert(k).second) refJobs.push_back(RefJob{k, p.tL, p.kL, p.dL});
      }
      if (p.tR >= 0) {
        const SideKey k(p.tL, p.tR, 'R', p.dR);
        if (!refCache.count(k) && queued.insert(k).second) refJobs.push_back(RefJob{k, p.tR, p.kR, p.dR});
      }
    }
    std::vector<double> refVals(refJobs.size(), kNaN);
    pool.parallelFor(static_cast<int>(refJobs.size()), [&](int i, int) {
      const RefJob& rj = refJobs[static_cast<std::size_t>(i)];
      refVals[static_cast<std::size_t>(i)] = sideRef(es, std::get<2>(rj.key), rj.tN, rj.kN, rj.step,
                                                     gapPix.at(std::make_pair(std::get<0>(rj.key), std::get<1>(rj.key))),
                                                     gradCache.at(rj.kN));
    });
    for (std::size_t i = 0; i < refJobs.size(); ++i) refCache.emplace(refJobs[i].key, refVals[i]);

    // The rows of the batch side by side; each writes only the candidates of its own row.
    pool.parallelFor(static_cast<int>(e - b), [&](int i, int) {
      const Plan& p = plans[appl[b + static_cast<std::size_t>(i)]];
      std::vector<CandidateResult>& out = result.rows[static_cast<std::size_t>(p.t)].candidates;
      const bool hasL = p.tL >= 0, hasR = p.tR >= 0;
      const double refL = hasL ? refCache.at(SideKey(p.tL, p.tR, 'L', p.dL)) : kNaN;
      const double refR = hasR ? refCache.at(SideKey(p.tL, p.tR, 'R', p.dR)) : kNaN;

      // Broken-side rule (:1095-1108): a side whose reference is more than kPartEBrokenRatio x the other's is skipped.
      bool leftBroken = false, rightBroken = false;
      char brokenSide = '-';
      if (std::isfinite(refL) && std::isfinite(refR)) {
        if (refL > limits::kPartEBrokenRatio * refR) {
          leftBroken = true;
          brokenSide = 'L';
        } else if (refR > limits::kPartEBrokenRatio * refL) {
          rightBroken = true;
          brokenSide = 'R';
        }
      }
      const bool useL = std::isfinite(refL) && !leftBroken;
      const bool useR = std::isfinite(refR) && !rightBroken;

      // The neighbour's AI picture warped to this row (:1110-1138), its gradient, and the valid mask.
      Grad gpL, gpR;
      cv::Mat mL, mR;
      if (useL) {
        std::vector<int> seqLt;
        for (int q = realPos[static_cast<std::size_t>(p.tL)]; q <= p.posT; ++q) seqLt.push_back(real[static_cast<std::size_t>(q)]);
        const std::vector<int> seqtL(seqLt.rbegin(), seqLt.rend());
        cv::Mat ax, ay, bx, by;
        chainFlow(frames, seqtL, es.gridX, es.gridY, ax, ay);
        chainFlow(frames, seqLt, es.gridX, es.gridY, bx, by);
        mL = fbValid(ax, ay, bx, by, es.gridX, es.gridY);
        cv::Mat pred;
        cv::remap(frames.ai(p.kL), pred, ax, ay, cv::INTER_LINEAR, cv::BORDER_REPLICATE);
        gpL = gradXY(pred, limits::kPartEGradSigma);
      }
      if (useR) {
        std::vector<int> seqtR;
        for (int q = p.posT; q <= realPos[static_cast<std::size_t>(p.tR)]; ++q) seqtR.push_back(real[static_cast<std::size_t>(q)]);
        const std::vector<int> seqRt(seqtR.rbegin(), seqtR.rend());
        cv::Mat ax, ay, bx, by;
        chainFlow(frames, seqtR, es.gridX, es.gridY, ax, ay);
        chainFlow(frames, seqRt, es.gridX, es.gridY, bx, by);
        mR = fbValid(ax, ay, bx, by, es.gridX, es.gridY);
        cv::Mat pred;
        cv::remap(frames.ai(p.kR), pred, ax, ay, cv::INTER_LINEAR, cv::BORDER_REPLICATE);
        gpR = gradXY(pred, limits::kPartEGradSigma);
      }
      // Evaluation area: the row's own moving tiles AND the valid mask (:1141-1143).
      const cv::Mat timingPix = tilePixels(moving[static_cast<std::size_t>(p.mi)].timing, grid, canvas);
      cv::Mat evalL, evalR;
      bool hasEvalL = false, hasEvalR = false;
      if (useL) {
        cv::bitwise_and(timingPix, mL, evalL);
        hasEvalL = cv::countNonZero(evalL) > 0;
      }
      if (useR) {
        cv::bitwise_and(timingPix, mR, evalR);
        hasEvalR = cv::countNonZero(evalR) > 0;
      }

      for (std::size_t j = 0; j < p.cands.size(); ++j) {
        CandidateResult& cr = out[j];
        const Grad& gk = gradCache.at(p.cands[j]);
        struct Side {
          char name;
          double score, ref, ratio;
        };
        std::vector<Side> active;
        double ratioL = kNaN, ratioR = kNaN;
        if (hasEvalL) {
          double sc = 0;
          maskedMean(gk.gx, gk.gy, gpL.gx, gpL.gy, evalL, sc);
          ratioL = sc / std::max(refL, limits::kPartEGuard);
          active.push_back(Side{'L', sc, refL, ratioL});
        }
        if (hasEvalR) {
          double sc = 0;
          maskedMean(gk.gx, gk.gy, gpR.gx, gpR.gy, evalR, sc);
          ratioR = sc / std::max(refR, limits::kPartEGuard);
          active.push_back(Side{'R', sc, refR, ratioR});
        }
        cr.partEBroken = brokenSide;
        cr.partERatioL = ratioL;
        cr.partERatioR = ratioR;
        if (active.empty()) {
          cr.partE = PartEState::NotApplicable;  // :1156-1162 passes
        } else {
          const Side* best = &active[0];
          bool pass = false;
          for (const Side& sd : active) {
            if (sd.ratio < best->ratio) best = &sd;
            if (sd.score <= limits::kPartERefMult * sd.ref) pass = true;  // :1162
          }
          cr.partE = pass ? PartEState::Pass : PartEState::Fail;
          cr.partESide = best->name;
          cr.partEScore = best->score;
          cr.partERef = best->ref;
          cr.partERatio = best->ratio;
        }
      }
      eTicker.tick();
    });
    pool.poll();
    b = e;
  }
  eTicker.finish();

  // 5. The decision (p3_final.py:28-33, :39 is buildKeys): per candidate, then the passing one with the smallest median |along|.
  const int lagDigits = static_cast<int>(std::lround(-std::log10(limits::kLagRoundingPx)));
  for (const Plan& p : plans) {
    SecondPassRow& row = result.rows[static_cast<std::size_t>(p.t)];
    row.source = RowSource::SecondPass;
    int win = -1;
    double winLag = 0;
    int nPassed = 0;
    for (std::size_t j = 0; j < row.candidates.size(); ++j) {
      CandidateResult& c = row.candidates[j];
      c.passed = !c.silence && !c.lag && c.partE != PartEState::Fail && c.blockShare <= limits::kBlockCut;  // :32
      if (!c.passed) continue;
      ++nPassed;
      // Lag value for ranking (:31): a candidate without a usable median ranks with kNoTimingLag.
      const double lagValue = roundLag(std::isfinite(c.medAlongPx) ? c.medAlongPx : limits::kNoTimingLag);
      if (win < 0 || lagValue < winLag) {  // ascending files: a tie keeps the lower file (:33)
        win = static_cast<int>(j);
        winLag = lagValue;
      }
    }
    if (win >= 0) row.file = row.candidates[static_cast<std::size_t>(win)].file;

    // Reason text for the report.
    if (row.candidates.empty()) {
      row.reason = "no candidate AI frame";
    } else if (win >= 0) {
      const CandidateResult& c = row.candidates[static_cast<std::size_t>(win)];
      row.reason = "AI " + std::to_string(c.file) + " passed";
      if (c.timingTiles == 0) {
        row.reason += " (no moving area)";
      } else {
        row.reason += " (usable " + num(c.usableShare * 100.0, 0) + "%, lag " + num(c.medAlongPx, lagDigits) + " px, block " +
                      num(c.blockShare, 2);
        if (c.partE != PartEState::NotApplicable)
          row.reason += ", warp " + std::string(1, c.partESide) + " " + num(c.partERatio, 2) + "x";
        row.reason += ")";
      }
      if (nPassed > 1) row.reason += "; " + std::to_string(nPassed) + " passed";
    } else {
      row.reason = "no candidate passed [";
      for (std::size_t j = 0; j < row.candidates.size(); ++j) {
        const CandidateResult& c = row.candidates[j];
        std::string why;
        auto add = [&](const std::string& w) { why += (why.empty() ? "" : " + ") + w; };
        if (c.silence) add("silence " + num(c.usableShare * 100.0, 0) + "%");
        if (c.lag) add("lag " + num(c.medAlongPx, lagDigits) + " px");
        if (c.partE == PartEState::Fail) add("warp " + std::string(1, c.partESide) + " " + num(c.partERatio, 2) + "x");
        if (c.blockShare > limits::kBlockCut) add("block " + num(c.blockShare, 2));
        row.reason += (j ? "; " : "") + std::to_string(c.file) + ": " + why;
      }
      row.reason += "]";
    }
  }

  // 6. Keys (M6): certain rows keep their first-pass file, uncertain rows the winner or none, manual rows the user's file.
  KeyInput ki;
  ki.filesPerRow = filesPerRow;
  ki.rowName = rowName;
  ki.edge = [&first](int row, int file) { return first.edge(row, file); };
  ki.rows.assign(static_cast<std::size_t>(n), KeyInput::Row());
  ki.groupOfFile.resize(static_cast<std::size_t>(aiFiles));
  ki.rawFile.resize(static_cast<std::size_t>(aiFiles));
  for (int f = 0; f < aiFiles; ++f) {
    ki.groupOfFile[static_cast<std::size_t>(f)] = frames.groupOfFile(f);
    ki.rawFile[static_cast<std::size_t>(f)] = frames.rawFile(f);
  }
  // Rows before the AI video starts (slot offset above 0, no AI frame, not manual) go to the key builder like frozen rows: no key,
  // no spacing. They are marked NoAi afterwards and reported as a stretch without an AI picture.
  std::vector<char> beforeAi(static_cast<std::size_t>(n), 0);
  for (int t = 0; t < first.slotOffset && t < n; ++t)
    if (first.rows[static_cast<std::size_t>(t)].action == FirstAction::NoAiFrame && !isManual[static_cast<std::size_t>(t)])
      beforeAi[static_cast<std::size_t>(t)] = 1;
  for (int t = 0; t < n; ++t) {
    KeyInput::Row& kr = ki.rows[static_cast<std::size_t>(t)];
    SecondPassRow& row = result.rows[static_cast<std::size_t>(t)];
    kr.frozen = frames.frozen(t) || beforeAi[static_cast<std::size_t>(t)];
    if (isManual[static_cast<std::size_t>(t)]) {
      kr.manual = true;
      kr.file = manual.at(t);
      row.source = RowSource::Manual;
      row.file = kr.file;
      row.reason = "manual match";
    } else if (certFile[static_cast<std::size_t>(t)] >= 0) {
      kr.file = certFile[static_cast<std::size_t>(t)];
      row.source = RowSource::Certain;
      row.file = kr.file;
      row.reason = "kept by the first pass";
    } else if (row.source == RowSource::SecondPass) {
      kr.file = row.file;
    } else {
      row.source = RowSource::None;
      row.reason = frames.frozen(t) ? "frozen copy of the frame before" : "no AI frame";
    }
  }
  result.keys = buildKeys(ki);
  std::vector<std::pair<int, int>> stretches = result.keys.noAi;
  for (int t = 0; t < n; ++t) {
    if (!beforeAi[static_cast<std::size_t>(t)]) continue;
    result.keys.rows[static_cast<std::size_t>(t)].kind = RowKind::NoAi;
    stretches.emplace_back(t, t);  // merged below with its neighbours and with the builder's own stretches
  }
  std::sort(stretches.begin(), stretches.end());
  result.keys.noAi.clear();
  for (const auto& s : stretches) {
    if (!result.keys.noAi.empty() && s.first <= result.keys.noAi.back().second + 1)
      result.keys.noAi.back().second = std::max(result.keys.noAi.back().second, s.second);
    else
      result.keys.noAi.push_back(s);
  }
  return result;
}

}  // namespace shiftloom::ma::twopass
