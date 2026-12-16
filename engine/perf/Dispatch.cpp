#include "engine/perf/Follow.h"
#include "engine/perf/Dispatch.h"
#include "engine/perf/Face.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <exception>
#include <new>
#include <thread>

#include "engine/FastSolve.h"
#include "engine/Proxy.h"
#include "engine/NativeInput.h"
#include "engine/perf/Images.h"

namespace shiftloom::ma::perf {
namespace {

constexpr std::size_t kQ = static_cast<std::size_t>(kProxyWidth) * kProxyHeight;

// The app's FrameMeta for the FastSolve path (plugins/motion_alignment/cli/CompAlign.cpp): ordinals, not host time.
FrameMeta makeMeta(const char* role, std::int64_t i, std::int64_t count, std::uint32_t w, std::uint32_t h) {
  FrameMeta m;
  m.role = role;
  m.frame = i;
  m.rangeFirst = 0;
  m.rangeLast = count - 1;
  m.time = Rational{i, 1};
  m.timeOrigin = Rational{0, 1};
  m.fps = Rational{1, 1};
  m.par = Rational{1, 1};
  m.view = "main";
  m.proxy[0] = Rational{1, 1};
  m.proxy[1] = Rational{1, 1};
  m.format[0] = 0;
  m.format[1] = 0;
  m.format[2] = w;
  m.format[3] = h;
  m.bbox[0] = 0;
  m.bbox[1] = 0;
  m.bbox[2] = w;
  m.bbox[3] = h;
  m.channels = "RGBA";
  return m;
}

void record(Hooks& hooks, Role role, std::int64_t frame, const Picture& picture) {
  std::string error;
  if (!hooks.identity->record(role, frame, picture, error)) broke("the analysed input cannot be identified: " + error);
}

void sameFormat(const Picture& p, const Timeline& t, const char* what) {
  if (p.formatWidth != t.formatWidth || p.formatHeight != t.formatHeight)
    refuse(std::string(what) + ": the format changes inside the analysed range");
}

// Invocation-local checkpoint dispatcher. The host's callerCheckpoint runs synchronously only on the thread that
// entered analyse(); solver lanes never invoke it. Exceptions never pass through a solver callback: the first one
// is retained here, `stop` signals every lane to stop, and `rethrow()` surfaces the retained failure at the
// synchronous boundary before any result is interpreted — even when the stage itself already failed.
struct Checkpoints {
  Hooks& hooks;
  std::thread::id caller;  // captured on the thread that enters analyse().
  std::atomic<bool> stop{false};
  std::exception_ptr first;  // written and read only on the caller thread (tick() gates invocation).

  explicit Checkpoints(Hooks& h) : hooks(h), caller(std::this_thread::get_id()) {}

  void tick() {
    if (!hooks.callerCheckpoint || stop.load(std::memory_order_acquire)) return;
    if (std::this_thread::get_id() != caller) return;  // never invoke on a solver lane.
    try {
      hooks.callerCheckpoint();
    } catch (...) {
      if (!first) first = std::current_exception();
      stop.store(true, std::memory_order_release);  // cross-lane stop signal.
    }
  }

  // Cancellation wrapper: polls the host `cancelled` and reports true once a checkpoint failed. Never throws.
  CancelFn cancel() {
    return [this]() {
      if (stop.load(std::memory_order_acquire)) return true;
      tick();
      return stop.load(std::memory_order_acquire) || isCancelled(hooks.cancelled);
    };
  }

  bool failed() const { return static_cast<bool>(first); }

  Failure failure() const {
    std::string message;
    try {
      std::rethrow_exception(first);
    } catch (const std::exception& e) {
      message = e.what();
    } catch (...) {
      message = "the host checkpoint threw a non-standard exception";
    }
    return {Status::Failed, "the host checkpoint failed: " + message};
  }

  // Surface a retained checkpoint failure; no-op when healthy. Call before interpreting a stage result.
  void rethrow() const {
    if (!first) return;
    const Failure f = failure();
    throw Error(f.status, f.message);
  }
};

// A flat section of the solved curve repeats pixels, even with linear AE keys.
// Keep one exact match and distribute the remaining rows towards the next
// sample (backwards at the tail). Never move a manual match or a Hold After.
void spreadRepeats(const Inputs& inputs, const std::vector<Shot>& shots,
                   std::vector<ResolvedSample>& rows, const std::vector<bool>& pinned, bool nativePhase) {
  const auto& native = inputs.coverage.native;
  for (const auto& shot : shots) {
    for (std::size_t begin = shot.targetBegin, end; begin < shot.targetEnd; begin = end) {
      end = begin + 1;
      const auto& sample = rows[begin];
      if (sample.op.kind == SampleOpKind::Hold) break;
      const double centre = sample.phase;
      while (end < shot.targetEnd && rows[end].op.kind != SampleOpKind::Hold &&
             rows[end].phase == centre) ++end;
      if (end == begin + 1) continue;

      // Fast phases use table indices. Follow phases use native frame numbers,
      // which can start at a nonzero ordinal on a trimmed layer.
      const auto donor = sample.op.a;
      const bool fractional = sample.op.kind == SampleOpKind::Between;
      const double base = nativePhase ? static_cast<double>(native[donor]) : donor;
      const auto allowed = [&](std::uint32_t hi) {
        return hi > shot.sourceBegin && hi < shot.sourceEnd && !inputs.sourceVeto[hi] &&
               native[hi] - native[hi - 1] == 1;
      };
      const bool right = end < shot.targetEnd && rows[end].op.kind != SampleOpKind::Hold &&
                         rows[end].phase > centre && allowed(donor + 1);
      const bool left = begin > shot.targetBegin && rows[begin - 1].phase < centre &&
                        allowed(fractional ? donor + 1 : donor);
      if (!left && !right) continue;
      std::size_t first = right ? begin : end - 1, last = first;
      bool locked = false;
      for (auto k = begin; k < end; ++k) {
        if (!pinned[k]) continue;
        if (!locked) first = k;
        last = k;
        locked = true;
      }
      auto between = [&](std::size_t k, std::uint32_t lo, double phase, double origin) {
        const double f = phase - origin;
        if (!(f > 0 && f < 1)) return;
        auto& row = rows[k];
        row.phase = phase;
        row.op = {SampleOpKind::Between, lo, lo + 1, f};
        row.reason = SampleReason::Refined;
        row.protect = Protect::None;
      };
      if (left) {
        const double origin = fractional ? base : base - 1;
        const double span = centre - std::max(origin, rows[begin - 1].phase);
        for (auto k = begin; k < first; ++k)
          between(k, fractional ? donor : donor - 1, centre - span * (first - k) / (first - begin + 1), origin);
      }
      if (right) {
        const double span = std::min(base + 1, rows[end].phase) - centre;
        for (auto k = last + 1; k < end; ++k)
          between(k, donor, centre + span * (k - last) / (end - last), base);
      }
    }
  }
}

// Keep the closest Fast curve (least squares) with a minimum local speed.
// Subtracting the minimum ramp turns this into isotonic regression. Pool
// adjacent violations so a stall borrows time from both sides, without
// pushing drift through the rest of the shot.
void limitFastStalls(const Inputs& inputs, const std::vector<Shot>& shots,
                     const std::vector<std::uint8_t>& target, const std::vector<std::uint8_t>& mask,
                     const std::function<bool()>& cancel,
                     std::vector<ResolvedSample>& rows, const std::vector<bool>& pinned) {
  struct Block { double mean; std::size_t count; };
  std::vector<Block> blocks;
  std::vector<double> ramp(rows.size()), activity;
  const auto fit = [&](std::size_t first, std::size_t last) {
    if (last <= first + 1) return;
    const double start = rows[first].phase;
    const double distance = rows[last].phase - start;
    if (distance <= 0) return;
    // Only reconsider sustained stalls. Short fluctuations and uniform
    // slow motion keep the original solver's exact matches.
    const double rate = std::min(1.0, distance / (last - first));
    bool stalled = false;
    for (auto k = first + 5; k <= last; ++k)
      if (rows[k].phase - rows[k - 5].phase < 1.5 * rate) { stalled = true; break; }
    if (!stalled) return;

    // Estimate relative Target activity in this span. Suppress one-code
    // noise and cap large changes so a bright moving edge cannot dominate.
    activity.clear();
    for (auto k = first + 1; k <= last; ++k) {
      checkCancel(cancel);
      const auto offset = k * kQ;
      double change = 0, weight = 0;
      for (std::size_t j = offset; j < offset + kQ; ++j) {
        const int w = mask.empty() ? 1 : mask[j];
        const int delta = std::abs(int(target[j]) - int(target[j - kQ]));
        change += w * std::clamp(delta - 1, 0, 12);
        weight += w;
      }
      ramp[k] = weight ? change / weight : 0;
      activity.push_back(ramp[k]);
    }
    const auto middle = activity.begin() + activity.size() / 2;
    std::nth_element(activity.begin(), middle, activity.end());
    if (*middle <= 0) return;
    ramp[first] = 0;
    for (auto k = first + 1; k <= last; ++k) {
      const double motion = std::min(1.0, ramp[k] / *middle);
      // Do not increase the minimum speed through a stationary Target.
      ramp[k] = ramp[k - 1] + 0.7 * rate * motion;
    }
    const double ceiling = rows[last].phase - ramp[last];
    blocks.clear();
    for (auto k = first + 1; k < last; ++k) {
      Block b{rows[k].phase - ramp[k], 1};
      while (!blocks.empty() && blocks.back().mean > b.mean) {
        const auto prev = blocks.back();
        blocks.pop_back();
        b.count += prev.count;
        b.mean += (prev.mean - b.mean) * prev.count / b.count;
      }
      blocks.push_back(b);
    }
    auto k = first;
    for (const auto& b : blocks) {
      const double level = std::clamp(b.mean, start, ceiling);
      for (std::size_t n = 0; n < b.count; ++n) {
        auto& row = rows[++k];
        double phase = level + ramp[k];
        if (std::abs(phase - row.phase) < 1e-9) continue;
        if (std::abs(phase - std::round(phase)) < 1e-9) phase = std::round(phase);
        const auto lo = static_cast<std::uint32_t>(phase);
        row.phase = phase;
        row.op = phase == lo ? SampleOp{SampleOpKind::Direct, lo}
                             : SampleOp{SampleOpKind::Between, lo, lo + 1, phase - lo};
        row.reason = SampleReason::Refined;
      }
    }
  };
  const auto& native = inputs.coverage.native;
  for (const auto& shot : shots) {
    auto first = shot.targetBegin;
    for (auto i = first + 1; i < shot.targetEnd; ++i) {
      const auto& prev = rows[i - 1];
      const auto& curr = rows[i];
      bool split = curr.phase < prev.phase || curr.op.kind == SampleOpKind::Hold ||
                   prev.op.kind == SampleOpKind::Hold;
      for (auto d = prev.op.a + 1; !split && d <= curr.op.a; ++d)
        split = inputs.sourceVeto[d] || native[d] - native[d - 1] != 1;
      if (split) {
        fit(first, i - 1);
        first = i;
      } else if (pinned[i] || i + 1 == shot.targetEnd) {
        fit(first, i);
        first = i;
      }
    }
  }
}

// Refine a coarse Fast match only where both clips show the same moving
// subject. Compare changes from each shot's own background so a different
// set, crowd or lighting does not dominate the match.
void refineMotion(const Inputs& inputs, const std::vector<Shot>& shots, const std::vector<std::uint8_t>& target,
                  const std::vector<std::uint8_t>& source, const Timeline& timelineT, const Timeline& timelineS,
                  const CancelFn& cancel, std::vector<ResolvedSample>& rows, const std::vector<bool>& pinned) {
  constexpr int w = kProxyWidth / 4, h = kProxyHeight / 4, cells = w * h;
  // Work in the smaller clip's framing. A larger open-gate plate may have
  // been cropped or letterboxed by the generator. Compare both placements
  // using motion, keeping the complete plate unless the crop wins clearly.
  const double taRatio = double(timelineT.formatWidth) / timelineT.formatHeight;
  const double saRatio = double(timelineS.formatWidth) / timelineS.formatHeight;
  const bool largeTarget = std::uint64_t(timelineT.formatWidth) * timelineT.formatHeight >
                           std::uint64_t(timelineS.formatWidth) * timelineS.formatHeight;
  const double canvas = largeTarget ? saRatio : taRatio;
  bool fill = false;
  const auto plane = [&](const std::vector<std::uint8_t>& q, int frame, double aspect, float* dst) {
    const auto p = q.data() + frame * kQ;
    const double ratio = aspect / canvas;
    const double sy = fill ? std::min(1., ratio) : std::max(1., ratio);
    const double sx = sy / ratio;
    for (int y = 0; y < h; ++y) {
      const int top = int(std::round((kProxyHeight - 4) * .5 + (4 * y + 2 - kProxyHeight * .5) * sy));
      for (int x = 0; x < w; ++x) {
        const int left = int(std::round((kProxyWidth - 4) * .5 + (4 * x + 2 - kProxyWidth * .5) * sx));
        int sum = 0;
        if (top >= 0 && top <= kProxyHeight - 4 && left >= 0 && left <= kProxyWidth - 4) {
          for (int j = 0; j < 4; ++j) {
            const auto r = p + (top + j) * kProxyWidth + left;
            sum += r[0] + r[1] + r[2] + r[3];
          }
        }
        dst[y * w + x] = sum / 16.f;
      }
    }
  };
  const auto background = [&](const auto& q, int first, int end, double aspect) {
    constexpr int count = 9;
    std::vector<float> samples(count * cells), median(cells);
    for (int i = 0; i < count; ++i) {
      checkCancel(cancel);
      plane(q, first + i * (end - first - 1) / (count - 1), aspect, samples.data() + i * cells);
    }
    for (int j = 0; j < cells; ++j) {
      float vals[count];
      for (int i = 0; i < count; ++i) vals[i] = samples[i * cells + j];
      std::nth_element(vals, vals + count / 2, vals + count);
      median[j] = vals[count / 2];
    }
    return median;
  };
  const auto feature = [&](const auto& q, int frame, double aspect, const auto& bg, auto& dst) {
    plane(q, frame, aspect, dst.data());
    double energy = 0;
    for (int j = 0; j < cells; ++j) {
      float v = dst[j] - bg[j];
      dst[j] = std::copysign(std::clamp(std::abs(v) - 5.f, 0.f, 75.f), v);
      energy += dst[j] * dst[j];
    }
    return std::sqrt(energy);
  };
  std::vector<float> a(cells), b(cells);
  for (const auto& shot : shots) {
    const int first = shot.targetBegin, end = shot.targetEnd;
    if (end - first < 9 || shot.sourceEnd - shot.sourceBegin < 9) continue;
    fill = false;
    const auto alignment = [&]() {
      const auto tb = background(target, first, end, taRatio);
      const auto sb = background(source, shot.sourceBegin, shot.sourceEnd, saRatio);
      double score = 0;
      for (int k = 0; k < 9; ++k) {
        checkCancel(cancel);
        int i = first + k * (end - first - 1) / 8;
        double norm = feature(target, i, taRatio, tb, a) * feature(source, rows[i].op.a, saRatio, sb, b);
        if (norm < 4 * cells) continue;
        double dot = 0;
        for (int j = 0; j < cells; ++j) dot += a[j] * b[j];
        score += dot / norm;
      }
      return score / 9;
    };
    if (std::abs(taRatio / saRatio - 1.) > .01) {
      const double fitScore = alignment();
      fill = true;
      fill = alignment() > fitScore + .05;
    }
    const auto tb = background(target, first, end, taRatio);
    const auto sb = background(source, shot.sourceBegin, shot.sourceEnd, saRatio);
    std::vector<double> phases(end - first);
    int supported = 0;
    for (int i = first; i < end; ++i) {
      checkCancel(cancel);
      auto& phase = phases[i - first];
      phase = rows[i].phase;
      if (i == first || i + 1 == end || pinned[i] || rows[i].op.kind == SampleOpKind::Hold) continue;
      const double ta = feature(target, i, taRatio, tb, a);
      if (ta < 2 * std::sqrt(double(cells))) continue;
      const auto adjacent = [&](int j) {
        return !inputs.sourceVeto[j] && inputs.coverage.native[j] == inputs.coverage.native[j - 1] + 1;
      };
      const int center = static_cast<int>(std::round(phase));
      int lo = center, hi = center;
      while (lo > int(shot.sourceBegin) && lo > center - 4 && adjacent(lo)) --lo;
      while (hi + 1 < int(shot.sourceEnd) && hi < center + 4 && adjacent(hi + 1)) ++hi;
      double scores[9]{};
      for (int j = lo; j <= hi; ++j) {
        const double norm = feature(source, j, saRatio, sb, b);
        if (norm < 2 * std::sqrt(double(cells))) continue;
        double dot = 0;
        for (int k = 0; k < cells; ++k) dot += a[k] * b[k];
        scores[j - lo] = dot / (ta * norm);
      }
      const int peak = int(std::max_element(scores, scores + hi - lo + 1) - scores);
      const double best = scores[peak];
      double other = 0;
      for (int j = 0; j <= hi - lo; ++j)
        if (std::abs(peak - j) > 1) other = std::max(other, scores[j]);
      // Background changes lower absolute similarity. Require both a
      // distinct local peak and agreement across at least half the shot.
      if (best < .32 || best - other < .035) continue;
      ++supported;
      double match = lo + peak;
      if (peak > 0 && lo + peak < hi && best < .995) {
        const double l = best - scores[peak - 1], r = best - scores[peak + 1];
        if (l + r > .02) match += .5 * (l - r) / (l + r);
      }
      if (std::abs(match - phase) > .08) phase = match;
    }
    // A few accidental correlations do not justify changing the shot. Leave
    // endpoints, pins, and any conflicting or backwards edits intact.
    if (supported * 2 < end - first) continue;
    // Reject a conflicting run as a unit. Falling back one row at a
    // time can otherwise introduce a reversal at the next unchanged row.
    for (int i = first + 1; i < end - 1;) {
      const int begin = i;
      bool ordered = true;
      while (i < end - 1 && phases[i - first] != rows[i].phase) {
        ordered &= phases[i - first] > phases[i - first - 1];
        ++i;
      }
      if (!ordered || phases[i - first - 1] >= phases[i - first])
        for (int k = begin; k < i; ++k) phases[k - first] = rows[k].phase;
      ++i;
    }
    for (int i = first + 1; i < end - 1; ++i) {
      auto& row = rows[i];
      const double phase = phases[i - first];
      if (phase == row.phase) continue;
      const auto lo = static_cast<std::uint32_t>(phase);
      row.phase = phase;
      row.op =
          phase == lo ? SampleOp{SampleOpKind::Direct, lo} : SampleOp{SampleOpKind::Between, lo, lo + 1, phase - lo};
      row.reason = SampleReason::Refined;
    }
  }
}

void solveFast(const Request& request, Hooks& hooks, Analysis& out, const std::function<void(Stage, float)>& progress,
               Checkpoints& cp) {
  const Timeline &target = request.target, &source = request.source;
  const bool mask = request.settings.matchMask;
  const std::vector<std::int64_t> donors = legacyDonors(source).frames;
  const std::size_t nT = target.rows.size(), nS = donors.size();
  if (nT == 0) refuse("the Target range has no active rows");
  const CancelFn cancel = cp.cancel();
  cp.tick();
  cp.rethrow();  // surface a retained checkpoint failure before more work.

  FastPolicyRequest policy;
  policy.expectedLibraryDir = request.expectedOpenCvDir;
  FastPolicyIdentity identity;
  std::string error;
  if (!initializeFastPolicy(policy, identity, error)) broke("OpenCV binding refused: " + error);

  const auto planeBytes = checkedMul(checkedAdd(nS, checkedMul(nT, mask ? 2 : 1)), kQ);
  if (planeBytes >= request.fastBudgetBytes) refuse("Not enough memory for the analysis planes. Shorten the range or free memory.");
  const float total = static_cast<float>(nT + nS);
  std::size_t done = 0;
  std::vector<std::uint8_t> sourceQ(nS * kQ), targetQ(nT * kQ), targetMask(mask ? nT * kQ : 0);
  FastRoleInput ti, si;
  for (std::size_t i = 0; i < nS; ++i) {
    checkCancel(cancel);
    const Picture p = readFrame(*hooks.reader, Role::Source, donors[i]);
    sameFormat(p, source, "Source");
    record(hooks, Role::Source, donors[i], p);
    const std::vector<std::uint8_t> q = analysisQ(p, "Source frame " + std::to_string(donors[i]));
    std::copy(q.begin(), q.end(), sourceQ.begin() + static_cast<std::ptrdiff_t>(i * kQ));
    si.frames.push_back(makeMeta("source", static_cast<std::int64_t>(i), static_cast<std::int64_t>(nS), source.formatWidth,
                                 source.formatHeight));
    progress(Stage::Reading, 0.4f * static_cast<float>(++done) / total);
  }
  for (std::size_t i = 0; i < nT; ++i) {
    checkCancel(cancel);
    const std::int64_t frame = target.start + static_cast<std::int64_t>(i);
    const Picture p = readFrame(*hooks.reader, Role::Target, frame);
    sameFormat(p, target, "Target");
    record(hooks, Role::Target, frame, p);
    const std::vector<std::uint8_t> q = analysisQ(p, "Target frame " + std::to_string(frame));
    std::copy(q.begin(), q.end(), targetQ.begin() + static_cast<std::ptrdiff_t>(i * kQ));
    ti.frames.push_back(makeMeta("target", static_cast<std::int64_t>(i), static_cast<std::int64_t>(nT), target.formatWidth,
                                 target.formatHeight));
    if (mask) {
      const Picture m = readFrame(*hooks.reader, Role::Mask, frame);
      if (m.formatWidth != target.formatWidth || m.formatHeight != target.formatHeight)
        refuse("The Match mask must have the Target's size and frames");
      record(hooks, Role::Mask, frame, m);
      const std::vector<float> plane = maskPlane(m);
      bool nonFinite = false;
      buildMaskPlane8(plane.data(), static_cast<int>(m.formatWidth), static_cast<int>(m.formatHeight), false,
                      targetMask.data() + i * kQ, nonFinite);
    }
    progress(Stage::Reading, 0.4f * static_cast<float>(++done) / total);
  }

  ti.q = targetQ.data();
  si.q = sourceQ.data();
  ti.analysisIdentity = "linear-rec709";
  si.analysisIdentity = "linear-rec709";
  FastSolveOptions options;
  options.maxResidentBytes = request.fastBudgetBytes - planeBytes;
  options.detectCuts = request.settings.detectCuts;
  const bool fractional = request.sampleFast && request.settings.performance.sampling != Sampling::Whole;
  if (fractional && !hooks.slots) refuse("fractional sampling needs sample storage");
  options.wholeSourceFrames = request.settings.wholeFrames || fractional;
  options.bestEffortTiming = true;
  options.targetMask = mask ? targetMask.data() : nullptr;
  options.cancelRequested = cancel;
  const std::uint64_t units =
      std::max<std::uint64_t>(1, fastSolveWorkUnits(nT, nS, fastTimingStageActive(options, nT)));
  options.progress = [units, fractional, &progress](const char*, std::uint64_t d, std::uint64_t) {
    progress(Stage::Solving, 0.4f + (fractional ? 0.3f : 0.6f) * static_cast<float>(std::min(d, units)) / static_cast<float>(units));
  };
  cp.tick();
  cp.rethrow();  // surface a retained checkpoint failure before more work.
  const FastSolveResult result = fastSolve(ti, si, options);
  cp.tick();
  cp.rethrow();  // surface a host checkpoint failure before interpreting the result, even on failure.
  switch (result.status) {
    case FastSolveResult::Status::Ok: break;
    case FastSolveResult::Status::Cancelled: cancelledError();
    case FastSolveResult::Status::Refused: refuse("refused: " + result.message);
    case FastSolveResult::Status::InvalidInput: refuse(result.message);
    default: broke(result.message.empty() ? std::string("the solver failed") : result.message);
  }
  if (result.recipes.size() != nT) broke("the solver returned an incomplete recipe");
  const bool tiers = result.timing.size() == nT;

  // Fast mode pins exact pairs without changing the solved recipes at other frames.
  std::vector<bool> pinned(nT, false);
  out.donorFrames = donors;
  for (std::size_t i = 0; i < nT; ++i) {
    const FastRecipe& r = result.recipes[i];
    Recipe o;
    o.targetFrame = target.start + static_cast<std::int64_t>(i);
    o.method = static_cast<std::uint8_t>(r.method);
    for (int k = 0; k < 2; ++k) {
      o.donorIndex[k] = r.donorIndex[k];
      o.fieldDigest[k] = r.fieldDigest[k];
    }
    o.weight = r.blendWeight;
    o.flagged = r.flagged;
    if (tiers) {
      o.tier = static_cast<std::uint8_t>(result.timing[i].tier);
      o.guided = result.timing[i].guided;
      o.held = result.timing[i].held;
    }
    out.recipes.push_back(o);
  }
  for (const auto& pin : request.settings.performance.anchors) {
    auto donor = std::lower_bound(donors.begin(), donors.end(), pin.source);
    if (pin.target < target.start || pin.target > out.recipes.back().targetFrame ||
        donor == donors.end() || *donor != pin.source) refuse("Manual match outside the input ranges");
    const auto t = static_cast<std::size_t>(pin.target - target.start);
    const auto d = static_cast<std::uint32_t>(donor - donors.begin());
    if (pinned[t]) refuse("Only one manual match is allowed per Target frame");
    if (options.detectCuts) {
      bool within = false;
      for (std::size_t i = 0; i < result.targetShots.size(); ++i) {
        const auto& ts = result.targetShots[i];
        const auto& ss = result.sourceShots.at(i);
        if (t >= ts.begin && t < ts.end && d >= ss.begin && d < ss.end) within = true;
      }
      if (!within) refuse("Manual match crosses a detected cut");
    }
    Recipe exact;
    exact.targetFrame = pin.target;
    exact.donorIndex[0] = d;
    out.recipes[t] = exact;
    pinned[t] = true;
  }
  if (!fractional) return;
  if (!tiers) broke("the solver returned no retime phases");
  Inputs inputs;
  inputs.coverage = performanceTable(source);
  if (inputs.coverage.frames != donors) refuse("RIFE requires matching native Source coverage");
  inputs.targetCount = nT;
  inputs.sourceVeto = result.sourceVeto;
  out.donorNative = inputs.coverage.native;
  out.sourceRate = inputs.coverage.rate;
  std::vector<ResolvedSample> resolved(nT);
  for (std::size_t j = 0; j < result.targetShots.size(); ++j) {
    const auto& t = result.targetShots[j];
    const auto& s = result.sourceShots.at(j);
    out.shots.push_back({t.begin, t.end, s.begin, s.end});
    double previous = s.begin;
    for (std::size_t i = t.begin; i < t.end; ++i) {
      auto& sample = resolved[i];
      sample.shot = static_cast<std::uint32_t>(j);
      const double phase = result.timing[i].fractionalPhase;
      const auto donor = out.recipes[i].donorIndex[0];
      sample.phase = donor;
      sample.op.a = donor;
      sample.reason = SampleReason::Strict;
      const bool interpolate = phase >= previous && phase < s.end - 1 && phase != std::floor(phase);
      // Advance the original timing curve even when this particular output is pinned.
      previous = interpolate ? phase : result.recipes[i].donorIndex[0];
      if (!pinned[i] && interpolate) {
        const auto lo = static_cast<std::uint32_t>(phase);
        sample.phase = phase;
        sample.op = {SampleOpKind::Between, lo, lo + 1, phase - lo};
        sample.reason = SampleReason::Refined;
        out.recipes[i].held = false;
      }
    }
  }
  {  // Timing correction is independent of the interpolation backend.
    spreadRepeats(inputs, out.shots, resolved, pinned, false);
    limitFastStalls(inputs, out.shots, targetQ, targetMask, cancel, resolved, pinned);
    if (!mask && options.maxResidentBytes >= (1u << 20))
      refineMotion(inputs, out.shots, targetQ, sourceQ, target, source, cancel, resolved, pinned);
    for (std::size_t i = 0; i < nT; ++i)
      if (resolved[i].op.kind == SampleOpKind::Between) out.recipes[i].held = false;
  }
  cp.tick();
  cp.rethrow();
  const auto backend = sampleBackend(request.settings.performance.sampling);
  out.samples = stageSamples(inputs, resolved, backend, hooks.rife, *hooks.reader, *hooks.identity, *hooks.slots,
                             cancel, [&](float f) { progress(Stage::Solving, 0.70f + 0.29f * f); });
  cp.tick();
  cp.rethrow();
  out.sampled = true;
}

// timing.rs tier numbering shared with the FastSolve status display.
std::uint8_t tierOf(const Decision& d, bool interpolated) {
  if (d.hold || d.anchor) return 6;
  switch (d.status) {
    case RowStatus::Strict: return 1;
    case RowStatus::Approximate: return 3;
    case RowStatus::Unresolved: return interpolated ? 4 : 5;
    default: return 6;
  }
}

void solvePerformance(const Request& request, Hooks& hooks, Analysis& out, const std::function<void(Stage, float)>& progress,
                      Checkpoints& cp) {
  const PerformanceOptions& options = request.settings.performance;
  const bool fractional = options.sampling != Sampling::Whole;
  if (fractional && !hooks.slots) refuse("fractional sampling needs sample storage");
  const CancelFn cancel = cp.cancel();
  const float read = fractional ? 0.40f : 0.60f, solve = fractional ? 0.60f : 0.95f;
  cp.tick();
  cp.rethrow();  // surface a retained checkpoint failure before more work.
  if(fractional && !request.verifyDirectSource) refuse("Follow interpolation requires verified direct movie footage");
  if (fractional) {
    request.verifyDirectSource();
    checkCancel(cancel);
  }
  Inputs inputs = collectShots(request.target, request.source, request.settings.matchMask, request.settings.detectCuts, fractional,
                               request.followBudgetBytes,request.face, *hooks.reader, *hooks.identity, cancel,
                               [&](float f) { progress(Stage::Reading, read * f); });
  cp.tick();
  cp.rethrow();
  std::vector<Decision> decisions;
  std::vector<ResolvedSample> resolved;
  inputs.follow->solve(inputs,options,decisions,resolved,
                       [&](float f) { progress(Stage::Solving, read + (solve - read) * f); });
  inputs.follow.reset();
  cp.tick();
  cp.rethrow();
  if (fractional) {
    {  // Preserve the same protected and pinned rows on every backend.
      std::vector<bool> pinned(decisions.size());
      for (std::size_t i = 0; i < decisions.size(); ++i)
        pinned[i] = decisions[i].anchor || decisions[i].status == RowStatus::Manual ||
                    (options.holdAfter && decisions[i].graph == *options.holdAfter);
      spreadRepeats(inputs, inputs.shots, resolved, pinned, true);
    }
    out.samples = stageSamples(inputs, resolved, sampleBackend(options.sampling),
                               hooks.rife, *hooks.reader, *hooks.identity, *hooks.slots, cancel,
                               [&](float f) { progress(Stage::Solving, solve + (0.99f - solve) * f); });
    cp.tick();
    cp.rethrow();
    request.verifyDirectSource();
    checkCancel(cancel);
    out.sampled = true;
  }
  out.sourceRate = inputs.coverage.rate;
  out.donorFrames = inputs.coverage.frames;
  out.donorNative = inputs.coverage.native;
  out.shots = inputs.shots;
  out.decisions = decisions;
  for (std::size_t i = 0; i < decisions.size(); ++i) {
    const Decision& d = decisions[i];
    // Interpolated: retained rows on both sides inside the shot.
    bool before = false, after = false;
    for (std::size_t r = 0; r < decisions.size(); ++r) {
      if (decisions[r].shot != d.shot || decisions[r].status == RowStatus::Unresolved) continue;
      before = before || r < i;
      after = after || r > i;
    }
    Recipe o;
    o.targetFrame = d.graph;
    o.donorIndex[0] = o.donorIndex[1] = d.donor;
    o.flagged = d.status == RowStatus::Approximate || d.status == RowStatus::Unresolved || d.conflict || d.clamped;
    o.guided = request.settings.matchMask;
    o.held = d.hold;
    o.tier = tierOf(d, before && after);
    out.recipes.push_back(o);
  }
}

}  // namespace

Status analyse(const Request& request, Hooks& hooks, Analysis& out, Failure& failure) {
  failure = Failure();
  Checkpoints cp{hooks};
  // A retained host checkpoint failure surfaces first, even when this catch was raised by an internal
  // cancellation after the stop signal.
  const auto surface = [&failure, &cp](Status status, const std::string& message) {
    failure = cp.failed() ? cp.failure() : Failure{status, message};
  };
  try {
    if (!hooks.reader || !hooks.identity) refuse("the host supplied no inputs");
    const Timeline &target = request.target, &source = request.source;
    if (!target.formatWidth || !target.formatHeight || !source.formatWidth || !source.formatHeight)
      refuse("an input has no format");
    const auto progress = [&hooks](Stage stage, float f) {
      if (hooks.progress) hooks.progress(stage, f);
    };
    cp.tick();
    progress(Stage::Opening, 0.0f);
    cp.rethrow();
    checkCancel(hooks.cancelled);
    Analysis next;
    next.settings = request.settings;
    next.targetStart = target.start;
    next.targetFps = target.fps;
    next.sourceRate = source.fps;
    next.targetWidth = target.formatWidth;
    next.targetHeight = target.formatHeight;
    next.sourceWidth = source.formatWidth;
    next.sourceHeight = source.formatHeight;
    next.originX = target.originX;
    next.originY = target.originY;
    if (request.settings.followPerformance)
      solvePerformance(request, hooks, next, progress, cp);
    else
      solveFast(request, hooks, next, progress, cp);
    cp.tick();
    cp.rethrow();
    checkCancel(hooks.cancelled);
    progress(Stage::Solving, 1.0f);
    out = std::move(next);  // last: a throwing host progress callback must not leave `out` changed.
    return Status::Ok;
  } catch (const FaceWorkerExitUnconfirmed& e) {
    // Cleanup failed even if the host still has Cancel pressed.
    surface(Status::Failed, e.what());
    if (cp.failed()) failure.message += std::string(". ") + e.what();
    failure.workerExitUnconfirmed = true;
  } catch (const Error& e) {
    try {
      surface(isCancelled(hooks.cancelled) ? Status::Cancelled : e.status, e.what());
    } catch (...) {
      surface(Status::Failed, "Motion Align cancellation callback failed");
    }
  } catch (const std::bad_alloc&) {
    surface(Status::Failed, "Motion Align ran out of memory");
  } catch (const std::exception& e) {
    surface(Status::Failed, e.what());
  } catch (...) {
    surface(Status::Failed, "Unexpected Motion Align host callback failure");
  }
  return failure.status;
}

}  // namespace shiftloom::ma::perf
