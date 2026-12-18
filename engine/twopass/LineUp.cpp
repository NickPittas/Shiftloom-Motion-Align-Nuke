// LineUp.cpp: stage M7 of the MA2 two-pass method. Ports mp_line.py, mp_follow.py, refine.py, mp_apply.py (matrix and slot offset)
// and mp_witness3.py (before the pictures are drawn); folder ma2-precision-test/results-ref/scripts. The warp built here is for
// ANALYSIS ONLY (see LineUp.h). "r" of the scripts is rowsPerFile; "A" is the AI file index, "t" the plate row index (all rows).
// Python round() rounds halves to even: std::nearbyint. Random numbers: std::mt19937 raw output modulo the count (std
// distributions differ between compilers). Every parallel loop writes its own element, so the result does not depend on the
// thread count.
#include "engine/twopass/LineUp.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <random>
#include <utility>

#include <opencv2/imgproc.hpp>

#include "engine/perf/Common.h"
#include "engine/twopass/Limits.h"

namespace shiftloom::ma::twopass {
namespace {

namespace lim = limits;

// Rounds of refitting until the inliers stop changing, so the result does not depend on the random draw.
inline constexpr int kRansacSettleRounds = 50;
constexpr int kPts = lim::kLineUpEndPoint - lim::kLineUpFirstPoint;  // mp_line.py:5 (J = range(5,23)): 18 points
static_assert(kPts == static_cast<int>(perf::kTrackPoints), "line-up points are the tracker points 5..22");
constexpr int kSlips = 2 * lim::kFollowTimeWindow + 1;                // mp_follow.py:29 (2R+1)
// mp_witness3.py:7 and :13 use 1e9 and 1e8: an edge below this has a cost, otherwise the file has none for that row.
constexpr double kHasEdgeBelow = 1e8;

// numpy median of a list: the middle value, or the mean of the two middle values.
double median(std::vector<double> v) {
  std::sort(v.begin(), v.end());
  const std::size_t n = v.size();
  return n % 2 == 1 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2.0;
}

int pyRound(double x) { return static_cast<int>(std::nearbyint(x)); }  // Python round(): halves to even

// ---- Step 1: similarity RANSAC (D2: replaces cv2.estimateAffinePartial2D, mp_line.py:19) ----------------------------------------

struct Pt {
  float x = 0, y = 0;
};

// [a -b tx; b a ty]
struct Sim {
  double a = 1, b = 0, tx = 0, ty = 0;
  double errX(const Pt& p, const Pt& q) const { return a * p.x - b * p.y + tx - q.x; }
  double errY(const Pt& p, const Pt& q) const { return b * p.x + a * p.y + ty - q.y; }
};

// OpenCV RANSACUpdateNumIters (modelPoints = 2): the number of iterations still needed after a better model.
int ransacIters(double confidence, double outlierShare, int maxIters) {
  const double p = std::min(std::max(confidence, 0.0), 1.0);
  const double ep = std::min(std::max(outlierShare, 0.0), 1.0);
  double num = std::max(1.0 - p, std::numeric_limits<double>::min());
  const double denom = 1.0 - std::pow(1.0 - ep, 2);
  if (denom < std::numeric_limits<double>::min()) return 0;
  num = std::log(num);
  const double den = std::log(denom);
  return den >= 0 || -num >= maxIters * (-den) ? maxIters : static_cast<int>(std::nearbyint(num / den));
}

// Least squares similarity of the pairs whose mask is set (closed form). False when fewer than 2 points or no spread.
bool fitSimilarity(const std::vector<Pt>& P, const std::vector<Pt>& Q, const std::vector<char>& use, Sim& out) {
  double n = 0, pmx = 0, pmy = 0, qmx = 0, qmy = 0;
  for (std::size_t i = 0; i < P.size(); ++i) {
    if (!use[i]) continue;
    n += 1;
    pmx += P[i].x; pmy += P[i].y; qmx += Q[i].x; qmy += Q[i].y;
  }
  if (n < 2) return false;
  pmx /= n; pmy /= n; qmx /= n; qmy /= n;
  double dot = 0, cross = 0, nn = 0;
  for (std::size_t i = 0; i < P.size(); ++i) {
    if (!use[i]) continue;
    const double px = P[i].x - pmx, py = P[i].y - pmy, qx = Q[i].x - qmx, qy = Q[i].y - qmy;
    dot += px * qx + py * qy;
    cross += px * qy - py * qx;
    nn += px * px + py * py;
  }
  if (!(nn > 0)) return false;
  out.a = dot / nn;
  out.b = cross / nn;
  out.tx = qmx - (out.a * pmx - out.b * pmy);
  out.ty = qmy - (out.b * pmx + out.a * pmy);
  return true;
}

// RANSAC with 2-point samples, then least squares on the inliers of the best model. That fit is refitted on its own inliers
// until the inliers stop changing (at most kRansacSettleRounds rounds), so the result does not depend on the random draw.
// inl = the inliers of the last accepted fit. Best model = most inliers, first one wins a tie (as OpenCV). Degenerate samples
// are skipped (they still count as an iteration).
bool ransacSimilarity(const std::vector<Pt>& P, const std::vector<Pt>& Q, double thr, Sim& result, std::vector<char>& inl) {
  const std::size_t n = P.size();
  if (n < 2) return false;
  std::mt19937 rng(static_cast<std::uint32_t>(lim::kRansacSeed));
  const double thr2 = thr * thr;
  int niters = lim::kRansacIters;
  std::size_t maxGood = 0;
  Sim best;
  for (int iter = 0; iter < niters; ++iter) {
    const std::size_t i = static_cast<std::size_t>(rng()) % n;
    std::size_t j = static_cast<std::size_t>(rng()) % n;
    while (j == i) j = static_cast<std::size_t>(rng()) % n;
    const double dpx = static_cast<double>(P[j].x) - P[i].x, dpy = static_cast<double>(P[j].y) - P[i].y;
    const double dqx = static_cast<double>(Q[j].x) - Q[i].x, dqy = static_cast<double>(Q[j].y) - Q[i].y;
    const double dd = dpx * dpx + dpy * dpy;
    if (!(dd > 0)) continue;  // degenerate sample
    Sim m;
    m.a = (dpx * dqx + dpy * dqy) / dd;
    m.b = (dpx * dqy - dpy * dqx) / dd;
    if (m.a == 0 && m.b == 0) continue;  // degenerate sample
    m.tx = Q[i].x - (m.a * P[i].x - m.b * P[i].y);
    m.ty = Q[i].y - (m.b * P[i].x + m.a * P[i].y);
    std::size_t good = 0;
    for (std::size_t k = 0; k < n; ++k) {
      const double ex = m.errX(P[k], Q[k]), ey = m.errY(P[k], Q[k]);
      if (ex * ex + ey * ey <= thr2) ++good;
    }
    if (good > std::max<std::size_t>(maxGood, 1)) {
      maxGood = good;
      best = m;
      niters = ransacIters(lim::kRansacConfidence, static_cast<double>(n - good) / static_cast<double>(n), niters);
    }
  }
  if (maxGood < 2) return false;
  inl.assign(n, 0);
  for (std::size_t k = 0; k < n; ++k) {
    const double ex = best.errX(P[k], Q[k]), ey = best.errY(P[k], Q[k]);
    inl[k] = (ex * ex + ey * ey <= thr2) ? 1 : 0;
  }
  if (!fitSimilarity(P, Q, inl, result)) return false;
  // Settle: mark the inliers of the current fit, refit on them, and repeat until the marks stop changing.
  std::vector<char> marks(n, 0);
  for (int round = 0; round < kRansacSettleRounds; ++round) {
    std::size_t marked = 0;
    bool same = true;
    for (std::size_t k = 0; k < n; ++k) {
      const double ex = result.errX(P[k], Q[k]), ey = result.errY(P[k], Q[k]);
      marks[k] = (ex * ex + ey * ey <= thr2) ? 1 : 0;
      if (marks[k]) ++marked;
      if (marks[k] != inl[k]) same = false;
    }
    if (same) break;
    if (marked < 2) break;  // keep the previous fit and inliers
    Sim refit;
    if (!fitSimilarity(P, Q, marks, refit)) break;  // keep the previous fit and inliers
    inl = marks;
    result = refit;
  }
  return true;
}

struct OffsetResult {
  bool ok = false;
  double score = 0;
  Sim m;
  double cx = 0, cy = 0;  // mean of the inlier AI points of the winning fit
};

// mp_line.py:12-22 for one start offset d.
OffsetResult tryOffset(const std::vector<perf::TrackedPeople>& plate, const std::vector<perf::TrackedPeople>& ai, int d,
                       double rowsPerFile, double S) {
  OffsetResult res;
  const int nT = static_cast<int>(plate.size()), nA = static_cast<int>(ai.size());
  std::vector<Pt> P, Q;  // AI points, plate points (mp_line.py:12 P, Q)
  int used = 0;
  for (int k = 0; k < nA; ++k) {
    const int t = pyRound(k * rowsPerFile) + d;
    if (!(0 <= t && t < nT)) continue;
    ++used;
    const perf::TrackedPeople& kt = plate[static_cast<std::size_t>(t)];
    const perf::TrackedPeople& ka = ai[static_cast<std::size_t>(k)];
    const int people = std::min<int>(lim::kStartFirstPeople, static_cast<int>(kt.size()));
    for (int i = 0; i < people; ++i) {
      for (std::size_t j = 0; j < ka.size(); ++j) {
        for (int q = 0; q < kPts; ++q) {
          const std::size_t s = static_cast<std::size_t>(q);
          if (!(kt[static_cast<std::size_t>(i)].visible[s] && ka[j].visible[s])) continue;
          P.push_back({ka[j].x[s], ka[j].y[s]});
          Q.push_back({kt[static_cast<std::size_t>(i)].x[s], kt[static_cast<std::size_t>(i)].y[s]});
        }
      }
    }
  }
  // mp_line.py:16: overlap rule; no pairs; :18 minimum pairs.
  if (used < lim::kStartOverlapFrac * std::min<double>(nA, nT / rowsPerFile) || P.empty()) return res;
  if (static_cast<int>(P.size()) < lim::kStartMinPairs) return res;
  const double thr = lim::kRansacThrFrac * S;
  std::vector<char> inl;
  if (!ransacSimilarity(P, Q, thr, res.m, inl)) return res;  // mp_line.py:19-20
  // mp_line.py:21: error of every pair, score = sum(max(0, 1 - e/thr)) / used.
  double sum = 0;
  for (std::size_t k = 0; k < P.size(); ++k) {
    const double ex = res.m.errX(P[k], Q[k]), ey = res.m.errY(P[k], Q[k]);
    const double e = std::sqrt(ex * ex + ey * ey);
    sum += std::max(0.0, 1.0 - e / thr);
  }
  res.score = sum / used;
  double n = 0, sx = 0, sy = 0;
  for (std::size_t k = 0; k < P.size(); ++k) {
    if (!inl[k]) continue;
    n += 1; sx += P[k].x; sy += P[k].y;
  }
  res.cx = sx / n;
  res.cy = sy / n;
  res.ok = true;
  return res;
}

// ---- Step 2: follow (mp_follow.py) -------------------------------------------------------------------------------------------

struct PairResult {
  bool has = false;  // mp_follow.py:25 best[1] is not None
  double e = 9e9;
  double mx = 0, my = 0;
};

// mp_follow.py:20-28 pair(): the main plate person against the AI person that fits, pose shape with position removed.
PairResult pairPose(const perf::TrackedPeople& kt, const perf::TrackedPeople& ka, const Sim& M, double sc, double S) {
  PairResult best;
  if (kt.empty()) return best;
  const perf::TrackedPerson& pt = kt[0];
  for (const perf::TrackedPerson& pa : ka) {
    std::array<int, kPts> idx{};
    int cnt = 0;
    for (int q = 0; q < kPts; ++q) {
      if (pt.visible[static_cast<std::size_t>(q)] && pa.visible[static_cast<std::size_t>(q)]) idx[static_cast<std::size_t>(cnt++)] = q;
    }
    if (cnt < lim::kFollowMinCommonPoints) continue;  // mp_follow.py:24
    std::vector<double> dx(static_cast<std::size_t>(cnt)), dy(static_cast<std::size_t>(cnt));
    double ax = 0, ay = 0;
    for (int i = 0; i < cnt; ++i) {
      const std::size_t s = static_cast<std::size_t>(idx[static_cast<std::size_t>(i)]);
      dx[static_cast<std::size_t>(i)] = static_cast<double>(pt.x[s]) - sc * pa.x[s];  // mp_follow.py:25 d
      dy[static_cast<std::size_t>(i)] = static_cast<double>(pt.y[s]) - sc * pa.y[s];
      ax += pa.x[s];
      ay += pa.y[s];
    }
    const double mx = median(dx), my = median(dy);  // :25 m = median(d, 0)
    double esum = 0;
    for (int i = 0; i < cnt; ++i) {
      const double u = dx[static_cast<std::size_t>(i)] - mx, v = dy[static_cast<std::size_t>(i)] - my;
      esum += std::sqrt(u * u + v * v);
    }
    const double e = esum / cnt;  // :25 e
    ax /= cnt;
    ay /= cnt;
    // :26 g = m - (M[:,2] + (M[:,:2] - sc*I) @ mean(ka))
    const double gx = mx - (M.tx + ((M.a - sc) * ax + (-M.b) * ay));
    const double gy = my - (M.ty + (M.b * ax + (M.a - sc) * ay));
    if (std::hypot(gx, gy) < lim::kFollowPersonGate * S && e < best.e) {  // :27
      best.has = true;
      best.e = e;
      best.mx = mx;
      best.my = my;
    }
  }
  return best;
}

// 2x2 solve with partial pivoting (LAPACK gesv order) of [[A, B], [B, D]] x = [r0, r1].
void solve2(double A, double B, double D, double r0, double r1, double& x0, double& x1) {
  if (std::fabs(A) >= std::fabs(B)) {
    const double l = B / A;
    const double u11 = D - l * B;
    const double y1 = r1 - l * r0;
    x1 = y1 / u11;
    x0 = (r0 - B * x1) / A;
  } else {
    const double l = A / B;
    const double u11 = B - l * D;
    const double y1 = r0 - l * r1;
    x1 = y1 / u11;
    x0 = (r1 - D * x1) / B;
  }
}

// mp_follow.py:5-13 smooth(): robust local straight-line fit, evaluated at a.
double smoothAt(const std::vector<double>& x, const std::vector<double>& y, const std::vector<double>& w, double sig, double a) {
  const std::size_t n = x.size();
  std::vector<double> g(n), r(n, 1.0), xa(n);
  for (std::size_t i = 0; i < n; ++i) {
    xa[i] = x[i] - a;
    const double z = xa[i] / sig;
    g[i] = std::exp(-0.5 * (z * z)) * w[i];
  }
  double c0 = 0;
  for (int round = 0; round < lim::kFollowRobustRounds; ++round) {
    double sw = 0, swx = 0, swxx = 0, b0 = 0, b1 = 0;
    for (std::size_t i = 0; i < n; ++i) {
      const double W = g[i] * r[i];
      sw += W;
      swx += W * xa[i];
      swxx += xa[i] * (xa[i] * W);
      b0 += W * y[i];
      b1 += xa[i] * (W * y[i]);
    }
    double c1 = 0;
    solve2(sw + lim::kFollowInterceptGuard, swx, swxx + lim::kFollowSlopeDamping * sw, b0, b1, c0, c1);
    for (std::size_t i = 0; i < n; ++i) {
      const double e = std::fabs(y[i] - (c0 + xa[i] * c1));
      const double q = e / lim::kFollowRobustScale;
      r[i] = 1.0 / (1.0 + q * q);
    }
  }
  return c0;
}

// Linear interpolation of the index of the sorted list xp at x, as numpy.interp(x, xp, arange(n)) (clamped at both ends).
double interpIndex(const std::vector<double>& xp, double x) {
  const std::ptrdiff_t n = static_cast<std::ptrdiff_t>(xp.size());
  const std::ptrdiff_t j = (std::upper_bound(xp.begin(), xp.end(), x) - xp.begin()) - 1;
  if (j < 0) return 0.0;
  if (j >= n - 1) return static_cast<double>(n - 1);
  const double slope = 1.0 / (xp[static_cast<std::size_t>(j) + 1] - xp[static_cast<std::size_t>(j)]);
  return slope * (x - xp[static_cast<std::size_t>(j)]) + static_cast<double>(j);
}

}  // namespace

// ---- trackLineUp ----------------------------------------------------------------------------------------------------------------

LineUpTrack trackLineUp(const std::vector<perf::TrackedPeople>& plate, const std::vector<perf::TrackedPeople>& ai, cv::Size canvas,
                        double rowsPerFile, RowPool& pool) {
  if (!(rowsPerFile > 0.0)) perf::refuse("LineUp: rowsPerFile must be above 0.");
  LineUpTrack out;
  out.canvas = canvas;
  out.found = false;
  const int nT = static_cast<int>(plate.size()), nA = static_cast<int>(ai.size());
  if (nT == 0 || nA == 0) {
    out.skipped = LineUpSkip::NoPeople;
    return out;
  }
  // mp_line.py:6 hs, S: median over plate rows with a person of ptp(y) over ALL 18 points of the first person.
  std::vector<double> hs;
  for (const perf::TrackedPeople& row : plate) {
    if (row.empty()) continue;
    float lo = row[0].y[0], hi = row[0].y[0];
    for (int q = 1; q < kPts; ++q) {
      lo = std::min(lo, row[0].y[static_cast<std::size_t>(q)]);
      hi = std::max(hi, row[0].y[static_cast<std::size_t>(q)]);
    }
    hs.push_back(static_cast<double>(hi) - lo);
  }
  if (hs.empty()) {
    out.skipped = LineUpSkip::NoPeople;
    return out;
  }
  const double S = median(hs);
  out.bodyHeight = S;

  // mp_line.py:7-22: every start offset; offsets side by side, each writing its own element.
  const int dLo = lim::kStartOffsetMin;
  const int dHi = std::max(lim::kStartOffsetPad, nT - static_cast<int>(nA * rowsPerFile) + lim::kStartOffsetPad);
  const int nOff = dHi - dLo + 1;
  std::vector<OffsetResult> results(static_cast<std::size_t>(nOff));
  pool.parallelFor(nOff, [&](int i, int) { results[static_cast<std::size_t>(i)] = tryOffset(plate, ai, dLo + i, rowsPerFile, S); });
  // mp_line.py:23 res.sort(key=-score): the best score wins, a tie goes to the lower offset (stable sort).
  int bi = -1;
  for (int i = 0; i < nOff; ++i) {
    const OffsetResult& r = results[static_cast<std::size_t>(i)];
    if (r.ok && (bi < 0 || r.score > results[static_cast<std::size_t>(bi)].score)) bi = i;
  }
  if (bi < 0) {
    out.skipped = LineUpSkip::NoFit;
    return out;
  }
  const OffsetResult& b = results[static_cast<std::size_t>(bi)];
  out.offset = dLo + bi;
  out.M = cv::Matx23d(b.m.a, -b.m.b, b.m.tx, b.m.b, b.m.a, b.m.ty);
  out.size = std::hypot(b.m.a, b.m.b);  // mp_follow.py:17 k0
  // mp_line.py:23-24 o = M[:,:2] @ [W/2,H/2] + M[:,2] - [W/2,H/2]
  const double cxp = canvas.width / 2.0, cyp = canvas.height / 2.0;
  const double ox = (b.m.a * cxp - b.m.b * cyp) + b.m.tx - cxp;
  const double oy = (b.m.b * cxp + b.m.a * cyp) + b.m.ty - cyp;
  out.distance = std::hypot(ox, oy);
  pool.poll();

  // mp_follow.py:29-39: five sizes; for each, pose-shape cost and position of the main person over +-R plate rows.
  const int R = lim::kFollowTimeWindow;
  struct SizeRun {
    double v = 0, sc = 0;
    std::vector<double> C, Zx, Zy;  // n x kSlips
    std::vector<char> has;
  };
  SizeRun bs;
  bool haveBs = false;
  for (double factor : lim::kFollowSizeFactors) {
    SizeRun run;
    run.sc = out.size * factor;
    run.C.assign(static_cast<std::size_t>(nA) * kSlips, 0.0);
    run.Zx = run.C;
    run.Zy = run.C;
    run.has.assign(static_cast<std::size_t>(nA) * kSlips, 0);
    pool.parallelFor(nA, [&](int k, int) {
      for (int q = -R; q <= R; ++q) {
        const int t = pyRound(k * rowsPerFile) + out.offset + q;
        if (!(0 <= t && t < nT)) continue;
        const PairResult pr = pairPose(plate[static_cast<std::size_t>(t)], ai[static_cast<std::size_t>(k)], b.m, run.sc, S);
        if (!pr.has) continue;
        const std::size_t at = static_cast<std::size_t>(k) * kSlips + static_cast<std::size_t>(q + R);
        run.C[at] = pr.e;
        run.Zx[at] = pr.mx;
        run.Zy[at] = pr.my;
        run.has[at] = 1;
      }
    });
    // :38 v = nanmean(nanmin(where(isnan(C), 1e3, C), 1).clip(0, 50))
    double vsum = 0;
    for (int k = 0; k < nA; ++k) {
      double mn = std::numeric_limits<double>::infinity();
      for (int q = 0; q < kSlips; ++q) {
        const std::size_t at = static_cast<std::size_t>(k) * kSlips + static_cast<std::size_t>(q);
        mn = std::min(mn, run.has[at] ? run.C[at] : lim::kFollowMissingSentinel);
      }
      vsum += std::min(std::max(mn, 0.0), lim::kFollowCostCap);
    }
    run.v = vsum / nA;
    if (!haveBs || run.v < bs.v) {  // :39 strict <, the first size wins a tie
      bs = std::move(run);
      haveBs = true;
    }
    pool.poll();
  }

  // :40-43 time path by dynamic programming over F = where(isnan(C), 60, C); slip costs 3 px per row of change.
  auto F = [&](int k, int q) {
    const std::size_t at = static_cast<std::size_t>(k) * kSlips + static_cast<std::size_t>(q);
    return bs.has[at] ? bs.C[at] : lim::kFollowMissingCost;
  };
  std::vector<double> dp(kSlips);
  for (int q = 0; q < kSlips; ++q) dp[static_cast<std::size_t>(q)] = F(0, q);
  std::vector<std::array<int, kSlips>> bk(static_cast<std::size_t>(std::max(nA - 1, 0)));
  for (int k = 1; k < nA; ++k) {
    std::vector<double> nd(kSlips);
    for (int i = 0; i < kSlips; ++i) {
      double bestv = std::numeric_limits<double>::infinity();
      int bj = 0;
      for (int j = 0; j < kSlips; ++j) {
        const double tr = dp[static_cast<std::size_t>(j)] + lim::kFollowSlipCost * std::abs(i - j);
        if (tr < bestv) {  // argmin: the first smallest
          bestv = tr;
          bj = j;
        }
      }
      bk[static_cast<std::size_t>(k - 1)][static_cast<std::size_t>(i)] = bj;
      nd[static_cast<std::size_t>(i)] = F(k, i) + bestv;
    }
    dp = std::move(nd);
  }
  std::vector<int> path(static_cast<std::size_t>(nA));
  {
    int bq = 0;
    for (int q = 1; q < kSlips; ++q) {
      if (dp[static_cast<std::size_t>(q)] < dp[static_cast<std::size_t>(bq)]) bq = q;
    }
    path[static_cast<std::size_t>(nA - 1)] = bq;
    for (int k = nA - 1; k >= 1; --k) {
      path[static_cast<std::size_t>(k - 1)] = bk[static_cast<std::size_t>(k - 1)][static_cast<std::size_t>(path[static_cast<std::size_t>(k)])];
    }
  }
  out.slip.resize(static_cast<std::size_t>(nA));
  std::vector<double> ux, uw, uyx, uyy;  // usable files: file index, weight, shift x and y
  const double usableBelow = lim::kFollowUsableFrac * S;
  int usable = 0;
  for (int k = 0; k < nA; ++k) {
    const int p = path[static_cast<std::size_t>(k)];
    out.slip[static_cast<std::size_t>(k)] = p - R;  // :44 slip = p - R
    const std::size_t at = static_cast<std::size_t>(k) * kSlips + static_cast<std::size_t>(p);
    const double c = F(k, p);
    // :46 ok = c < 0.06*S. The script tests only the cost; its missing value 60 would pass for a body taller than 1000 px.
    // A frame without a matched person (has == 0) is therefore never usable here.
    if (bs.has[at] && c < usableBelow) {
      ++usable;
      ux.push_back(k);
      uyx.push_back(bs.Zx[at]);
      uyy.push_back(bs.Zy[at]);
      const double s = c + lim::kFollowWeightOffset;
      uw.push_back(1.0 / (s * s));  // :47 w = 1/(c+2)**2
    }
  }
  out.usableShare = static_cast<double>(usable) / nA;
  if (out.usableShare < lim::kLineUpUsableSkip) {
    out.skipped = LineUpSkip::TooFewUsable;
    return out;
  }
  if (out.usableShare >= lim::kLineUpUsableFollow) {
    // :47 X = stack of smooth(K[ok], z[ok,i], w, 6.0, K) for i in (0,1): position per AI file from the smoothed line.
    out.followsPosition = true;
    out.scale = bs.sc;
    out.shift.assign(static_cast<std::size_t>(nA), cv::Point2d());
    pool.parallelFor(nA, [&](int k, int) {
      out.shift[static_cast<std::size_t>(k)] =
          cv::Point2d(smoothAt(ux, uyx, uw, lim::kFollowSmoothSigma, k), smoothAt(ux, uyy, uw, lim::kFollowSmoothSigma, k));
    });
  } else {
    // Plan M7.3: one fixed position from step 1. The follow step uses a pure scale `sc` (no rotation), so the fixed position is
    // m = M.translation + (M.linear - sc*I) * c, c = mean of the inlier AI points of the winning fit, sc = the step 1 size.
    out.followsPosition = false;
    out.scale = out.size;
    const double sc = out.size;
    const cv::Point2d m(b.m.tx + ((b.m.a - sc) * b.cx + (-b.m.b) * b.cy), b.m.ty + (b.m.b * b.cx + (b.m.a - sc) * b.cy));
    out.shift.assign(static_cast<std::size_t>(nA), m);
  }
  out.found = true;
  out.skipped = LineUpSkip::None;
  return out;
}

// ---- Step 3 ---------------------------------------------------------------------------------------------------------------------

bool lineUpMismatch(const LineUpTrack& track, int canvasHeight, bool bodyVisible) {
  if (!track.found || track.usableShare < lim::kLineUpUsableFollow || !bodyVisible) return false;
  return std::fabs(track.size - 1.0) > lim::kLineUpSizeGate ||
         track.distance > lim::kLineUpPositionGate * canvasHeight ||
         std::abs(track.offset) > lim::kLineUpStartGate;
}

// ---- Step 4: fine-tune (refine.py) -----------------------------------------------------------------------------------------------

namespace {

// refine.py:6-8 g(): luma (RGB2GRAY), float, Gaussian blur, magnitude of the Sobel gradient (aperture 3).
cv::Mat lumaGradient(const cv::Mat& rgb) {
  cv::Mat gray, f, gx, gy, mag;
  cv::cvtColor(rgb, gray, cv::COLOR_RGB2GRAY);
  gray.convertTo(f, CV_32F);
  cv::GaussianBlur(f, f, cv::Size(0, 0), lim::kRefineGradBlur);
  cv::Sobel(f, gx, CV_32F, 1, 0, lim::kRefineSobelKsize);
  cv::Sobel(f, gy, CV_32F, 0, 1, lim::kRefineSobelKsize);
  cv::magnitude(gx, gy, mag);
  return mag;
}

// numpy float32 statistics (float32 values, double accumulation, result rounded to float32).
float meanF(const std::vector<float>& v) {
  double s = 0;
  for (float x : v) s += x;
  return static_cast<float>(s / static_cast<double>(v.size()));
}
float stdF(const std::vector<float>& v, float mean) {
  double s = 0;
  for (float x : v) {
    const float d = x - mean;
    s += static_cast<double>(d * d);
  }
  return std::sqrt(static_cast<float>(s / static_cast<double>(v.size())));
}

// One frame of the fine-tune (refine.py:13-17 prep).
struct RefFrame {
  bool ok = false;
  int y0 = 0, y1 = 0, x0 = 0, x1 = 0;
  cv::Mat mask;             // CV_8U of the box, non-zero = inside the motion region
  std::vector<float> a;     // normalised plate gradient inside the mask, row-major
  double cx = 0, cy = 0;    // centre of the box
  int q0 = 0;               // file of grad[0]
  std::vector<cv::Mat> grad;  // gradients of the AI files q0 .. q0+grad.size()-1
};

// refine.py:19-20 cost1(): the best overlap over the neighbouring AI files.
double frameOverlap(const RefFrame& x, const LineUpTrack& track, double sc, double cx, double cy, double e, double dx, double dy,
                    std::vector<float>& vals) {
  const double S = sc * (1 + e / 100);
  double best = -1;
  for (std::size_t g = 0; g < x.grad.size(); ++g) {
    const cv::Point2d u = track.shift[static_cast<std::size_t>(x.q0) + g];
    const double tx = (u.x - cx) * (1 + e / 100) + cx + dx - x.x0;
    const double ty = (u.y - cy) * (1 + e / 100) + cy + dy - x.y0;
    cv::Mat v;
    // linear interpolation, border 0 (Appendix D10: not the analysis warp)
    cv::warpAffine(x.grad[g], v, cv::Matx23d(S, 0, tx, 0, S, ty), cv::Size(x.x1 - x.x0, x.y1 - x.y0));
    vals.clear();
    for (int r = 0; r < v.rows; ++r) {
      const std::uint8_t* m = x.mask.ptr<std::uint8_t>(r);
      const float* p = v.ptr<float>(r);
      for (int c = 0; c < v.cols; ++c) {
        if (m[c]) vals.push_back(p[c]);
      }
    }
    const float vm = meanF(vals);
    double sp = 0, sq = 0;
    for (std::size_t i = 0; i < vals.size(); ++i) {
      const float d = vals[i] - vm;
      sp += static_cast<double>(x.a[i] * d);
      sq += static_cast<double>(d * d);
    }
    const double n = static_cast<double>(vals.size());
    const float num = static_cast<float>(sp / n);
    const float sd = std::sqrt(static_cast<float>(sq / n));
    const double val = static_cast<double>(num) / (static_cast<double>(sd) + lim::kRefineStdGuard);
    if (val > best) best = val;  // Python max(best, val): a NaN never wins
  }
  return best;
}

struct V3 {
  double v[3];
};

// scipy.optimize._optimize._minimize_neldermead: non-adaptive (rho 1, chi 2, psi 0.5, sigma 0.5), initial simplex given,
// maxiter given, no limit on evaluations. Same order of operations, same stop test, same shrink.
template <class Fn>
V3 nelderMead(Fn&& f, std::array<V3, 4> sim, int maxiter, double xatol, double fatol, double& fun) {
  constexpr int N = 3;
  std::array<double, 4> fsim{};
  for (int k = 0; k < N + 1; ++k) fsim[static_cast<std::size_t>(k)] = f(sim[static_cast<std::size_t>(k)]);
  auto sortSim = [&] {  // np.argsort of 4 values (insertion sort: stable)
    std::array<int, 4> ind{0, 1, 2, 3};
    std::stable_sort(ind.begin(), ind.end(), [&](int a, int b) { return fsim[static_cast<std::size_t>(a)] < fsim[static_cast<std::size_t>(b)]; });
    std::array<V3, 4> s2;
    std::array<double, 4> f2{};
    for (int k = 0; k < 4; ++k) {
      s2[static_cast<std::size_t>(k)] = sim[static_cast<std::size_t>(ind[static_cast<std::size_t>(k)])];
      f2[static_cast<std::size_t>(k)] = fsim[static_cast<std::size_t>(ind[static_cast<std::size_t>(k)])];
    }
    sim = s2;
    fsim = f2;
  };
  sortSim();
  int iterations = 1;
  while (iterations < maxiter) {
    double dxm = 0, dfm = 0;
    for (int j = 1; j <= N; ++j) {
      for (int c = 0; c < N; ++c) dxm = std::max(dxm, std::fabs(sim[static_cast<std::size_t>(j)].v[c] - sim[0].v[c]));
      dfm = std::max(dfm, std::fabs(fsim[0] - fsim[static_cast<std::size_t>(j)]));
    }
    if (dxm <= xatol && dfm <= fatol) break;
    V3 xbar, xr;
    for (int c = 0; c < N; ++c) xbar.v[c] = ((sim[0].v[c] + sim[1].v[c]) + sim[2].v[c]) / N;
    auto mix = [&](double a, double b) {  // a*xbar - b*sim[-1]
      V3 r;
      for (int c = 0; c < N; ++c) r.v[c] = a * xbar.v[c] - b * sim[3].v[c];
      return r;
    };
    xr = mix(2.0, 1.0);  // (1 + rho) * xbar - rho * sim[-1]
    const double fxr = f(xr);
    bool doshrink = false;
    if (fxr < fsim[0]) {
      const V3 xe = mix(3.0, 2.0);  // (1 + rho*chi) * xbar - rho*chi * sim[-1]
      const double fxe = f(xe);
      if (fxe < fxr) {
        sim[3] = xe;
        fsim[3] = fxe;
      } else {
        sim[3] = xr;
        fsim[3] = fxr;
      }
    } else {
      if (fxr < fsim[2]) {
        sim[3] = xr;
        fsim[3] = fxr;
      } else {
        if (fxr < fsim[3]) {
          const V3 xc = mix(1.5, 0.5);  // (1 + psi*rho) * xbar - psi*rho * sim[-1]
          const double fxc = f(xc);
          if (fxc <= fxr) {
            sim[3] = xc;
            fsim[3] = fxc;
          } else {
            doshrink = true;
          }
        } else {
          V3 xcc;  // (1 - psi) * xbar + psi * sim[-1]
          for (int c = 0; c < N; ++c) xcc.v[c] = 0.5 * xbar.v[c] + 0.5 * sim[3].v[c];
          const double fxcc = f(xcc);
          if (fxcc < fsim[3]) {
            sim[3] = xcc;
            fsim[3] = fxcc;
          } else {
            doshrink = true;
          }
        }
        if (doshrink) {
          for (int j = 1; j <= N; ++j) {
            for (int c = 0; c < N; ++c) sim[static_cast<std::size_t>(j)].v[c] = sim[0].v[c] + 0.5 * (sim[static_cast<std::size_t>(j)].v[c] - sim[0].v[c]);
            fsim[static_cast<std::size_t>(j)] = f(sim[static_cast<std::size_t>(j)]);
          }
        }
      }
    }
    ++iterations;
    sortSim();
  }
  fun = fsim[0];
  return sim[0];
}

}  // namespace

LineUpFit refineLineUp(const Frames& frames, const LineUpTrack& track, int plateRows, double rowsPerFile, RowPool& pool) {
  if (!track.found) perf::refuse("LineUp: refineLineUp needs a line-up that was found.");
  if (!(rowsPerFile > 0.0) || plateRows < 1) perf::refuse("LineUp: invalid arguments of refineLineUp.");
  const int n = static_cast<int>(track.shift.size());
  LineUpFit fit;
  fit.scale = track.scale;
  fit.shift = track.shift;
  const double sc = track.scale;

  // refine.py:9 ks = linspace(3, len(A)-4, 14).astype(int), kept when 1 <= t < len(T)-1 (also k inside the files: guard for n < 7).
  std::vector<int> ks;
  {
    const double start = lim::kRefineFirstAi, stop = n - 1 - lim::kRefineLastInset;
    const double step = (stop - start) / (lim::kRefineFrames - 1);
    for (int i = 0; i < lim::kRefineFrames; ++i) {
      const double y = (i == lim::kRefineFrames - 1) ? stop : i * step + start;
      const int k = static_cast<int>(y);  // astype(int) truncates
      if (k < 0 || k >= n) continue;
      const int t = pyRound(k * rowsPerFile) + track.offset + track.slip[static_cast<std::size_t>(k)];
      if (1 <= t && t < plateRows - 1) ks.push_back(k);
    }
  }
  // refine.py:13-17 prep(), frames side by side.
  std::vector<RefFrame> prepped(ks.size());
  pool.parallelFor(static_cast<int>(ks.size()), [&](int i, int) {
    const int k = ks[static_cast<std::size_t>(i)];
    const int t = pyRound(k * rowsPerFile) + track.offset + track.slip[static_cast<std::size_t>(k)];
    RefFrame& rf = prepped[static_cast<std::size_t>(i)];
    // :14 motion region: blur of the 8-bit max-channel difference as 8 bit, > 12, dilated 25x25
    cv::Mat diff = maxChannelDiff(frames.plate(t - 1), frames.plate(t + 1));
    cv::Mat blur;
    cv::GaussianBlur(diff, blur, cv::Size(0, 0), lim::kRefineMotionSigma);
    cv::Mat m = blur > static_cast<double>(lim::kRefineMotionThr);
    cv::dilate(m, m, cv::Mat::ones(lim::kRefineMotionDilate, lim::kRefineMotionDilate, CV_8U));
    if (cv::countNonZero(m) < lim::kRefineMinPixels) return;  // :14 m.sum() < 800
    const cv::Rect box = cv::boundingRect(m);
    rf.y0 = box.y; rf.y1 = box.y + box.height; rf.x0 = box.x; rf.x1 = box.x + box.width;
    const cv::Mat gt = lumaGradient(frames.plate(t));
    rf.mask = m(box).clone();
    const cv::Mat gbox = gt(box);
    std::vector<float> a;
    for (int r = 0; r < box.height; ++r) {
      const std::uint8_t* mp = rf.mask.ptr<std::uint8_t>(r);
      const float* gp = gbox.ptr<float>(r);
      for (int c = 0; c < box.width; ++c) {
        if (mp[c]) a.push_back(gp[c]);
      }
    }
    const float am = meanF(a), as = stdF(a, am);
    rf.a.resize(a.size());
    for (std::size_t j = 0; j < a.size(); ++j) rf.a[j] = (a[j] - am) / as;  // :16 (a-a.mean())/a.std()
    rf.cx = (rf.x0 + rf.x1) / 2.0;
    rf.cy = (rf.y0 + rf.y1) / 2.0;
    rf.q0 = std::max(k - lim::kRefineAiNeighbours, 0);
    const int q1 = std::min(k + lim::kRefineAiNeighbours + 1, n);
    for (int q = rf.q0; q < q1; ++q) rf.grad.push_back(lumaGradient(frames.ai(q)));
    rf.ok = true;
  });
  std::vector<const RefFrame*> it;
  for (const RefFrame& rf : prepped) {
    if (rf.ok) it.push_back(&rf);
  }
  fit.framesUsed = static_cast<int>(it.size());
  if (it.empty()) return fit;  // no frame usable: the step 2 values stay, framesUsed == 0 / tuned == false says so

  double cx = 0, cy = 0;  // :17 np.mean of the box centres
  for (const RefFrame* x : it) {
    cx += x->cx;
    cy += x->cy;
  }
  cx /= static_cast<double>(it.size());
  cy /= static_cast<double>(it.size());

  // :21 f = -median over the frames of the best overlap; frames side by side, then one median on the calling thread.
  std::vector<double> bestPer(it.size());
  std::vector<std::vector<float>> scratch(static_cast<std::size_t>(std::max(pool.threads(), 1)));
  auto f = [&](double e, double dx, double dy) {
    pool.parallelFor(static_cast<int>(it.size()), [&](int i, int worker) {
      bestPer[static_cast<std::size_t>(i)] =
          frameOverlap(*it[static_cast<std::size_t>(i)], track, sc, cx, cy, e, dx, dy, scratch[static_cast<std::size_t>(worker)]);
    });
    return -median(bestPer);
  };

  // :22-25 start grid in the script's order, strict <.
  bool haveB = false;
  double bv = 0;
  V3 bp{{0, 0, 0}};
  for (double e : lim::kRefineStartSizePct) {
    for (double dx : lim::kRefineStartShiftPx) {
      for (double dy : lim::kRefineStartShiftPx) {
        const double v = f(e, dx, dy);
        if (!haveB || v < bv) {
          haveB = true;
          bv = v;
          bp = V3{{e, dx, dy}};
        }
      }
    }
  }
  // :26 Nelder-Mead from the best grid point with the initial simplex b + [[0,0,0],[.8,0,0],[0,2.5,0],[0,0,2.5]].
  std::array<V3, 4> sim;
  for (int j = 0; j < 4; ++j) sim[static_cast<std::size_t>(j)] = bp;
  sim[1].v[0] += lim::kRefineSimplexStepPct;
  sim[2].v[1] += lim::kRefineSimplexStepPx;
  sim[3].v[2] += lim::kRefineSimplexStepPx;
  double fun = 0;
  const V3 x = nelderMead([&](const V3& p) { return f(p.v[0], p.v[1], p.v[2]); }, sim, lim::kRefineMaxIter, lim::kRefineXatol,
                          lim::kRefineFatol, fun);
  const double e = x.v[0], dx = x.v[1], dy = x.v[2];
  // :26 S = sc*(1+e/100); sh = (shift - [cx,cy])*(1+e/100) + [cx,cy] + [dx,dy]
  fit.scale = sc * (1 + e / 100);
  for (std::size_t k = 0; k < fit.shift.size(); ++k) {
    const cv::Point2d u = track.shift[k];
    fit.shift[k] = cv::Point2d((u.x - cx) * (1 + e / 100) + cx + dx, (u.y - cy) * (1 + e / 100) + cy + dy);
  }
  fit.tuned = true;
  return fit;
}

// ---- Step 5 ---------------------------------------------------------------------------------------------------------------------

std::vector<cv::Matx23d> analysisWarp(const LineUpFit& fit) {
  std::vector<cv::Matx23d> out;
  out.reserve(fit.shift.size());
  for (const cv::Point2d& m : fit.shift) out.emplace_back(fit.scale, 0, m.x, 0, fit.scale, m.y);  // mp_apply.py:4
  return out;
}

int lineUpSlotOffset(const LineUpTrack& track) {
  return track.found && track.offset > lim::kSlotMoveFrames ? track.offset : 0;  // mp_apply.py:2
}

// ---- Step 6: joint choice (mp_witness3.py:3-23) ---------------------------------------------------------------------------------

std::vector<double> trackedFiles(const LineUpTrack& track, double rowsPerFile, int plateRows) {
  std::vector<double> out;
  const int n = static_cast<int>(track.slip.size());
  if (!track.found || n == 0 || plateRows < 1) return out;
  // :4 tb = k*r + off + slip[k] (no trim: the rows are the uncut plate rows), non-decreasing, then + k*1e-6
  std::vector<double> tb(static_cast<std::size_t>(n));
  double run = -std::numeric_limits<double>::infinity();
  for (int k = 0; k < n; ++k) {
    run = std::max(run, k * rowsPerFile + track.offset + track.slip[static_cast<std::size_t>(k)]);
    tb[static_cast<std::size_t>(k)] = run + k * lim::kJointTieStep;
  }
  out.resize(static_cast<std::size_t>(plateRows));
  for (int t = 0; t < plateRows; ++t) out[static_cast<std::size_t>(t)] = interpIndex(tb, t);  // :11 np.interp(t, tb, arange(n))
  return out;
}

std::vector<JointChange> jointChoice(FirstPassResult& first, const std::vector<double>& tracked, int aiFiles) {
  struct Row {
    int t = 0, w = 0;
    std::vector<int> ks;
    std::vector<double> cost;
  };
  std::vector<Row> st;
  for (std::size_t t = 0; t < first.rows.size() && t < tracked.size(); ++t) {
    const FirstRow& fr = first.rows[t];
    if (fr.action == FirstAction::Frozen || fr.file < 0) continue;  // :9 status real and B_file given
    Row r;
    r.t = static_cast<int>(t);
    r.w = fr.file;
    const double kb = tracked[t];
    int lo = std::min(r.w, static_cast<int>(std::ceil(kb - lim::kJointRange)));  // :11
    int hi = std::max(r.w, static_cast<int>(std::floor(kb + lim::kJointRange)));
    if (std::abs(hi - lo) > lim::kJointRangeCap) lo = hi = r.w;  // :12
    for (int k = std::max(lo, 0); k <= std::min(hi, aiFiles - 1); ++k) {
      if (first.edge(r.t, k) < kHasEdgeBelow) r.ks.push_back(k);
    }
    if (r.ks.empty()) r.ks.push_back(r.w);
    double m = std::numeric_limits<double>::infinity();
    for (int k : r.ks) m = std::min(m, first.edge(r.t, k));
    for (int k : r.ks) {
      const double e = first.edge(r.t, k);
      double c = lim::kJointPercentCap;  // :13 12 when the file has no cost
      if (e < kHasEdgeBelow) {
        // The script divides by m. A best cost of 0 would raise ZeroDivisionError there: the files at 0 get 0, the others the cap.
        c = m > 0 ? std::min(100 * (e / m - 1), lim::kJointPercentCap) : (e > 0 ? lim::kJointPercentCap : 0.0);
      }
      r.cost.push_back(c);
    }
    st.push_back(std::move(r));
  }
  std::vector<JointChange> changes;
  if (st.empty()) return changes;

  // :15-20 dynamic programming; each state keeps (cost, previous state).
  struct Cell {
    double cost;
    int prev;
  };
  std::vector<std::vector<Cell>> H(st.size());
  for (double c : st[0].cost) H[0].push_back({c, -1});
  for (std::size_t i = 1; i < st.size(); ++i) {
    const int g = st[i].t - st[i - 1].t;
    for (std::size_t a = 0; a < st[i].ks.size(); ++a) {
      const int k = st[i].ks[a];
      const double c = st[i].cost[a];
      Cell best{std::numeric_limits<double>::infinity(), 0};
      for (std::size_t j = 0; j < st[i - 1].ks.size(); ++j) {
        const int q = st[i - 1].ks[j];
        const double v = H[i - 1][j].cost + c + lim::kJointLambda * std::abs(k - q - g) + (k < q ? lim::kJointBackwardCost : 0.0);
        if (v < best.cost) best = {v, static_cast<int>(j)};  // tuple min: the lowest cost, then the lowest j
      }
      H[i].push_back(best);
    }
  }
  int j = 0;
  for (std::size_t a = 1; a < H.back().size(); ++a) {
    if (H.back()[a].cost < H.back()[static_cast<std::size_t>(j)].cost) j = static_cast<int>(a);
  }
  std::vector<int> pick(st.size());
  for (std::size_t i = st.size(); i-- > 0;) {
    pick[i] = st[i].ks[static_cast<std::size_t>(j)];
    j = H[i][static_cast<std::size_t>(j)].prev;
  }
  for (std::size_t i = 0; i < st.size(); ++i) {
    if (pick[i] == st[i].w) continue;
    changes.push_back({st[i].t, st[i].w, pick[i]});
    first.rows[static_cast<std::size_t>(st[i].t)].file = pick[i];  // only the file; action, slot and centre stay
  }
  return changes;
}

}  // namespace shiftloom::ma::twopass
