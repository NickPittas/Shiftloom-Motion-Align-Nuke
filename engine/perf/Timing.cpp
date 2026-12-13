#include "engine/perf/Timing.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace shiftloom::ma::perf {
namespace {

constexpr double kStepPenalty = 0.45;
constexpr double kUnsupported = 8.0;
constexpr double kGapFloor = 0.005;
constexpr double kStrictGap = 0.005;
constexpr std::uint32_t kCheckEvery = 256;
constexpr std::size_t kMaxResolved = 4096;
constexpr double kInf = std::numeric_limits<double>::infinity();

bool associated(const Sample& s) {
  return s.eligible && (s.flags & (kFlagAmbiguous | kFlagUnassociated | kFlagDiscontinuity)) == 0;
}

double quantileD(const std::vector<double>& sorted, double p) {
  const std::size_t n = sorted.size();
  if (n == 0) return 0.0;
  if (n == 1) return sorted[0];
  const double h = p * (static_cast<double>(n) - 1.0);
  const std::size_t lo = static_cast<std::size_t>(std::floor(h));
  const std::size_t hi = std::min(lo + 1, n - 1);
  return sorted[lo] + (h - static_cast<double>(lo)) * (sorted[hi] - sorted[lo]);
}

double gapMedian(const std::vector<double>& gaps) {
  std::vector<double> finite;
  for (const double g : gaps)
    if (std::isfinite(g)) finite.push_back(g);
  if (finite.empty()) return 0.0;
  std::stable_sort(finite.begin(), finite.end());
  return quantileD(finite, 0.5);
}

struct Rank {
  std::optional<std::size_t> winner, runner;
  std::optional<double> gap;
};
struct ChannelRanks {
  std::vector<Rank> rows, cols;
  double scale = 0.0;
};

// Monotone divide-and-conquer minimum of previous[k] + penalty*(x[j]-x[k]-v)^2 over finite k <= j.
void dcMinimize(const std::vector<double>& previous, const double* x, double v, std::size_t lo, std::size_t hi, std::size_t pl,
                std::size_t pr, std::vector<std::optional<std::size_t>>& out, const CancelFn& cancelled) {
  if (lo > hi || pl > pr) return;
  const std::size_t mid = (lo + hi) / 2;
  std::optional<std::size_t> best;
  double bestValue = 0.0;
  std::uint32_t ops = 0;
  const std::size_t stop = std::min(mid, pr);
  for (std::size_t k = pl; k <= stop; ++k) {
    const double p = previous[k];
    if (!std::isfinite(p)) continue;
    const double d = x[mid] - x[k] - v;
    const double value = p + kStepPenalty * d * d;
    if (++ops >= kCheckEvery) {
      ops = 0;
      if (isCancelled(cancelled)) return;
    }
    // `<=` as the app: a later predecessor replaces an exact tie.
    if (!best || value <= bestValue) {
      best = k;
      bestValue = value;
    }
  }
  if (best) {
    out[mid] = best;
    if (lo < mid) dcMinimize(previous, x, v, lo, mid - 1, pl, *best, out, cancelled);
    if (mid < hi) dcMinimize(previous, x, v, mid + 1, hi, *best, pr, out, cancelled);
  } else {
    out[mid] = std::nullopt;
    if (mid < hi) dcMinimize(previous, x, v, mid + 1, hi, std::max(pl, mid + 1), pr, out, cancelled);
  }
}

bool lipsEvidence(const Inputs& in, Priority priority, std::size_t trow, std::size_t j) {
  if (priority != Priority::Lips) return true;
  const auto has = [](const Sample& s) { return s.mouthSupported && s.norm && s.norm->lipGeom && s.norm->expression; };
  return has(in.targetSamples[trow]) && has(in.sourceSamples[j]);
}

std::optional<std::uint32_t> u32(const std::optional<std::size_t>& v) {
  if (!v) return std::nullopt;
  return static_cast<std::uint32_t>(*v);
}
std::optional<float> f32(const std::optional<double>& v) {
  if (!v) return std::nullopt;
  return static_cast<float>(*v);
}

std::size_t findNative(const Inputs& in, std::size_t lo, std::size_t end, std::int64_t native, std::size_t row) {
  const auto& table = in.coverage.native;
  const auto first = table.begin() + static_cast<std::ptrdiff_t>(lo), last = table.begin() + static_cast<std::ptrdiff_t>(end);
  const auto it = std::lower_bound(first, last, native);
  if (it == last || *it != native)
    refuse("Target row " + std::to_string(row) + " has no table entry with native " + std::to_string(native));
  return static_cast<std::size_t>(it - table.begin());
}

SampleOp resolveOp(const Inputs& in, double phase, std::size_t row, std::size_t shot) {
  const std::size_t dLo = in.shots[shot].sourceBegin, dHi = in.shots[shot].sourceEnd;
  const double floor = std::floor(phase);
  SampleOp op;
  if (floor == phase) {
    op.a = static_cast<std::uint32_t>(findNative(in, dLo, dHi, static_cast<std::int64_t>(floor), row));
    return op;
  }
  const std::int64_t fl = static_cast<std::int64_t>(floor);
  const std::size_t lo = findNative(in, dLo, dHi, fl, row);
  const std::size_t hi = lo + 1;
  const std::string where = "Target row " + std::to_string(row);
  const std::string pair = std::to_string(fl) + "/" + std::to_string(fl + 1);
  if (hi >= dHi || in.coverage.native[hi] != fl + 1)
    refuse(where + " needs natives " + std::to_string(fl) + " and " + std::to_string(fl + 1) + " but the table does not pair them");
  if (!associated(in.sourceSamples[lo]) || !associated(in.sourceSamples[hi])) refuse(where + " pair " + pair + " is not associated");
  if (in.sourceVeto[hi]) refuse(where + " pair " + pair + " crosses the Source boundary veto");
  op.kind = SampleOpKind::Between;
  op.a = static_cast<std::uint32_t>(lo);
  op.b = static_cast<std::uint32_t>(hi);
  op.fraction = phase - floor;
  return op;
}

}  // namespace

std::vector<Decision> solveTiming(Inputs& in, const PerformanceOptions& options, const CancelFn& cancelled,
                                  const std::function<void(float)>& progress) {
  checkCancel(cancelled);
  const auto& frames = in.coverage.frames;
  const auto& native = in.coverage.native;
  const std::int64_t targetStart = in.targetStart;
  const std::size_t n = in.targetCount;
  const auto& shots = in.shots;
  if (n == 0 || shots.empty()) refuse("the Target range has no active rows");

  // Rule 1: pins and the active end.
  std::vector<Anchor> pins = options.anchors;
  if (pins.size() > kMaxResolved) refuse("too many anchors");
  std::stable_sort(pins.begin(), pins.end(), [](const Anchor& a, const Anchor& b) { return a.target < b.target; });
  std::vector<Anchor> sorted;
  for (const Anchor& pin : pins) {
    if (!sorted.empty() && sorted.back().target == pin.target) {
      if (sorted.back().source != pin.source)
        refuse("conflicting anchors on Target frame " + std::to_string(pin.target) + ": " + std::to_string(sorted.back().source) +
               " and " + std::to_string(pin.source));
      continue;
    }
    if (!sorted.empty() && pin.source < sorted.back().source)
      refuse("anchors decrease on Source: frame " + std::to_string(pin.target) + " follows frame " +
             std::to_string(sorted.back().target));
    sorted.push_back(pin);
  }
  const std::int64_t lastGraph = targetStart + static_cast<std::int64_t>(n - 1);
  const std::optional<std::int64_t> hold = options.holdAfter;
  if (hold) {
    if (*hold < targetStart || *hold > lastGraph)
      refuse("hold_after frame " + std::to_string(*hold) + " is outside the Target trim");
    if (static_cast<std::size_t>(*hold - targetStart) < shots.back().targetBegin)
      refuse("hold_after frame " + std::to_string(*hold) + " is before the final Target shot");
  }
  std::vector<std::pair<std::size_t, std::size_t>> pinOf;
  for (const Anchor& a : sorted) {
    const std::string t = std::to_string(a.target);
    if (a.target < targetStart) refuse("anchor Target frame " + t + " is before the analysed range");
    const std::size_t row = static_cast<std::size_t>(a.target - targetStart);
    if (row >= n) refuse("anchor Target frame " + t + " is outside the analysed range");
    if (hold && a.target > *hold) refuse("anchor Target frame " + t + " is after the active end " + std::to_string(*hold));
    const auto found = std::find(frames.begin(), frames.end(), a.source);
    if (found == frames.end()) refuse("anchor Source frame " + std::to_string(a.source) + " is not an addressable table entry");
    const std::size_t j = static_cast<std::size_t>(found - frames.begin());
    const auto shot = std::find_if(shots.begin(), shots.end(),
                                   [&](const Shot& s) { return row >= s.targetBegin && row < s.targetEnd; });
    if (shot == shots.end()) refuse("anchor Target frame " + t + " is outside every shot");
    if (j < shot->sourceBegin || j >= shot->sourceEnd)
      refuse("anchor Target frame " + t + " and Source frame " + std::to_string(a.source) + " are not paired in one shot");
    pinOf.emplace_back(row, j);
  }

  const std::size_t activeEnd = hold ? static_cast<std::size_t>(*hold - targetStart) + 1 : n;
  std::vector<double> x;
  for (const std::int64_t o : native) x.push_back(static_cast<double>(o));
  const double rateV = (static_cast<double>(in.coverage.rate.num) * static_cast<double>(in.targetFps.den)) /
                       (static_cast<double>(in.coverage.rate.den) * static_cast<double>(in.targetFps.num));
  std::vector<std::optional<Decision>> decisions(n);
  std::size_t activeTotal = 0;

  for (std::size_t shot = 0; shot < shots.size(); ++shot) {
    checkCancel(cancelled);
    const Shot& span = shots[shot];
    const std::size_t sLo = span.targetBegin, sHi = std::min<std::size_t>(span.targetEnd, activeEnd);
    const std::size_t cols = span.sourceEnd - span.sourceBegin;
    if (sLo >= sHi || cols == 0) continue;
    const std::size_t dLo = span.sourceBegin;
    const std::size_t rows = sHi - sLo;
    const std::string shotName = "shot " + std::to_string(shot);
    std::vector<std::pair<std::size_t, std::size_t>> shotPins, local;
    for (const auto& p : pinOf)
      if (p.first >= sLo && p.first < sHi) {
        shotPins.push_back(p);
        local.emplace_back(p.first - sLo, p.second - dLo);
      }

    std::vector<std::int64_t> ticks;
    for (std::size_t row = sLo; row < sHi; ++row) ticks.push_back(targetStart + static_cast<std::int64_t>(row));
    selectSubject(&in.targetSamples[sLo], rows, ticks.data());
    normalizeSamples(&in.targetSamples[sLo], rows, ticks.data(), in.targetFps);
    selectSubject(&in.sourceSamples[dLo], cols, &native[dLo]);
    normalizeSamples(&in.sourceSamples[dLo], cols, &native[dLo], in.coverage.rate);

    std::vector<std::uint8_t> eligible(cols, 0);
    for (std::size_t i = 0; i < cols; ++i) eligible[i] = associated(in.sourceSamples[dLo + i]) ? 1 : 0;
    bool targetEvidence = false, sourceEvidence = false;
    for (std::size_t r = 0; r < rows; ++r) targetEvidence = targetEvidence || in.targetSamples[sLo + r].eligible;
    for (const std::uint8_t e : eligible) sourceEvidence = sourceEvidence || e;
    if (!targetEvidence || !sourceEvidence) refuse(shotName + " has no eligible paired subject evidence");

    // Rule 2: every active Target x real Source pair before anchor restrictions.
    const float nan = std::numeric_limits<float>::quiet_NaN();
    std::vector<float> costsP(rows * cols, nan), costsL(rows * cols, nan);
    std::uint32_t ops = 0;
    for (std::size_t row = 0; row < rows; ++row)
      for (std::size_t i = 0; i < cols; ++i) {
        if (++ops >= kCheckEvery) {
          ops = 0;
          checkCancel(cancelled);
        }
        const PairCost cost = scorePair(in.targetSamples[sLo + row], in.sourceSamples[dLo + i], options.priority);
        costsP[row * cols + i] = cost.patch.value_or(nan);
        costsL[row * cols + i] = cost.landmark.value_or(nan);
      }

    const auto rankChannel = [&](const std::vector<float>& costs) {
      ChannelRanks out;
      std::vector<double> gaps;
      // Orders by cost, then by earlier original index.
      const auto rank = [&](std::size_t count, const auto& at) {
        std::optional<std::size_t> first, second;
        for (std::size_t i = 0; i < count; ++i) {
          const float c = at(i);
          if (!std::isfinite(c)) continue;
          if (!first || c < at(*first)) {
            second = first;
            first = i;
          } else if (!second || c < at(*second)) {
            second = i;
          }
        }
        Rank r;
        r.winner = first;
        r.runner = second;
        if (second) r.gap = std::max(static_cast<double>(at(*second) - at(*first)), 0.0);
        return r;
      };
      for (std::size_t row = 0; row < rows; ++row) {
        out.rows.push_back(rank(cols, [&](std::size_t i) { return costs[row * cols + i]; }));
        gaps.push_back(out.rows.back().gap.value_or(0.0));
      }
      out.scale = std::max(gapMedian(gaps), kGapFloor);
      for (std::size_t i = 0; i < cols; ++i)
        out.cols.push_back(rank(rows, [&](std::size_t row) { return costs[row * cols + i]; }));
      return out;
    };
    const ChannelRanks ranksP = rankChannel(costsP), ranksL = rankChannel(costsL);

    // Rule 3: unary costs.
    std::vector<std::vector<double>> unary(rows, std::vector<double>(cols, kInf));
    for (std::size_t row = 0; row < rows; ++row) {
      const std::int64_t graph = targetStart + static_cast<std::int64_t>(sLo + row);
      std::optional<std::size_t> pinCol;
      std::size_t loCol = 0, hiCol = cols - 1;
      for (const auto& p : local) {
        if (p.first == row && !pinCol) pinCol = p.second;
        if (p.first < row) loCol = p.second;
      }
      for (const auto& p : local)
        if (p.first > row) {
          hiCol = p.second;
          break;
        }
      if (pinCol) {
        unary[row][*pinCol] = 0.0;
        continue;
      }
      bool any = false;
      for (std::size_t i = loCol; i <= hiCol; ++i) {
        if (!eligible[i]) continue;
        any = true;
        double total = 0.0;
        int channels = 0;
        for (int c = 0; c < 2; ++c) {
          const ChannelRanks& ranks = c ? ranksL : ranksP;
          const std::vector<float>& costs = c ? costsL : costsP;
          if (!std::isfinite(costs[row * cols + i])) continue;
          const double cost = costs[row * cols + i];
          ++channels;
          const Rank& rank = ranks.rows[row];
          const double g = rank.gap.value_or(0.0);
          if (!rank.winner) continue;
          const double rowMin = costs[row * cols + *rank.winner];
          const Rank& col = ranks.cols[i];
          const bool rowUnique = !rank.runner || costs[row * cols + *rank.winner] < costs[row * cols + *rank.runner];
          const bool colUnique = col.winner && (!col.runner || costs[*col.winner * cols + i] < costs[*col.runner * cols + i]);
          const double r = (rank.winner == i && col.winner == row && rowUnique && colUnique) ? 1.0 : 0.0;
          const double ratio = std::min(std::max((cost - rowMin) / ranks.scale, 0.0), 8.0);
          total += 0.5 * (0.25 + 0.75 * r * std::min(g / kGapFloor, 1.0)) * ratio;
        }
        unary[row][i] = channels == 0 ? kUnsupported : total + 0.5 * static_cast<double>(2 - channels);
      }
      if (!any) refuse("Target frame " + std::to_string(graph) + " has no eligible automatic donor inside its pin bounds");
    }

    // Rule 4: the monotone DP.
    std::vector<double> previous = unary[0];
    std::vector<std::vector<std::optional<std::size_t>>> back(rows);
    back[0].resize(cols);
    for (std::size_t row = 1; row < rows; ++row) {
      checkCancel(cancelled);
      const std::size_t trow = sLo + row;
      const std::pair<std::size_t, std::size_t>*before = nullptr, *after = nullptr;
      for (const auto& p : shotPins) {
        if (p.first <= trow) before = &p;
        if (p.first >= trow && !after) after = &p;
      }
      double v = rateV;
      if (before && after && after->first > before->first)
        v = (x[after->second] - x[before->second]) / (static_cast<double>(after->first) - static_cast<double>(before->first));
      std::vector<double> current(cols, kInf);
      std::vector<std::optional<std::size_t>> bp(cols);
      dcMinimize(previous, x.data(), v, 0, cols - 1, 0, cols - 1, bp, cancelled);
      checkCancel(cancelled);
      for (std::size_t i = 0; i < cols; ++i) {
        if (!std::isfinite(unary[row][i]) || !bp[i]) continue;
        const std::size_t k = *bp[i];
        // Parity with the app: the DP and the retained phases index x by the shot-local column (no donor offset).
        const double d = x[i] - x[k] - v;
        current[i] = unary[row][i] + previous[k] + kStepPenalty * d * d;
      }
      back[row] = std::move(bp);
      previous = std::move(current);
    }

    std::optional<std::size_t> bestCol;
    double bestValue = kInf;
    for (std::size_t i = 0; i < cols; ++i)
      if (previous[i] < bestValue) {
        bestValue = previous[i];
        bestCol = i;
      }
    if (!bestCol) refuse(shotName + " has no finite timing state for its active Target rows");
    std::vector<std::size_t> chosen(rows, 0);
    chosen[rows - 1] = *bestCol;
    for (std::size_t row = rows - 1; row >= 1; --row) {
      checkCancel(cancelled);
      const auto k = back[row][chosen[row]];
      if (!k) refuse(shotName + " lost its traceback at Target row " + std::to_string(sLo + row));
      chosen[row - 1] = *k;
    }

    // Rule 5: confidence classes.
    std::vector<RowStatus> statuses(rows, RowStatus::Unresolved);
    std::vector<std::uint8_t> conflicts(rows, 0);
    for (std::size_t row = 0; row < rows; ++row) {
      const std::size_t trow = sLo + row, i = chosen[row], j = dLo + i;
      const float costP = costsP[row * cols + i], costL = costsL[row * cols + i];
      const Rank &rp = ranksP.rows[row], &rl = ranksL.rows[row];
      conflicts[row] = rp.winner && rl.winner && *rp.winner != *rl.winner;
      bool pinned = false;
      for (const auto& p : shotPins) pinned = pinned || (p.first == trow && p.second == j);
      if (pinned) {
        statuses[row] = RowStatus::Manual;
        continue;
      }
      const bool usable = std::isfinite(costP) || std::isfinite(costL);
      const double gapP = rp.gap.value_or(0.0), gapL = rl.gap.value_or(0.0);
      const bool positive = gapP > 0.0 || gapL > 0.0;
      const bool strict = usable && positive && gapP >= kStrictGap && gapL >= kStrictGap && ranksP.cols[i].gap.value_or(0.0) > 0.0 &&
                          ranksL.cols[i].gap.value_or(0.0) > 0.0 && rp.winner == i && rl.winner == i &&
                          ranksP.cols[i].winner == row && ranksL.cols[i].winner == row && !conflicts[row] &&
                          lipsEvidence(in, options.priority, trow, j);
      statuses[row] = strict ? RowStatus::Strict : (usable && positive) ? RowStatus::Approximate : RowStatus::Unresolved;
    }

    // Rule 6: fills, open ends, clamps and the nearest eligible donor.
    std::vector<std::size_t> retained;
    std::vector<double> phases(rows, std::numeric_limits<double>::quiet_NaN());
    for (std::size_t row = 0; row < rows; ++row)
      if (statuses[row] != RowStatus::Unresolved) {
        retained.push_back(row);
        phases[row] = x[chosen[row]];
      }
    for (std::size_t k = 0; k + 1 < retained.size(); ++k) {
      const std::size_t a = retained[k], b = retained[k + 1];
      const double width = static_cast<double>(b - a);
      for (std::size_t row = a + 1; row < b; ++row) {
        const double t = static_cast<double>(row - a) / width;
        phases[row] = phases[a] * (1.0 - t) + phases[b] * t;
      }
    }
    if (!retained.empty()) {
      const std::size_t first = retained.front(), last = retained.back();
      for (std::size_t row = 0; row < first; ++row) phases[row] = phases[first] - rateV * static_cast<double>(first - row);
      for (std::size_t row = last + 1; row < rows; ++row) phases[row] = phases[last] + rateV * static_cast<double>(row - last);
    } else {
      const auto first = std::find(eligible.begin(), eligible.end(), 1);
      if (first == eligible.end()) refuse(shotName + " has eligible evidence but no eligible donor to start its timing");
      const std::size_t i = static_cast<std::size_t>(first - eligible.begin());
      for (std::size_t row = 0; row < rows; ++row) phases[row] = x[i] + rateV * static_cast<double>(row);
    }
    std::vector<std::pair<std::optional<std::size_t>, std::optional<std::size_t>>> bracket(rows);
    if (!retained.empty()) {
      for (std::size_t k = 0; k + 1 < retained.size(); ++k)
        for (std::size_t row = retained[k] + 1; row < retained[k + 1]; ++row) bracket[row] = {retained[k], retained[k + 1]};
      for (std::size_t row = 0; row < retained.front(); ++row) bracket[row] = {std::nullopt, retained.front()};
      for (std::size_t row = retained.back() + 1; row < rows; ++row) bracket[row] = {retained.back(), std::nullopt};
    }
    std::vector<std::uint8_t> clamped(rows, 0);
    std::uint32_t fillOps = 0;
    for (std::size_t row = 0; row < rows; ++row) {
      if (statuses[row] != RowStatus::Unresolved) continue;
      if (++fillOps >= kCheckEvery) {
        fillOps = 0;
        checkCancel(cancelled);
      }
      const std::size_t loCol = bracket[row].first ? chosen[*bracket[row].first] : 0;
      const std::size_t hiCol = bracket[row].second ? chosen[*bracket[row].second] : cols - 1;
      const double loX = x[dLo + loCol], hiX = x[dLo + hiCol];
      double phase = phases[row];
      if (!std::isfinite(phase)) refuse(shotName + " cannot place Target row " + std::to_string(sLo + row) + " between retained rows");
      if (phase < loX) {
        phase = loX;
        clamped[row] = 1;
      }
      if (phase > hiX) {
        phase = hiX;
        clamped[row] = 1;
      }
      std::optional<std::size_t> best;
      double bestDistance = kInf;
      for (std::size_t i = loCol; i <= hiCol; ++i) {
        if (!eligible[i]) continue;
        const double distance = std::fabs(phase - x[dLo + i]);
        if (distance < bestDistance) {
          bestDistance = distance;
          best = i;
        }
      }
      if (!best) refuse(shotName + " has no eligible donor to fill Target row " + std::to_string(sLo + row));
      chosen[row] = *best;
      // The stored phase of a filled row stays the interpolation; only the donor snaps.
    }

    std::optional<std::size_t> previousDonor;
    for (std::size_t row = 0; row < rows; ++row) {
      const std::size_t trow = sLo + row, i = chosen[row], j = dLo + i;
      const PairCost cost = scorePair(in.targetSamples[trow], in.sourceSamples[j], options.priority);
      const Rank &rp = ranksP.rows[row], &rl = ranksL.rows[row], &cp = ranksP.cols[i], &cl = ranksL.cols[i];
      Decision d;
      d.graph = targetStart + static_cast<std::int64_t>(trow);
      d.shot = static_cast<std::uint32_t>(shot);
      d.phase = phases[row];
      d.donor = static_cast<std::uint32_t>(j);
      d.native = native[j];
      d.frame = frames[j];
      d.patch = cost.patch;
      d.landmark = cost.landmark;
      d.offsets = cost.offsets;
      d.support = cost.support;
      d.flags = cost.flags;
      d.patchChannel = {u32(rp.winner), u32(rp.runner), u32(cp.winner), u32(cp.runner), f32(rp.gap), f32(cp.gap)};
      d.landmarkChannel = {u32(rl.winner), u32(rl.runner), u32(cl.winner), u32(cl.runner), f32(rl.gap), f32(cl.gap)};
      d.status = statuses[row];
      for (const auto& p : shotPins) d.anchor = d.anchor || (p.first == trow && p.second == j);
      d.conflict = conflicts[row] != 0;
      d.cadence = previousDonor && *previousDonor == i;
      d.clamped = clamped[row] != 0;
      previousDonor = i;
      decisions[trow] = d;
    }
    activeTotal += rows;
    progress(std::min(static_cast<float>(activeTotal) / static_cast<float>(activeEnd), 1.0f));
  }

  if (hold) {
    const std::size_t lastRow = static_cast<std::size_t>(*hold - targetStart);
    if (!decisions[lastRow]) refuse("the active end frame " + std::to_string(*hold) + " produced no decision");
    for (std::size_t trow = lastRow + 1; trow < n; ++trow) {
      Decision held = *decisions[lastRow];
      held.graph = targetStart + static_cast<std::int64_t>(trow);
      held.hold = true;
      decisions[trow] = held;
    }
  }
  std::vector<Decision> out;
  for (std::size_t row = 0; row < n; ++row) {
    if (!decisions[row]) refuse("Target row " + std::to_string(row) + " received no timing decision");
    out.push_back(*decisions[row]);
  }
  checkCancel(cancelled);
  return out;
}

std::vector<ResolvedSample> resolveSamples(const Inputs& in, const std::vector<Decision>& decisions,
                                           const PerformanceOptions& options, const CancelFn& cancelled) {
  const std::size_t n = decisions.size();
  if (n != in.targetCount)
    refuse("resolve_samples received " + std::to_string(n) + " decisions for " + std::to_string(in.targetCount) + " Target rows");
  if (n > kMaxResolved) refuse("Target row count " + std::to_string(n) + " exceeds the resolution limit 4096");
  const auto& native = in.coverage.native;
  const auto& frames = in.coverage.frames;
  if (frames.size() > kMaxResolved)
    refuse("the donor table has " + std::to_string(frames.size()) + " entries; the resolution limit is 4096");
  std::optional<std::size_t> holdRow;
  if (options.holdAfter) {
    const std::int64_t r = *options.holdAfter - in.targetStart;
    if (r < 0 || static_cast<std::size_t>(r) >= n)
      refuse("hold_after frame " + std::to_string(*options.holdAfter) + " is outside the analysed range");
    holdRow = static_cast<std::size_t>(r);
  }
  const std::size_t activeEnd = holdRow ? *holdRow + 1 : n;
  for (std::size_t row = 0; row < n; ++row) {
    const Decision& d = decisions[row];
    const std::string where = "Target row " + std::to_string(row);
    if (d.graph != in.targetStart + static_cast<std::int64_t>(row)) refuse(where + " does not match its graph frame");
    if (d.donor >= frames.size()) refuse(where + " donor " + std::to_string(d.donor) + " is outside the donor table");
    if (d.native != native[d.donor] || d.frame != frames[d.donor]) refuse(where + " donor identity does not match the table");
    if (d.shot >= in.shots.size()) refuse(where + " shot " + std::to_string(d.shot) + " is outside the shots");
    const Shot& span = in.shots[d.shot];
    if (row < span.targetBegin || row >= span.targetEnd || d.donor < span.sourceBegin || d.donor >= span.sourceEnd)
      refuse(where + " and its donor are not paired in one shot");
    if (!std::isfinite(d.phase)) refuse(where + " has a non-finite phase");
    if (d.hold != (row >= activeEnd)) refuse(where + " hold state does not match the active end");
    if (d.hold && d.phase != decisions[*holdRow].phase)
      refuse("held " + where + " does not copy the active end phase exactly");
  }
  for (std::size_t shot = 0; shot < in.shots.size(); ++shot) {
    double previous = -kInf;
    for (std::size_t row = in.shots[shot].targetBegin; row < std::min<std::size_t>(in.shots[shot].targetEnd, activeEnd); ++row) {
      if (decisions[row].phase < previous)
        refuse("shot " + std::to_string(shot) + " phases decrease at Target row " + std::to_string(row));
      previous = decisions[row].phase;
    }
  }

  std::vector<std::uint8_t> locked(n, 0);
  for (const Shot& span : in.shots) {
    const std::size_t lo = span.targetBegin, hi = std::min<std::size_t>(span.targetEnd, activeEnd);
    if (lo < hi) locked[lo] = locked[hi - 1] = 1;
  }
  if (holdRow) locked[*holdRow] = 1;
  for (std::size_t row = 0; row < activeEnd; ++row) {
    const Decision& d = decisions[row];
    if (d.anchor || d.status == RowStatus::Manual || d.status == RowStatus::Strict) locked[row] = 1;
  }

  struct Run {
    std::size_t start, end, donor, dLo, dHi, tLo, tHi;
  };
  std::vector<Run> runs;
  for (const Shot& span : in.shots) {
    const std::size_t tLo = span.targetBegin, tHi = std::min<std::size_t>(span.targetEnd, activeEnd);
    std::optional<std::size_t> start;
    std::size_t donor = 0, from = 0;
    for (std::size_t row = tLo; row < tHi; ++row) {
      const Decision& d = decisions[row];
      const bool joins = !locked[row] && d.phase == static_cast<double>(native[d.donor]);
      if (start && joins && d.donor == donor && in.targetAdjacent[row]) continue;
      if (start) runs.push_back({from, row, donor, span.sourceBegin, span.sourceEnd, tLo, tHi});
      if (joins) {
        start = row;
        from = row;
        donor = d.donor;
      } else {
        start.reset();
      }
    }
    if (start) runs.push_back({from, tHi, donor, span.sourceBegin, span.sourceEnd, tLo, tHi});
  }

  std::vector<std::optional<double>> refined(n);
  std::vector<SampleReason> reasons(n, SampleReason::Unresolved);
  std::vector<Protect> protects(n, Protect::None);
  std::vector<std::uint8_t> constrained(n, 0);
  const auto set = [&](std::size_t row, SampleReason r, Protect p) {
    reasons[row] = r;
    protects[row] = p;
  };
  for (std::size_t row = 0; row < activeEnd; ++row) {
    if (!locked[row]) continue;
    const Decision& d = decisions[row];
    set(row,
        d.anchor || d.status == RowStatus::Manual ? SampleReason::Manual
        : d.status == RowStatus::Strict           ? SampleReason::Strict
        : holdRow && row == *holdRow              ? SampleReason::ActiveEnd
                                                  : SampleReason::ShotEdge,
        Protect::None);
  }

  for (const Run& run : runs) {
    const std::size_t length = run.end - run.start;
    const double centre = decisions[run.start].phase;
    if (length == 1) {
      set(run.start, SampleReason::Singleton, Protect::None);
      continue;
    }
    std::vector<std::uint8_t> free(length, 0);
    for (std::size_t i = 0; i < length; ++i) {
      const std::size_t row = run.start + i;
      const Decision& d = decisions[row];
      const bool both = associated(in.targetSamples[row]) && associated(in.sourceSamples[run.donor]);
      const bool lips = lipsEvidence(in, options.priority, row, run.donor);
      const bool adjacent = in.targetAdjacent[row] && (row + 1 >= n || in.targetAdjacent[row + 1]);
      const bool cost = (d.patch && std::isfinite(*d.patch)) || (d.landmark && std::isfinite(*d.landmark));
      if (d.status == RowStatus::Approximate && both && lips && adjacent && cost) {
        free[i] = 1;
      } else if (d.status != RowStatus::Approximate) {
        set(row, SampleReason::Unresolved, Protect::None);
      } else {
        set(row, SampleReason::Protected,
            !both ? Protect::NoAssociation : !lips ? Protect::NoPriorityEvidence : !adjacent ? Protect::NoAdjacency : Protect::NoCost);
      }
    }
    std::size_t i = 0;
    while (i < length) {
      if (!free[i]) {
        ++i;
        continue;
      }
      const std::size_t b0 = i;
      while (i < length && free[i]) ++i;
      const std::size_t k = i - b0, row0 = run.start + b0, row1 = run.start + i;
      double lo = centre - 0.5, hi = centre + 0.5;
      Protect loCause = Protect::None, hiCause = Protect::None;
      if (row0 > run.tLo && decisions[row0 - 1].phase == centre && !refined[row0 - 1]) lo = centre;
      if (row1 < run.tHi && decisions[row1].phase == centre && !refined[row1]) hi = centre;
      const std::int64_t c = static_cast<std::int64_t>(centre);
      if (run.donor > run.dLo) {
        const std::size_t nb = run.donor - 1;
        if (native[nb] != c - 1 || !associated(in.sourceSamples[nb])) {
          lo = centre;
          loCause = Protect::NotNeighbour;
        } else if (in.sourceVeto[nb]) {
          // The app's veto entry of the lower neighbour.
          lo = centre;
          loCause = Protect::Veto;
        }
      } else {
        lo = centre;
        loCause = Protect::NotNeighbour;
      }
      if (run.donor + 1 < run.dHi) {
        const std::size_t nb = run.donor + 1;
        if (native[nb] != c + 1 || !associated(in.sourceSamples[nb])) {
          hi = centre;
          hiCause = Protect::NotNeighbour;
        } else if (in.sourceVeto[nb]) {
          hi = centre;
          hiCause = Protect::Veto;
        }
      } else {
        hi = centre;
        hiCause = Protect::NotNeighbour;
      }
      const bool degenerate = lo == centre && hi == centre;
      SampleReason reason = SampleReason::Refined;
      Protect protect = Protect::None;
      if (degenerate && (loCause == Protect::Veto || hiCause == Protect::Veto)) {
        reason = SampleReason::Protected;
        protect = Protect::Veto;
      } else if (degenerate && (loCause == Protect::NotNeighbour || hiCause == Protect::NotNeighbour)) {
        reason = SampleReason::Protected;
        protect = Protect::NotNeighbour;
      }
      const double kf = static_cast<double>(k), width = hi - lo;
      std::uint32_t ops = 0;
      for (std::size_t j = 0; j < k; ++j) {
        const std::size_t row = row0 + j;
        if (++ops >= kCheckEvery) {
          ops = 0;
          checkCancel(cancelled);
        }
        set(row, reason, protect);
        if (lo == hi) {
          constrained[row] = 1;
          continue;
        }
        const double f = lo + width * static_cast<double>(2 * j + 1) / (2.0 * kf);
        if (!(lo <= f && f <= hi && std::fabs(f - centre) <= 0.5))
          refuse("the refinement interval of Target row " + std::to_string(row) + " collapsed");
        refined[row] = f;
      }
    }
  }

  std::vector<ResolvedSample> out;
  double previousPhase = -kInf;
  std::optional<std::uint32_t> previousShot;
  for (std::size_t row = 0; row < n; ++row) {
    checkCancel(cancelled);
    const Decision& d = decisions[row];
    ResolvedSample s;
    s.shot = d.shot;
    if (d.hold) {
      s.phase = decisions[*holdRow].phase;
      s.op.kind = SampleOpKind::Hold;
      s.op.a = static_cast<std::uint32_t>(*holdRow);
      s.reason = SampleReason::Held;
      out.push_back(s);
      continue;
    }
    const double phase = refined[row].value_or(d.phase);
    if (previousShot == d.shot && phase < previousPhase) refuse("the refined phases decrease at Target row " + std::to_string(row));
    previousShot = d.shot;
    previousPhase = phase;
    s.phase = phase;
    s.op = resolveOp(in, phase, row, d.shot);
    s.reason = reasons[row];
    s.protect = protects[row];
    s.constrained = constrained[row] != 0;
    out.push_back(s);
  }
  checkCancel(cancelled);
  return out;
}

}  // namespace shiftloom::ma::perf
