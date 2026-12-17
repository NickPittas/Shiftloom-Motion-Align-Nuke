#include "engine/perf/Follow.h"
#include "engine/perf/Dispatch.h"
#include "engine/perf/Face.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <exception>
#include <limits>
#include <new>
#include <thread>

#include "engine/FastSolve.h"
#include "engine/Proxy.h"
#include "engine/NativeInput.h"
#include "engine/perf/Canvas.h"
#include "engine/perf/Images.h"
#include "engine/perf/Mode.h"
#include "engine/perf/People.h"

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
                   std::vector<ResolvedSample>& rows, const std::vector<bool>& pinned, bool nativePhase,
                   const std::vector<bool>& lockedRows = {}) {
  const auto& native = inputs.coverage.native;
  const auto lockedAt = [&](std::size_t k) { return k < lockedRows.size() && lockedRows[k]; };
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
        if (!pinned[k] && !lockedAt(k)) continue;
        if (!locked) first = k;
        last = k;
        locked = true;
      }
      auto between = [&](std::size_t k, std::uint32_t lo, double phase, double origin) {
        const double f = phase - origin;
        if (!(f > 0 && f < 1) || lockedAt(k)) return;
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
                     std::vector<ResolvedSample>& rows, const std::vector<bool>& pinned,
                     const std::vector<bool>& lockedRows = {}) {
  struct Block { double mean; std::size_t count; };
  const auto lockedAt = [&](std::size_t k) { return k < lockedRows.size() && lockedRows[k]; };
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
      } else if (pinned[i] || lockedAt(i) || i + 1 == shot.targetEnd) {
        fit(first, i);
        first = i;
      }
    }
  }
}

// ---- Shared timing refinement (plan R4 C5 as amended by corrections D1/D8/D11; timingRevision = 1) ----------------------
// The one timing refinement of the Fast path (Nuke and AE). Costs compare each Target row's foreground (row minus its shot's
// median background) with every candidate Source donor sampled at inverse(source[t]), on 160x90 float planes.
constexpr int kRefW = kProxyWidth / 4, kRefH = kProxyHeight / 4;
constexpr std::size_t kRefCells = static_cast<std::size_t>(kRefW) * kRefH;
constexpr std::uint64_t kRefPlaneBytes = kRefCells * sizeof(float);
constexpr std::uint32_t kBackgroundCap = 128;        // sampled frames per role-shot
constexpr std::uint32_t kBackgroundFloor = 9;        // smallest reduction under a memory budget
constexpr int kRefineWindow = 4;                     // candidate donors within this distance of the prior phase
constexpr std::size_t kMaxWindowDonors = 2 * kRefineWindow + 3;
constexpr double kMaxAdvance = 4.0;                  // source frames per Target row
constexpr double kStepPenalty = 0.02;                // lambda of the advance term
constexpr double kKeepPriorRatio = 1.03;             // prior kept when within this factor of the row minimum
constexpr double kConfidenceMargin = 0.02;           // margin that locks an evidenced row
constexpr double kNoSupport = 1e-6;                  // total weight at or below which a candidate has no evidence
constexpr double kTieRelative = 1e-6;
constexpr double kMarginFloor = 1e-6;
constexpr double kAlternativePhase = 0.5;            // margin compares candidates at least this far from the choice
constexpr double kPhaseEpsilon = 1e-9;
constexpr double kQuarterPhases[3] = {0.25, 0.5, 0.75};

// Everything refineTiming reads. Planes are the retained Q planes (nT/nS * kQ bytes): Target and its coverage per Target
// row on the canvas, Source and its coverage per donor in Source layer-native space (D1).
struct RefineInput {
  const Inputs& inputs;                           // shots, native table, sourceVeto
  const AnalysisCanvas& canvas;                   // source[t] placement per Target row (empty = identity)
  const std::vector<std::uint8_t>& targetQ;
  const std::vector<std::uint8_t>& targetCoverage;
  const std::vector<std::uint8_t>& sourceQ;
  const std::vector<std::uint8_t>& sourceCoverage;
  std::uint32_t sourceWidth, sourceHeight;        // Source layer-native size
  const std::vector<bool>& pinned;                // manual matches
  double sourcePerTarget;                         // r = sourceRate / tickRate, in donor-table units
  std::uint64_t budgetBytes;                      // what this phase may allocate
  const CancelFn& cancel;
};

// Optional evidence: a per-Target-row Custom Mask weight plane at Q size (nT * kQ bytes; null = weight 1; a mask-absent
// row carries a constant 255 plane = General weights) and the People cost, whose ROI and terms are built per row.
struct CostProvider {
  const std::vector<std::uint8_t>* mask = nullptr;
  const std::vector<std::uint8_t>* roi = nullptr;
  PeopleCost* people = nullptr;
};

struct RefineCand {
  double phase = 0, fraction = 0;
  std::uint32_t lo = 0, hi = 0;
  bool between = false, prior = false;
};
struct RefineState {
  double total = 0, drift = 0;
  std::uint32_t betweens = 0, back = 0;
};
struct RefineTap {  // one canvas cell mapped into the Source layer-native plane
  std::int32_t x0 = 0, y0 = 0;
  float fx = 0, fy = 0;
  bool inside = false;
};

// 4x4 mean of a Q plane, /255, into 160x90.
void reducePlane(const std::uint8_t* q, float* dst) {
  for (int y = 0; y < kRefH; ++y)
    for (int x = 0; x < kRefW; ++x) {
      int sum = 0;
      for (int j = 0; j < 4; ++j) {
        const std::uint8_t* r = q + static_cast<std::size_t>(4 * y + j) * kProxyWidth + 4 * x;
        sum += r[0] + r[1] + r[2] + r[3];
      }
      dst[y * kRefW + x] = static_cast<float>(sum) / (16.f * 255.f);
    }
}

// Evenly spread distinct indices: k = min(cap, n); k = 1 -> index 0; else round(i (n-1) / (k-1)).
std::vector<std::uint32_t> backgroundIndices(std::uint32_t n, std::uint32_t k) {
  std::vector<std::uint32_t> out;
  if (n == 0 || k == 0) return out;
  if (k == 1) return {0};
  for (std::uint32_t i = 0; i < k; ++i) {
    const auto v = static_cast<std::uint32_t>(std::llround(static_cast<double>(i) * (n - 1) / (k - 1)));
    if (out.empty() || out.back() != v) out.push_back(v);
  }
  return out;
}

bool insideConvex(const ClipPoly& clip, double x, double y) {
  bool positive = false, negative = false;
  double area2 = 0;
  for (std::uint8_t i = 0; i < clip.n; ++i) {
    const std::uint8_t j = static_cast<std::uint8_t>((i + 1) % clip.n);
    area2 += clip.x[i] * clip.y[j] - clip.x[j] * clip.y[i];
  }
  // A zero-area clip (AE's n=3 all-zero sentinel for a fully clipped layer) shows nothing.
  if (!(std::fabs(area2) > 1e-9)) return false;
  for (std::uint8_t i = 0; i < clip.n; ++i) {
    const std::uint8_t j = static_cast<std::uint8_t>((i + 1) % clip.n);
    const double cross = (clip.x[j] - clip.x[i]) * (y - clip.y[i]) - (clip.y[j] - clip.y[i]) * (x - clip.x[i]);
    if (cross > 1e-9) positive = true;
    if (cross < -1e-9) negative = true;
  }
  return !(positive && negative);
}

// Canvas cell centres -> Source layer-native plane coordinates through inverse(placement). A degenerate matrix or a
// clip with fewer than three corners gives no support. Cells outside the clip or the native footprint are not inside.
void buildTaps(const Placement& placement, double canvasW, double canvasH, double sourceW, double sourceH,
               std::vector<RefineTap>& taps) {
  const Affine2& m = placement.m;
  const double det = m.a * m.d - m.b * m.c;
  const bool usable = std::isfinite(det) && std::abs(det) > 1e-12 && !(placement.clip.n != 0 && placement.clip.n < 3);
  const double ia = usable ? m.d / det : 0, ib = usable ? -m.b / det : 0, ic = usable ? -m.c / det : 0,
               id = usable ? m.a / det : 0;
  for (int y = 0; y < kRefH; ++y)
    for (int x = 0; x < kRefW; ++x) {
      RefineTap& t = taps[static_cast<std::size_t>(y) * kRefW + x];
      t = RefineTap{};
      if (!usable) continue;
      const double cx = (x + 0.5) * canvasW / kRefW, cy = (y + 0.5) * canvasH / kRefH;
      if (placement.clip.n != 0 && !insideConvex(placement.clip, cx, cy)) continue;
      const double dx = cx - m.tx, dy = cy - m.ty;
      const double px = ia * dx + ib * dy, py = ic * dx + id * dy;
      if (!(px >= 0 && px < sourceW && py >= 0 && py < sourceH)) continue;
      const double u = px / sourceW * kRefW - 0.5, v = py / sourceH * kRefH - 0.5;
      const double fu = std::floor(u), fv = std::floor(v);
      t.x0 = static_cast<std::int32_t>(fu);
      t.y0 = static_cast<std::int32_t>(fv);
      t.fx = static_cast<float>(u - fu);
      t.fy = static_cast<float>(v - fv);
      t.inside = true;
    }
}

float bilinear(const float* plane, const RefineTap& t) {
  const int x0 = std::clamp<int>(t.x0, 0, kRefW - 1), x1 = std::clamp<int>(t.x0 + 1, 0, kRefW - 1);
  const int y0 = std::clamp<int>(t.y0, 0, kRefH - 1), y1 = std::clamp<int>(t.y0 + 1, 0, kRefH - 1);
  const float top = plane[y0 * kRefW + x0] * (1 - t.fx) + plane[y0 * kRefW + x1] * t.fx;
  const float bottom = plane[y1 * kRefW + x0] * (1 - t.fx) + plane[y1 * kRefW + x1] * t.fx;
  return top * (1 - t.fy) + bottom * t.fy;
}

struct RefineScore {
  double total = 0, drift = 0;
  std::uint32_t betweens = 0;
};
// Strictly better: lower total; totals within the relative tolerance tie to fewer Between rows, then smaller drift.
bool better(const RefineScore& a, const RefineScore& b) {
  const double tolerance = kTieRelative * std::max({std::abs(a.total), std::abs(b.total), kMarginFloor});
  if (a.total < b.total - tolerance) return true;
  if (b.total < a.total - tolerance) return false;
  if (a.betweens != b.betweens) return a.betweens < b.betweens;
  return a.drift < b.drift - kPhaseEpsilon;
}

// Refine the Fast timing of every shot. `rows` holds the prior timing on entry (donor-table indices) and the refined
// timing on return; one RefineReport per shot is appended to `reports`. `locked` is in/out: on entry pins/protected/hold
// rows (never moved); on return it adds every evidenced row with margin >= kConfidenceMargin and every measured-repeat
// row, so spreadRepeats / limitFastStalls only act on unlocked, low-confidence rows. Refuses before allocating when the
// memory a phase needs exceeds `budgetBytes` even at the reduced background count.
// RowChange::margin is stored in the v2 record, whose reader refuses values beyond 1e7: report a finite, bounded margin.
constexpr double kMaxReportMargin = 1e6;

void refineTiming(const RefineInput& in, const CostProvider& costs, bool integerOnly,
                                   std::vector<bool>& locked, std::vector<ResolvedSample>& rows,
                                   std::vector<RefineReport>& reports) {
  const Inputs& inputs = in.inputs;
  const CancelFn& cancel = in.cancel;
  const std::size_t nT = rows.size();
  const std::size_t nS = inputs.coverage.native.size();
  const auto& native = inputs.coverage.native;
  const std::uint64_t needT = checkedMul(nT, kQ), needS = checkedMul(nS, kQ);
  // An empty coverage vector means full coverage (an analysis without a canvas).
  if (in.targetQ.size() < needT || (!in.targetCoverage.empty() && in.targetCoverage.size() < needT) ||
      in.sourceQ.size() < needS || (!in.sourceCoverage.empty() && in.sourceCoverage.size() < needS) ||
      in.pinned.size() != nT || inputs.sourceVeto.size() != nS ||
      (costs.mask && costs.mask->size() < needT) || (costs.roi && costs.roi->size() < needT) ||
      !(in.sourceWidth > 0 && in.sourceHeight > 0))
    broke("the timing refinement inputs are incomplete");
  if (locked.size() != nT) locked.resize(nT, false);
  const double canvasW = in.canvas.width ? in.canvas.width : in.sourceWidth;
  const double canvasH = in.canvas.height ? in.canvas.height : in.sourceHeight;
  const std::uint64_t weightPlanes = (costs.mask ? 1 : 0) + (costs.roi ? 1 : 0);
  const auto fixedAt = [&](std::size_t t) {
    return in.pinned[t] || locked[t] || rows[t].op.kind == SampleOpKind::Hold;
  };

  for (std::size_t shotIndex = 0; shotIndex < inputs.shots.size(); ++shotIndex) {
    checkCancel(cancel);
    const Shot& shot = inputs.shots[shotIndex];
    const std::size_t tBegin = shot.targetBegin, rowsT = shot.targetEnd - shot.targetBegin;
    const std::size_t sBegin = shot.sourceBegin, donors = shot.sourceEnd - shot.sourceBegin;
    if (rowsT == 0 || donors == 0 || shot.targetEnd > nT || shot.sourceEnd > nS) continue;

    // Candidate set of one row: the integer donors within the window, quarter phases between adjacent unvetoed donors
    // (unless integerOnly), and always the prior itself. Fixed rows keep their prior only.
    const auto generate = [&](std::size_t t, auto&& emit) {
      const ResolvedSample& row = rows[t];
      RefineCand base;
      base.lo = base.hi = row.op.a;
      base.phase = row.op.kind == SampleOpKind::Hold ? row.phase : static_cast<double>(row.op.a);
      if (row.op.kind == SampleOpKind::Between) {
        base.between = true;
        base.hi = row.op.b;
        base.fraction = row.op.fraction;
        base.phase = row.op.a + row.op.fraction;
      }
      base.prior = true;
      if (fixedAt(t)) {
        emit(base);
        return;
      }
      bool havePrior = false;
      const auto push = [&](RefineCand c) {
        const bool same = row.op.kind == SampleOpKind::Between
                              ? c.between && c.lo == row.op.a && std::abs(c.fraction - row.op.fraction) < kPhaseEpsilon
                              : !c.between && c.lo == row.op.a;
        c.prior = same;
        havePrior = havePrior || same;
        emit(c);
      };
      const int first = std::max<int>(static_cast<int>(sBegin), static_cast<int>(std::ceil(base.phase - kRefineWindow)));
      const int last = std::min<int>(static_cast<int>(shot.sourceEnd) - 1,
                                     static_cast<int>(std::floor(base.phase + kRefineWindow)));
      for (int j = first; j <= last; ++j) {
        if (inputs.sourceVeto[j]) continue;
        RefineCand c;
        c.lo = c.hi = static_cast<std::uint32_t>(j);
        c.phase = j;
        push(c);
      }
      if (!integerOnly)
        for (int j = first; j <= last; ++j) {
          if (j + 1 >= static_cast<int>(shot.sourceEnd) || inputs.sourceVeto[j] || inputs.sourceVeto[j + 1] ||
              native[j + 1] != native[j] + 1)
            continue;
          for (double f : kQuarterPhases) {
            if (std::abs(j + f - base.phase) > kRefineWindow) continue;
            RefineCand c;
            c.lo = static_cast<std::uint32_t>(j);
            c.hi = c.lo + 1;
            c.fraction = f;
            c.phase = j + f;
            c.between = true;
            push(c);
          }
        }
      if (!havePrior) emit(base);
    };

    // Count first (no allocation), then check every buffer live in this phase before allocating any of them.
    std::uint64_t candidates = 0;
    for (std::size_t t = tBegin; t < shot.targetEnd; ++t) generate(t, [&](const RefineCand&) { ++candidates; });
    const std::uint64_t perCandidate = sizeof(RefineCand) + sizeof(RefineState) + sizeof(double) + 2;
    const std::uint64_t perRow = 3 * sizeof(std::uint32_t) + 4 * sizeof(double) + 8;
    const auto need = [&](std::uint64_t kT, std::uint64_t kS) {
      std::uint64_t total = checkedMul(checkedAdd(rowsT, donors), 2 * kRefPlaneBytes);        // foreground + support
      total = checkedAdd(total, checkedMul(rowsT, checkedMul(weightPlanes, kRefPlaneBytes))); // weight planes
      total = checkedAdd(total, checkedMul(checkedAdd(kT, kS), kRefPlaneBytes));              // background samples
      total = checkedAdd(total, 2 * kRefPlaneBytes);                                          // medians
      total = checkedAdd(total, checkedMul(2 * kMaxWindowDonors + 2, kRefPlaneBytes));        // per-row sampled donors
      total = checkedAdd(total, checkedMul(kRefCells, sizeof(RefineTap)));
      if (costs.people) total = checkedAdd(total, checkedAdd(kRefPlaneBytes, kQ));            // ROI plane and its reduction
      total = checkedAdd(total, checkedMul(candidates, perCandidate));
      return checkedAdd(total, checkedMul(rowsT, perRow));
    };
    std::uint32_t kT = static_cast<std::uint32_t>(std::min<std::uint64_t>(kBackgroundCap, rowsT)),
                  kS = static_cast<std::uint32_t>(std::min<std::uint64_t>(kBackgroundCap, donors));
    const std::uint32_t floorT = static_cast<std::uint32_t>(std::min<std::uint64_t>(kBackgroundFloor, rowsT)),
                        floorS = static_cast<std::uint32_t>(std::min<std::uint64_t>(kBackgroundFloor, donors));
    bool reduced = false;
    if (need(kT, kS) > in.budgetBytes) {
      const std::uint64_t fixedBytes = need(0, 0);
      const char* const message = "Not enough memory for timing refinement. Shorten the range or free memory.";
      if (fixedBytes > in.budgetBytes) refuse(message);
      const std::uint64_t allowed = (in.budgetBytes - fixedBytes) / kRefPlaneBytes;  // background planes
      if (allowed < static_cast<std::uint64_t>(floorT) + floorS) refuse(message);
      const double factor = static_cast<double>(allowed) / (static_cast<double>(kT) + kS);
      kT = std::max<std::uint32_t>(floorT, static_cast<std::uint32_t>(kT * factor));
      kS = std::max<std::uint32_t>(floorS, static_cast<std::uint32_t>(kS * factor));
      while (static_cast<std::uint64_t>(kT) + kS > allowed) {
        if (kT > floorT && (kT >= kS || kS <= floorS)) --kT;
        else if (kS > floorS) --kS;
        else refuse(message);
      }
      reduced = true;
      if (need(kT, kS) > in.budgetBytes) refuse(message);
    }
    checkCancel(cancel);

    // --- allocation (all counted above) ---
    std::vector<std::uint32_t> rowFirst(rowsT + 1, 0);
    std::vector<RefineCand> cands;
    cands.reserve(static_cast<std::size_t>(candidates));
    for (std::size_t r = 0; r < rowsT; ++r) {
      rowFirst[r] = static_cast<std::uint32_t>(cands.size());
      generate(tBegin + r, [&](const RefineCand& c) { cands.push_back(c); });
    }
    rowFirst[rowsT] = static_cast<std::uint32_t>(cands.size());
    std::vector<double> cost(cands.size(), 0.0);
    std::vector<std::uint8_t> evidence(cands.size(), 0), allowedFlag(cands.size(), 0);
    std::vector<RefineState> state(cands.size());
    std::vector<std::uint32_t> pick(rowsT, 0);
    std::vector<double> priorPhase(rowsT), margin(rowsT, 0.0);
    std::vector<std::uint8_t> absent(rowsT, 0), fixedRow(rowsT, 0), repeatRow(rowsT, 0), chosenEvidence(rowsT, 0),
        peopleChosen(rowsT, 0);

    // Planes. Backgrounds first (sampled frames live only while their median is built), then foreground planes.
    std::vector<float> targetFg(rowsT * kRefCells), targetCov(rowsT * kRefCells);
    std::vector<float> sourceFg(donors * kRefCells), sourceCov(donors * kRefCells);
    std::vector<float> weightMask(costs.mask ? rowsT * kRefCells : 0), weightRoi(costs.roi ? rowsT * kRefCells : 0);
    std::vector<float> median(kRefCells);
    const auto buildForeground = [&](const std::uint8_t* q, std::size_t count, std::uint32_t k, float* fg) {
      const std::vector<std::uint32_t> index = backgroundIndices(static_cast<std::uint32_t>(count), k);
      {
        std::vector<float> samples(index.size() * kRefCells), values(index.size());
        for (std::size_t i = 0; i < index.size(); ++i) {
          checkCancel(cancel);
          reducePlane(q + static_cast<std::size_t>(index[i]) * kQ, samples.data() + i * kRefCells);
        }
        for (std::size_t c = 0; c < kRefCells; ++c) {
          for (std::size_t i = 0; i < index.size(); ++i) values[i] = samples[i * kRefCells + c];
          std::nth_element(values.begin(), values.begin() + values.size() / 2, values.end());
          median[c] = values[values.size() / 2];
        }
      }
      for (std::size_t i = 0; i < count; ++i) {
        checkCancel(cancel);
        float* dst = fg + i * kRefCells;
        reducePlane(q + i * kQ, dst);
        for (std::size_t c = 0; c < kRefCells; ++c) dst[c] -= median[c];
      }
    };
    buildForeground(in.targetQ.data() + tBegin * kQ, rowsT, kT, targetFg.data());
    buildForeground(in.sourceQ.data() + sBegin * kQ, donors, kS, sourceFg.data());
    RefineReport report;
    report.shot = static_cast<std::uint32_t>(shotIndex);
    report.kT = kT;
    report.kS = kS;
    report.reducedFromBudget = reduced;
    for (std::size_t r = 0; r < rowsT; ++r) {
      checkCancel(cancel);
      if (in.targetCoverage.empty()) std::fill_n(targetCov.data() + r * kRefCells, kRefCells, 1.f);
      else reducePlane(in.targetCoverage.data() + (tBegin + r) * kQ, targetCov.data() + r * kRefCells);
      if (costs.mask) {
        reducePlane(costs.mask->data() + (tBegin + r) * kQ, weightMask.data() + r * kRefCells);
      }
      if (costs.roi) reducePlane(costs.roi->data() + (tBegin + r) * kQ, weightRoi.data() + r * kRefCells);
    }
    for (std::size_t d = 0; d < donors; ++d) {
      checkCancel(cancel);
      if (in.sourceCoverage.empty()) std::fill_n(sourceCov.data() + d * kRefCells, kRefCells, 1.f);
      else reducePlane(in.sourceCoverage.data() + (sBegin + d) * kQ, sourceCov.data() + d * kRefCells);
    }

    // --- costs, evidence and the forward pass, one row at a time ---
    std::vector<RefineTap> taps(kRefCells);
    std::vector<float> sampledFg(kMaxWindowDonors * kRefCells), sampledCov(kMaxWindowDonors * kRefCells),
        weight(kRefCells), peopleRoi(costs.people ? kRefCells : 0);
    std::vector<std::uint8_t> roiFull(costs.people ? kQ : 0);
    const double advance = in.sourcePerTarget;
    for (std::size_t r = 0; r < rowsT; ++r) {
      checkCancel(cancel);
      const std::size_t t = tBegin + r;
      const std::uint32_t a = rowFirst[r], b = rowFirst[r + 1];
      fixedRow[r] = fixedAt(t) ? 1 : 0;
      const bool hold = rows[t].op.kind == SampleOpKind::Hold;
      priorPhase[r] = cands[a].phase;
      for (std::uint32_t c = a; c < b; ++c)
        if (cands[c].prior) priorPhase[r] = cands[c].phase;
      if (fixedRow[r]) {
        evidence[a] = 1;
        allowedFlag[a] = 1;
      } else {
        std::uint32_t dlo = cands[a].lo, dhi = cands[a].hi;
        for (std::uint32_t c = a; c < b; ++c) {
          dlo = std::min(dlo, cands[c].lo);
          dhi = std::max(dhi, cands[c].hi);
        }
        if (dhi - dlo + 1 > kMaxWindowDonors) broke("the timing candidates span too many Source donors");
        const Placement placement = in.canvas.source.size() > t ? in.canvas.source[t] : identityPlacement();
        buildTaps(placement, canvasW, canvasH, in.sourceWidth, in.sourceHeight, taps);
        const float* tf = targetFg.data() + r * kRefCells;
        // General weight of the row: Target coverage x Custom Mask (mask-absent rows carry a constant plane).
        const auto baseWeight = [&](bool withRoi) {
          for (std::size_t c = 0; c < kRefCells; ++c) {
            float w = targetCov[r * kRefCells + c];
            if (costs.mask) w *= weightMask[r * kRefCells + c];
            if (costs.roi) w *= weightRoi[r * kRefCells + c];
            if (withRoi) w *= peopleRoi[c];
            weight[c] = w;
          }
        };
        for (std::uint32_t d = dlo; d <= dhi; ++d) {
          float* f = sampledFg.data() + static_cast<std::size_t>(d - dlo) * kRefCells;
          float* v = sampledCov.data() + static_cast<std::size_t>(d - dlo) * kRefCells;
          const float* sf = sourceFg.data() + static_cast<std::size_t>(d - sBegin) * kRefCells;
          const float* sc = sourceCov.data() + static_cast<std::size_t>(d - sBegin) * kRefCells;
          for (std::size_t c = 0; c < kRefCells; ++c) {
            const RefineTap& tap = taps[c];
            f[c] = tap.inside ? bilinear(sf, tap) : 0.f;
            v[c] = tap.inside ? bilinear(sc, tap) : 0.f;
          }
        }
        // E of every candidate under the current `weight`: the General cost and its denominator test.
        bool anyEvidence = false;
        const auto computeE = [&]() {
          anyEvidence = false;
          for (std::uint32_t c = a; c < b; ++c) {
            const RefineCand& cand = cands[c];
            const float* f0 = sampledFg.data() + static_cast<std::size_t>(cand.lo - dlo) * kRefCells;
            const float* v0 = sampledCov.data() + static_cast<std::size_t>(cand.lo - dlo) * kRefCells;
            const float* f1 = sampledFg.data() + static_cast<std::size_t>(cand.hi - dlo) * kRefCells;
            const float* v1 = sampledCov.data() + static_cast<std::size_t>(cand.hi - dlo) * kRefCells;
            const float mix = static_cast<float>(cand.fraction);
            double numerator = 0, denominator = 0;
            if (!cand.between) {
              for (std::size_t p = 0; p < kRefCells; ++p) {
                const double w = static_cast<double>(weight[p]) * v0[p];
                numerator += w * std::abs(tf[p] - f0[p]);
                denominator += w;
              }
            } else {
              for (std::size_t p = 0; p < kRefCells; ++p) {
                const double w = static_cast<double>(weight[p]) * v0[p] * v1[p];
                numerator += w * std::abs(tf[p] - ((1 - mix) * f0[p] + mix * f1[p]));
                denominator += w;
              }
            }
            evidence[c] = denominator > kNoSupport ? 1 : 0;
            cost[c] = evidence[c] ? numerator / (2 * denominator) : 0.0;
            anyEvidence = anyEvidence || evidence[c];
          }
        };
        // People: the row-level plan decides whether the ROI weight and the composite cost apply (D7).
        bool peopleRow = false;
        PeopleRowPlan plan;
        if (costs.people) {
          std::vector<PeopleCandidate> list;
          list.reserve(b - a);
          for (std::uint32_t c = a; c < b; ++c)
            list.push_back({cands[c].lo, cands[c].hi, cands[c].fraction, cands[c].between});
          plan = costs.people->planRow(t, list);
          peopleRow = plan.applies;
        }
        if (peopleRow) {
          costs.people->roiQ(t, roiFull.data());
          reducePlane(roiFull.data(), peopleRoi.data());
        }
        baseWeight(peopleRow);
        computeE();
        if (peopleRow) {
          std::vector<double> e(b - a);
          std::vector<std::uint8_t> eEvidence(b - a);
          for (std::uint32_t c = a; c < b; ++c) {
            e[c - a] = cost[c];
            eEvidence[c - a] = evidence[c];
          }
          std::vector<double> composite;
          if (costs.people->finishRow(t, plan, e, eEvidence, composite)) {
            for (std::uint32_t c = a; c < b; ++c) {
              cost[c] = composite[c - a];
              evidence[c] = 1;
            }
            anyEvidence = true;
            peopleChosen[r] = 1;
          } else {
            baseWeight(false);  // every term dropped: General cost, no ROI, for all candidates
            computeE();
          }
        }
        absent[r] = anyEvidence ? 0 : 1;
        if (absent[r]) ++report.absentRows;
        // Supported precedence; a prior within the keep ratio of the row minimum preserves the matched run.
        double minimum = std::numeric_limits<double>::infinity();
        std::uint32_t priorIndex = a;
        for (std::uint32_t c = a; c < b; ++c) {
          if (evidence[c]) minimum = std::min(minimum, cost[c]);
          if (cands[c].prior) priorIndex = c;
        }
        const bool preserve = !absent[r] && evidence[priorIndex] && cost[priorIndex] <= kKeepPriorRatio * minimum + kPhaseEpsilon;
        for (std::uint32_t c = a; c < b; ++c)
          allowedFlag[c] = preserve ? (c == priorIndex) : (absent[r] || evidence[c]);
      }

      for (int pass = 0; pass < 2; ++pass) {
        bool any = false;
        for (std::uint32_t c = a; c < b; ++c) {
          state[c].total = std::numeric_limits<double>::infinity();
          if (!allowedFlag[c]) continue;
          const double own = absent[r] || fixedRow[r] ? 0.0 : cost[c];
          const double drift = std::abs(cands[c].phase - priorPhase[r]);
          if (r == 0) {
            state[c] = {own, drift, cands[c].between ? 1u : 0u, 0};
            any = true;
            continue;
          }
          const bool anyStep = pass == 1 || fixedRow[r] || fixedRow[r - 1];
          const bool noStep = hold || rows[t - 1].op.kind == SampleOpKind::Hold;
          bool have = false;
          RefineScore best;
          std::uint32_t from = 0;
          for (std::uint32_t p = rowFirst[r - 1]; p < a; ++p) {
            if (!std::isfinite(state[p].total)) continue;
            const double delta = cands[c].phase - cands[p].phase;
            const bool admissible = anyStep || (delta >= -kPhaseEpsilon && delta <= kMaxAdvance + kPhaseEpsilon) ||
                                    (cands[c].prior && cands[p].prior);
            if (!admissible) continue;
            const RefineScore s{state[p].total + (noStep ? 0.0 : kStepPenalty * std::abs(delta - advance)),
                                state[p].drift, state[p].betweens};
            if (!have || better(s, best)) {
              have = true;
              best = s;
              from = p;
            }
          }
          if (!have) continue;
          state[c] = {best.total + own, best.drift + drift, best.betweens + (cands[c].between ? 1u : 0u), from};
          any = true;
        }
        if (any) break;
      }
    }

    // --- path: best final state, then back through the predecessors ---
    {
      bool have = false;
      RefineScore best;
      std::uint32_t at = rowFirst[rowsT - 1];
      for (std::uint32_t c = rowFirst[rowsT - 1]; c < rowFirst[rowsT]; ++c) {
        if (!std::isfinite(state[c].total)) continue;
        const RefineScore s{state[c].total, state[c].drift, state[c].betweens};
        if (!have || better(s, best)) {
          have = true;
          best = s;
          at = c;
        }
      }
      if (!have) broke("the timing refinement found no path");
      for (std::size_t r = rowsT; r-- > 0;) {
        pick[r] = at;
        at = state[at].back;
      }
    }

    // --- Direct replaces Between where it costs within the keep ratio and keeps monotonicity ---
    for (std::size_t r = 0; r < rowsT; ++r) {
      checkCancel(cancel);
      if (fixedRow[r] || !cands[pick[r]].between || !evidence[pick[r]]) continue;
      const double lowest = r > 0 ? cands[pick[r - 1]].phase : -std::numeric_limits<double>::infinity();
      const double highest = r + 1 < rowsT ? cands[pick[r + 1]].phase : std::numeric_limits<double>::infinity();
      bool have = false;
      std::uint32_t bestDirect = 0;
      for (std::uint32_t c = rowFirst[r]; c < rowFirst[r + 1]; ++c) {
        if (cands[c].between || !evidence[c] || !allowedFlag[c]) continue;
        if (cands[c].phase < lowest - kPhaseEpsilon || cands[c].phase > highest + kPhaseEpsilon) continue;
        if (cost[c] > kKeepPriorRatio * cost[pick[r]] + kPhaseEpsilon) continue;
        if (!have || cost[c] < cost[bestDirect]) {
          have = true;
          bestDirect = c;
        }
      }
      if (have) pick[r] = bestDirect;
    }

    // --- confidence margins of the chosen path ---
    for (std::size_t r = 0; r < rowsT; ++r) {
      if (fixedRow[r]) continue;
      const std::uint32_t chosen = pick[r];
      chosenEvidence[r] = evidence[chosen];
      if (!evidence[chosen]) continue;  // an absent row is never confident
      double alternative = std::numeric_limits<double>::infinity();
      for (std::uint32_t c = rowFirst[r]; c < rowFirst[r + 1]; ++c)
        if (evidence[c] && std::abs(cands[c].phase - cands[chosen].phase) >= kAlternativePhase)
          alternative = std::min(alternative, cost[c]);
      if (std::isinf(alternative)) {
        margin[r] = std::numeric_limits<double>::infinity();  // nothing to confuse it with
        ++report.confidenceAbsent;
      } else {
        margin[r] = (alternative - cost[chosen]) / std::max(cost[chosen], kMarginFloor);
      }
    }

    // --- low-confidence runs keep the prior when it stays monotonic with the refined rows at both ends ---
    for (std::size_t r = 0; r < rowsT;) {
      if (fixedRow[r] || margin[r] >= kConfidenceMargin) {
        ++r;
        continue;
      }
      std::size_t end = r;
      while (end < rowsT && !fixedRow[end] && margin[end] < kConfidenceMargin) ++end;
      bool keep = true;
      for (std::size_t k = r; k + 1 < end && keep; ++k) keep = priorPhase[k] <= priorPhase[k + 1] + kPhaseEpsilon;
      if (keep && r > 0) keep = priorPhase[r] >= cands[pick[r - 1]].phase - kPhaseEpsilon;
      if (keep && end < rowsT) keep = priorPhase[end - 1] <= cands[pick[end]].phase + kPhaseEpsilon;
      if (keep) {
        for (std::size_t k = r; k < end; ++k)
          for (std::uint32_t c = rowFirst[k]; c < rowFirst[k + 1]; ++c)
            if (cands[c].prior) pick[k] = c;
        report.keptPrior += static_cast<std::uint32_t>(end - r);
      }
      r = end;
    }

    // --- People: the final choice of every People row feeds the report means ---
    if (costs.people)
      for (std::size_t r = 0; r < rowsT; ++r)
        if (peopleChosen[r]) costs.people->chosen(tBegin + r, pick[r] - rowFirst[r]);

    // --- write the chosen timing; unchanged priors keep the row untouched ---
    for (std::size_t r = 0; r < rowsT; ++r) {
      if (fixedRow[r] || cands[pick[r]].prior) continue;
      const RefineCand& c = cands[pick[r]];
      ResolvedSample& row = rows[tBegin + r];
      row.phase = c.phase;
      row.op = c.between ? SampleOp{SampleOpKind::Between, c.lo, c.hi, c.fraction} : SampleOp{SampleOpKind::Direct, c.lo};
      row.reason = c.between ? SampleReason::Refined : SampleReason::Strict;
      row.protect = Protect::None;
    }

    // --- measured slowdown: identical Target rows copy the previous timing and stay held; zero advance alone is spread into Between rows ---
    const auto copyable = [&](std::size_t r) {
      if (fixedRow[r] || r == 0 || rows[tBegin + r - 1].op.kind == SampleOpKind::Hold) return false;
      const std::uint8_t* q = in.targetQ.data() + (tBegin + r) * kQ;
      if (std::memcmp(q, q - kQ, kQ) != 0) return false;
      return r + 1 >= rowsT || rows[tBegin + r + 1].phase >= rows[tBegin + r - 1].phase - kPhaseEpsilon;
    };
    for (std::size_t r = 1; r < rowsT; ++r) {
      checkCancel(cancel);
      if (!copyable(r)) continue;
      const ResolvedSample& previous = rows[tBegin + r - 1];
      ResolvedSample& row = rows[tBegin + r];
      row.phase = previous.phase;
      row.op = previous.op;
      row.reason = SampleReason::MeasuredRepeat;
      repeatRow[r] = 1;
    }
    for (std::size_t r = 0; r < rowsT;) {
      if (!repeatRow[r]) {
        ++r;
        continue;
      }
      std::size_t end = r;
      while (end < rowsT && repeatRow[end]) ++end;
      report.measuredRepeats += static_cast<std::uint32_t>(end - r);
      const std::size_t from = r > 0 ? r - 1 : r, to = std::min(end, rowsT - 1);
      for (std::size_t k = from; k <= to; ++k)
        if (!fixedRow[k]) rows[tBegin + k].protect = Protect::MeasuredRepeat;
      r = end;
    }

    // --- gaps on the final path (a report label only), changed rows, locks ---
    for (std::size_t r = 1; r < rowsT; ++r) {
      const ResolvedSample& previous = rows[tBegin + r - 1];
      ResolvedSample& row = rows[tBegin + r];
      if (previous.op.kind == SampleOpKind::Hold || row.op.kind == SampleOpKind::Hold) continue;
      const double skipped = std::ceil(row.phase) - 1 - std::floor(previous.phase);
      if (skipped < 1) continue;
      ++report.gapsAccepted;
      if (!fixedRow[r] && row.reason != SampleReason::MeasuredRepeat) row.reason = SampleReason::GapScored;
    }
    for (std::size_t r = 0; r < rowsT; ++r) {
      const ResolvedSample& row = rows[tBegin + r];
      if (!fixedRow[r] && std::abs(row.phase - priorPhase[r]) > kPhaseEpsilon)
        report.changes.push_back({static_cast<std::uint32_t>(tBegin + r), priorPhase[r], row.phase,
                                  std::isfinite(margin[r]) ? std::min(margin[r], kMaxReportMargin) : kMaxReportMargin});
      if (fixedRow[r]) continue;
      // A zero-advance duplicate (Target frames differ) is not held: leave it unlocked so spreadRepeats turns it
      // into a Between row. Only a byte-identical Target repeat (protected above) stays held.
      // The whole flat run is unlocked (first row included) so spreadRepeats keeps one exact anchor and spreads the rest.
      const bool samePrev = r > 0 && rows[tBegin + r - 1].op.kind != SampleOpKind::Hold &&
                            std::abs(row.phase - rows[tBegin + r - 1].phase) < kPhaseEpsilon;
      const bool sameNext = r + 1 < rowsT && rows[tBegin + r + 1].op.kind != SampleOpKind::Hold &&
                            std::abs(rows[tBegin + r + 1].phase - row.phase) < kPhaseEpsilon;
      const bool zeroAdvance = row.protect != Protect::MeasuredRepeat && (samePrev || sameNext);
      if (row.protect == Protect::MeasuredRepeat || (chosenEvidence[r] && margin[r] >= kConfidenceMargin && !zeroAdvance))
        locked[tBegin + r] = true;
    }
    if (costs.people) {
      const std::uint32_t margins = report.confidenceAbsent;  // fillReport sets the People total; keep both counts
      costs.people->fillReport(shotIndex, report);
      report.confidenceAbsent += margins;
    }
    report.reportRow[0] = static_cast<std::uint32_t>(tBegin);
    report.reportRow[1] = static_cast<std::uint32_t>(tBegin + rowsT / 2);
    report.reportRow[2] = static_cast<std::uint32_t>(tBegin + rowsT - 1);
    reports.push_back(std::move(report));
  }
}

// Canvas helpers for solveFast (plan R4 C2, C7; corrections D1, D6). A row without a placement, or whose placement is an
// identity on a picture of the canvas format, keeps the legacy reads exactly; every other row goes through project /
// maskPlaneCanvas on the visible canvas. Canvas pictures and planes stay in this analysis and never reach staging.
Placement placementAt(const std::vector<Placement>& placements, std::size_t row) {
  return row < placements.size() ? placements[row] : identityPlacement();
}

// Identity placement on a picture whose data window is the whole format and that carries no alpha: coverage is a
// constant 255. A cropped data window or an alpha picture goes through the real projection / coverage path.
bool identityRow(const Picture& p, const Placement& placement, std::uint32_t width, std::uint32_t height) {
  return isIdentityPlacement(placement) && placement.m.tx == 0.0 && placement.m.ty == 0.0 && p.formatWidth == width &&
         p.formatHeight == height && p.isFormatGrid() && p.alpha == Alpha::None;
}

// A23 proof helpers. Boxes are canvas px (x1/y1 exclusive) of cov (x weight) >= 0.5 at full resolution; fingerprints are
// 16x9 block means (40x40 Q cells) of the Target canvas plane and of the chosen donor sampled at the output placement.
SupportBox boxOf(const float* cov, const float* weight, std::uint32_t w, std::uint32_t h) {
  std::int64_t x0 = w, y0 = h, x1 = -1, y1 = -1;
  for (std::uint32_t y = 0; y < h; ++y)
    for (std::uint32_t x = 0; x < w; ++x) {
      const std::size_t k = static_cast<std::size_t>(y) * w + x;
      float v = cov ? cov[k] : 1.0f;
      if (weight) v *= weight[k];
      if (!(v >= 0.5f)) continue;
      x0 = std::min<std::int64_t>(x0, x);
      x1 = std::max<std::int64_t>(x1, x);
      y0 = std::min<std::int64_t>(y0, y);
      y1 = y;
    }
  if (x1 < 0) return SupportBox{};
  return SupportBox{static_cast<std::int32_t>(x0), static_cast<std::int32_t>(y0), static_cast<std::int32_t>(x1 + 1),
                    static_cast<std::int32_t>(y1 + 1)};
}

// Native coverage of a full-grid picture under the identity placement, without the RGBA projection. Equal to project():
// per pixel the coverage is 1 for Alpha::None, else clamp(alpha, 0, 1) (non-finite = 0); an identity placement samples
// pixel centres exactly. Returns false (caller projects) when the picture is not a well-formed full-grid picture.
bool identityNativeCoverage(const Picture& p, SupportBox& box, std::vector<std::uint8_t>& q) {
  if (!p.isFormatGrid() || p.width == 0 || p.height == 0) return false;
  const std::size_t pixels = static_cast<std::size_t>(p.width) * p.height;
  if (p.rgba.size() != pixels * 4) return false;
  bool opaque = true;
  if (p.alpha != Alpha::None) {
    for (std::size_t i = 0; i < pixels; ++i)
      if (!(p.rgba[i * 4 + 3] >= 1.0f)) {  // also false for NaN
        opaque = false;
        break;
      }
  }
  if (opaque) {
    box = SupportBox{0, 0, static_cast<std::int32_t>(p.width), static_cast<std::int32_t>(p.height)};
    q.assign(kQ, static_cast<std::uint8_t>(255));
    return true;
  }
  CanvasPicture cov;
  cov.width = p.width;
  cov.height = p.height;
  cov.cov.resize(pixels);
  for (std::size_t i = 0; i < pixels; ++i) {
    const float a = p.rgba[i * 4 + 3];
    cov.cov[i] = std::isfinite(a) ? std::clamp(a, 0.0f, 1.0f) : 0.0f;
  }
  box = boxOf(cov.cov.data(), nullptr, p.width, p.height);
  q = coverageQ(cov);
  return true;
}

SupportBox intersectBox(const SupportBox& a, const SupportBox& b) {
  SupportBox r{std::max(a.x0, b.x0), std::max(a.y0, b.y0), std::min(a.x1, b.x1), std::min(a.y1, b.y1)};
  return r.x1 > r.x0 && r.y1 > r.y0 ? r : SupportBox{};
}

// A native-space box mapped through `placement` to canvas px, clipped to the canvas and the placement's clip.
SupportBox mapBox(const SupportBox& native, const Placement& placement, std::uint32_t canvasW, std::uint32_t canvasH) {
  if (native.x1 <= native.x0 || native.y1 <= native.y0) return SupportBox{};
  const Affine2& m = placement.m;
  double lx = 1e300, ly = 1e300, hx = -1e300, hy = -1e300;
  for (const auto& c : {std::pair<int, int>{native.x0, native.y0}, {native.x1, native.y0}, {native.x0, native.y1}, {native.x1, native.y1}}) {
    const double X = m.a * c.first + m.b * c.second + m.tx, Y = m.c * c.first + m.d * c.second + m.ty;
    lx = std::min(lx, X);
    hx = std::max(hx, X);
    ly = std::min(ly, Y);
    hy = std::max(hy, Y);
  }
  if (!(std::isfinite(lx) && std::isfinite(ly) && std::isfinite(hx) && std::isfinite(hy))) return SupportBox{};
  const auto clampI = [](double v) { return static_cast<std::int32_t>(std::max(-1e9, std::min(1e9, v))); };
  SupportBox box{clampI(std::floor(lx)), clampI(std::floor(ly)), clampI(std::ceil(hx)), clampI(std::ceil(hy))};
  box = intersectBox(box, SupportBox{0, 0, static_cast<std::int32_t>(canvasW), static_cast<std::int32_t>(canvasH)});
  if (placement.clip.n != 0) {
    double cx0 = 1e300, cy0 = 1e300, cx1 = -1e300, cy1 = -1e300;
    for (std::uint8_t i = 0; i < placement.clip.n; ++i) {
      cx0 = std::min(cx0, placement.clip.x[i]);
      cx1 = std::max(cx1, placement.clip.x[i]);
      cy0 = std::min(cy0, placement.clip.y[i]);
      cy1 = std::max(cy1, placement.clip.y[i]);
    }
    if (!(std::isfinite(cx0) && std::isfinite(cy0) && std::isfinite(cx1) && std::isfinite(cy1))) return SupportBox{};
    box = intersectBox(box, SupportBox{clampI(std::floor(cx0)), clampI(std::floor(cy0)), clampI(std::ceil(cx1)), clampI(std::ceil(cy1))});
  }
  return box;
}

constexpr int kFpCellW = kProxyWidth / 16, kFpCellH = kProxyHeight / 9;

void targetFingerprint(const std::uint8_t* q, std::array<std::uint8_t, kFingerprintCells>& out) {
  for (int by = 0; by < 9; ++by)
    for (int bx = 0; bx < 16; ++bx) {
      std::uint32_t sum = 0;
      for (int y = 0; y < kFpCellH; ++y)
        for (int x = 0; x < kFpCellW; ++x) sum += q[static_cast<std::size_t>(by * kFpCellH + y) * kProxyWidth + bx * kFpCellW + x];
      out[static_cast<std::size_t>(by) * 16 + bx] = static_cast<std::uint8_t>(sum / (kFpCellW * kFpCellH));
    }
}

// The donor's native Q plane sampled at the canvas through inverse(placement); unsupported cells count as 0.
void donorFingerprint(const std::uint8_t* q, const std::uint8_t* cov, const Placement& placement, double canvasW, double canvasH,
                      double sourceW, double sourceH, std::array<std::uint8_t, kFingerprintCells>& out) {
  const Affine2& m = placement.m;
  const double det = m.a * m.d - m.b * m.c;
  out.fill(0);
  if (!(std::isfinite(det) && std::abs(det) > 1e-12) || (placement.clip.n != 0 && placement.clip.n < 3)) return;
  const double ia = m.d / det, ib = -m.b / det, ic = -m.c / det, id = m.a / det;
  for (int by = 0; by < 9; ++by)
    for (int bx = 0; bx < 16; ++bx) {
      std::uint32_t sum = 0;
      for (int y = 0; y < kFpCellH; ++y)
        for (int x = 0; x < kFpCellW; ++x) {
          const int qx = bx * kFpCellW + x, qy = by * kFpCellH + y;
          const double cx = (qx + 0.5) * canvasW / kProxyWidth, cy = (qy + 0.5) * canvasH / kProxyHeight;
          if (placement.clip.n != 0 && !insideConvex(placement.clip, cx, cy)) continue;
          const double dx = cx - m.tx, dy = cy - m.ty;
          const double px = ia * dx + ib * dy, py = ic * dx + id * dy;
          if (!(px >= 0 && px < sourceW && py >= 0 && py < sourceH)) continue;
          const int sx = std::min(kProxyWidth - 1, static_cast<int>(px / sourceW * kProxyWidth));
          const int sy = std::min(kProxyHeight - 1, static_cast<int>(py / sourceH * kProxyHeight));
          const std::size_t k = static_cast<std::size_t>(sy) * kProxyWidth + sx;
          if (cov && cov[k] < 128) continue;
          sum += q[k];
        }
      out[static_cast<std::size_t>(by) * 16 + bx] = static_cast<std::uint8_t>(sum / (kFpCellW * kFpCellH));
    }
}

// The donor nearest the row's legacy linear timing: row t at 100 % stretch from the first Source frame, scaled by the
// Source/Target analysis rates. Returns an index into `donors` (ascending absolute Source frames).
std::size_t nominalDonor(std::size_t row, const Timeline& target, const Timeline& source,
                         const std::vector<std::int64_t>& donors) {
  double ratio = 1.0;
  if (source.fps.num > 0 && source.fps.den > 0 && target.fps.num > 0 && target.fps.den > 0)
    ratio = (static_cast<double>(source.fps.num) / static_cast<double>(source.fps.den)) /
            (static_cast<double>(target.fps.num) / static_cast<double>(target.fps.den));
  const double wanted = static_cast<double>(source.start) + std::round(static_cast<double>(row) * ratio);
  auto it = std::lower_bound(donors.begin(), donors.end(), wanted,
                             [](std::int64_t a, double b) { return static_cast<double>(a) < b; });
  if (it == donors.end()) return donors.size() - 1;
  if (it != donors.begin() && wanted - static_cast<double>(*(it - 1)) <= static_cast<double>(*it) - wanted) --it;
  return static_cast<std::size_t>(it - donors.begin());
}

// The canvas picture as a premultiplied Picture on the format grid for the pose detector: the alpha channel carries the
// coverage plane, so unsupported canvas pixels stay black and covered ones keep their straight colour.
Picture canvasPicture(CanvasPicture&& canvas) {
  Picture out;
  out.width = out.formatWidth = canvas.width;
  out.height = out.formatHeight = canvas.height;
  out.alpha = Alpha::Premultiplied;
  out.rgba = std::move(canvas.rgba);
  for (std::size_t i = 0; i < canvas.cov.size(); ++i) out.rgba[i * 4 + 3] = canvas.cov[i];
  return out;
}

bool exactIdentity(const std::vector<Placement>& placements) {
  for (const Placement& p : placements)
    if (!isIdentityPlacement(p) || p.m.tx != 0.0 || p.m.ty != 0.0) return false;
  return true;
}

// The canvas carries one placement per Target row and one nominal placement per donor, so it can be stored in a v2 record.
bool canvasFits(const AnalysisCanvas& c, std::size_t rows, std::size_t donors) {
  return c.width >= 1 && c.height >= 1 && c.target.size() == rows && c.source.size() == rows &&
         (c.mask.empty() || c.mask.size() == rows) && c.sourceNominal.size() == donors;
}

// The solved donor of a recipe as a donor-table index (a blend reports its dominant donor).
std::uint32_t recipeDonor(const Recipe& r) { return r.method == 2 && r.weight < 0.5 ? r.donorIndex[1] : r.donorIndex[0]; }

double rateValue(const Rate& r) { return r.num > 0 && r.den > 0 ? static_cast<double>(r.num) / static_cast<double>(r.den) : 0.0; }

// Donor table, veto and shots of a Fast result as the refinement inputs. Fractional sampling needs the real native table;
// otherwise a missing or different table falls back to identity ordinals (adjacency is only used by fractional phases).
Inputs fastInputs(const Timeline& source, const std::vector<std::int64_t>& donors, std::vector<std::uint8_t> veto,
                  std::size_t targetCount, std::vector<Shot> shots, bool needNative) {
  Inputs in;
  bool ok = false;
  try {
    DonorTable table = performanceTable(source);
    ok = table.frames == donors;
    if (ok) in.coverage = std::move(table);
  } catch (const Error&) {
    if (needNative) throw;
  }
  if (!ok) {
    if (needNative) refuse("RIFE requires matching native Source coverage");
    in.coverage.frames = donors;
    in.coverage.native.resize(donors.size());
    for (std::size_t i = 0; i < donors.size(); ++i) in.coverage.native[i] = static_cast<std::int64_t>(i);
    in.coverage.rate = source.fps;
  }
  in.targetCount = targetCount;
  in.sourceVeto = std::move(veto);
  in.shots = std::move(shots);
  return in;
}

// Native ordinal per Target row (a repeated or held row shares its predecessor's) and the native rates, for People.
void targetNative(const Timeline& target, std::vector<std::int64_t>& native, double& rate) {
  const std::vector<std::optional<std::int64_t>> rows = targetRows(target);
  native.assign(rows.size(), 0);
  std::int64_t last = 0;
  for (std::size_t i = 0; i < rows.size(); ++i) {
    if (rows[i]) last = *rows[i];
    native[i] = last;
  }
  rate = rateValue(target.fps);
  for (const RowSample& r : target.rows)
    if (r.kind == SampleKind::Native && rateValue(r.rate) > 0) {
      rate = rateValue(r.rate);
      break;
    }
  if (!(rate > 0)) rate = 1.0;
}

void solveFast(const Request& request, Hooks& hooks, Analysis& out, const std::function<void(Stage, float)>& progress,
               Checkpoints& cp) {
  const Timeline &target = request.target, &source = request.source;
  const AnalysisCanvas& canvas = request.canvas;
  const bool mask = request.settings.matchMask;
  // Read the mask only in Custom Mask. Explicit settings state the mode; legacy settings derive it from the mask input.
  const bool legacy = canvas.target.empty() && canvas.source.empty() && canvas.mask.empty();
  const AnalysisMode mode =
      request.settings.analysisExplicit ? request.settings.analysis : deriveAnalysis(request.settings, mask);
  const bool customMask = mode == AnalysisMode::CustomMask;
  const bool people = mode == AnalysisMode::People;
  const bool canvasActive = !legacy;
  const bool coverageActive = canvasActive || people;
  const bool guidanceActive = customMask || canvasActive || people;
  const std::uint32_t cw = legacy ? target.formatWidth : canvas.width;
  const std::uint32_t ch = legacy ? target.formatHeight : canvas.height;
  const std::vector<std::int64_t> donors = legacyDonors(source).frames;
  const std::size_t nT = target.rows.size(), nS = donors.size();
  if (nT == 0) refuse("the Target range has no active rows");
  if (customMask && !mask)
    refuse(canvas.origin == kCanvasOriginAe ? "Custom Mask: choose a mask layer." : "Custom Mask: connect a mask.");
  const CancelFn cancel = cp.cancel();
  cp.tick();
  cp.rethrow();  // surface a retained checkpoint failure before more work.

  FastPolicyRequest policy;
  policy.expectedLibraryDir = request.expectedOpenCvDir;
  FastPolicyIdentity identity;
  std::string error;
  if (!initializeFastPolicy(policy, identity, error)) broke("OpenCV binding refused: " + error);

  // Planes: Source and Target Q; guidance (V0, People ROI and Custom Mask rows for the initial solve); the pure Custom
  // Mask weights refineTiming reads; and the coverage planes (Target per row on the canvas, Source native per donor for
  // refineTiming, Source at its nominal tick for V0).
  auto planeCount = checkedAdd(nS, nT);
  if (guidanceActive) planeCount = checkedAdd(planeCount, nT);
  if (customMask) planeCount = checkedAdd(planeCount, nT);
  if (coverageActive) planeCount = checkedAdd(planeCount, checkedAdd(nT, nS));
  if (canvasActive) planeCount = checkedAdd(planeCount, nS);
  const auto planeBytes = checkedMul(planeCount, kQ);
  if (planeBytes >= request.fastBudgetBytes) refuse("Not enough memory for the analysis planes. Shorten the range or free memory.");
  // Reading takes the first 0.4 of the progress, 0.5 with People (the worker's detections included).
  const float readScale = people ? 0.5f : 0.4f;
  const float total = static_cast<float>(nT + nS);
  std::size_t done = 0;
  std::vector<std::uint8_t> sourceQ(nS * kQ), targetQ(nT * kQ), targetMask(guidanceActive ? nT * kQ : 0);
  std::vector<std::uint8_t> maskPlanes(customMask ? nT * kQ : 0);  // pure Custom Mask weight; mask-absent rows are 255
  std::vector<std::uint8_t> targetCoverage(coverageActive ? nT * kQ : 0), sourceCoverage(coverageActive ? nS * kQ : 0),
      nominalCoverage(canvasActive ? nS * kQ : 0);
  std::vector<SupportBox> targetBox(canvasActive ? nT : 0), maskBox(canvasActive && customMask ? nT : 0),
      donorBox(canvasActive ? nS : 0);  // A23 proof boxes at full resolution (canvas px / Source native px)
  std::vector<double> maskWeight(nT, 0.0);       // mu(t) of Custom Mask rows (C7)
  std::vector<std::uint8_t> maskAbsent(nT, 0);   // per-row mask-absent flags (C7, D6)
  std::vector<std::string> maskSha(customMask ? nT : 0);  // digest of each present row's post-channel proxy plane
  FastRoleInput ti, si;

  // People: one pose session reads the canvas Target rows and every native Source donor while the planes are read.
  std::unique_ptr<PoseDetections> detections;
  std::unique_ptr<PoseSession> session;
  std::uint64_t poseSeq = 0;
  if (people) {
    detections = std::make_unique<PoseDetections>(nT, nS, request.fastBudgetBytes - planeBytes);
    session = openPoseSession(request.pose, cancel);
  }
  const auto detect = [&](Role role, std::size_t index, std::int64_t frame, const Picture& picture) {
    detectPeople(*session, role, std::vector<std::size_t>{index},
                 [&](std::size_t, std::vector<std::uint8_t>& rgb) {
                   toRgb8(picture, rgb, nullptr);
                   return PoseFrame{frame, picture.formatWidth, picture.formatHeight};
                 },
                 *detections, cancel, nullptr, 0.f, 0.f, poseSeq);
  };

  try {
    for (std::size_t i = 0; i < nS; ++i) {
      checkCancel(cancel);
      const Picture p = readFrame(*hooks.reader, Role::Source, donors[i]);
      sameFormat(p, source, "Source");
      record(hooks, Role::Source, donors[i], p);
      // D1: Source Q is always the native analysis, read once per donor.
      const std::vector<std::uint8_t> q = analysisQ(p, "Source frame " + std::to_string(donors[i]));
      std::copy(q.begin(), q.end(), sourceQ.begin() + static_cast<std::ptrdiff_t>(i * kQ));
      if (canvasActive) {
        std::vector<std::uint8_t> nativeCoverage;
        bool haveNative = false;
        if (identityRow(p, identityPlacement(), p.formatWidth, p.formatHeight)) {
          nativeCoverage.assign(kQ, static_cast<std::uint8_t>(255));
          donorBox[i] = SupportBox{0, 0, static_cast<std::int32_t>(p.formatWidth), static_cast<std::int32_t>(p.formatHeight)};
          haveNative = true;
        } else if (identityNativeCoverage(p, donorBox[i], nativeCoverage)) {
          haveNative = true;
        } else {
          const CanvasPicture native = project(p, identityPlacement(), p.formatWidth, p.formatHeight, cancel);
          donorBox[i] = boxOf(native.cov.data(), nullptr, native.width, native.height);
          nativeCoverage = coverageQ(native);
          haveNative = true;
        }
        std::copy(nativeCoverage.begin(), nativeCoverage.end(), sourceCoverage.begin() + static_cast<std::ptrdiff_t>(i * kQ));
        const Placement nominal = placementAt(canvas.sourceNominal, i);
        // The nominal placement equal to the native identity grid gives the very same coverage plane: reuse it.
        const bool nominalIsNative = haveNative && isIdentityPlacement(nominal) && nominal.m.tx == 0.0 && nominal.m.ty == 0.0 &&
                                     cw == p.formatWidth && ch == p.formatHeight;
        const std::vector<std::uint8_t> nominalCov =
            identityRow(p, nominal, cw, ch) ? std::vector<std::uint8_t>(kQ, 255)
            : nominalIsNative               ? nativeCoverage
                                            : coverageQ(project(p, nominal, cw, ch, cancel));
        std::copy(nominalCov.begin(), nominalCov.end(), nominalCoverage.begin() + static_cast<std::ptrdiff_t>(i * kQ));
      } else if (coverageActive) {
        std::fill_n(sourceCoverage.begin() + static_cast<std::ptrdiff_t>(i * kQ), kQ, static_cast<std::uint8_t>(255));
      }
      if (people) detect(Role::Source, i, donors[i], p);  // the unclipped native donor (D1)
      si.frames.push_back(makeMeta("source", static_cast<std::int64_t>(i), static_cast<std::int64_t>(nS), source.formatWidth,
                                   source.formatHeight));
      progress(Stage::Reading, readScale * static_cast<float>(++done) / total);
    }
    for (std::size_t i = 0; i < nT; ++i) {
      checkCancel(cancel);
      const std::int64_t frame = target.start + static_cast<std::int64_t>(i);
      const Picture p = readFrame(*hooks.reader, Role::Target, frame);
      sameFormat(p, target, "Target");
      record(hooks, Role::Target, frame, p);
      const std::string label = "Target frame " + std::to_string(frame);
      const Placement placement = placementAt(canvas.target, i);
      std::uint8_t* coverageRow = coverageActive ? targetCoverage.data() + i * kQ : nullptr;
      Picture projected;  // the canvas picture the pose detector looks at, when it differs from the native one
      std::vector<float> fullCoverage;  // this row's full-resolution coverage for the Custom Mask box; empty = full
      if (!canvasActive || identityRow(p, placement, cw, ch)) {
        const std::vector<std::uint8_t> q = analysisQ(p, label);
        std::copy(q.begin(), q.end(), targetQ.begin() + static_cast<std::ptrdiff_t>(i * kQ));
        if (coverageRow) std::fill(coverageRow, coverageRow + kQ, static_cast<std::uint8_t>(255));
        if (canvasActive) targetBox[i] = SupportBox{0, 0, static_cast<std::int32_t>(cw), static_cast<std::int32_t>(ch)};
      } else {
        CanvasPicture picture = project(p, placement, cw, ch, cancel);
        targetBox[i] = boxOf(picture.cov.data(), nullptr, picture.width, picture.height);
        if (customMask) fullCoverage = picture.cov;
        const std::vector<std::uint8_t> q = canvasQ(picture, label);
        std::copy(q.begin(), q.end(), targetQ.begin() + static_cast<std::ptrdiff_t>(i * kQ));
        const std::vector<std::uint8_t> cov = coverageQ(picture);
        std::copy(cov.begin(), cov.end(), coverageRow);
        if (people) projected = canvasPicture(std::move(picture));
      }
      if (people) detect(Role::Target, i, frame, projected.rgba.empty() ? p : projected);
      ti.frames.push_back(makeMeta("target", static_cast<std::int64_t>(i), static_cast<std::int64_t>(nT), target.formatWidth,
                                   target.formatHeight));
      if (customMask) {
        const Picture m = readFrame(*hooks.reader, Role::Mask, frame);
        if (legacy && (m.formatWidth != target.formatWidth || m.formatHeight != target.formatHeight))
          refuse("The Match mask must have the Target's size and frames");
        record(hooks, Role::Mask, frame, m);
        std::uint8_t* maskRow = targetMask.data() + i * kQ;
        // A derived (legacy) Custom Mask without alpha stays unguided (D3): this row is mask-absent, never refused.
        const bool unguided = !request.settings.analysisExplicit && request.settings.maskChannel == MaskChannel::Alpha &&
                              !m.scalarMask && m.alpha == Alpha::None;
        if (unguided) {
          std::fill(maskRow, maskRow + kQ, static_cast<std::uint8_t>(0));
          maskAbsent[i] = 1;
        } else {
          const std::vector<float> plane =
              maskPlaneCanvas(m, request.settings.maskChannel, placementAt(canvas.mask, i), cw, ch, cancel);
          bool nonFinite = false;
          buildMaskPlane8(plane.data(), static_cast<int>(cw), static_cast<int>(ch), false, maskRow, nonFinite);
          // mu(t) = sum(mask * covT) / sum(covT) on the proxy grid. No support (sum = 0) is not mask absence (C7).
          double num = 0, den = 0;
          for (std::size_t k = 0; k < kQ; ++k) {
            const double c = coverageRow ? coverageRow[k] : 255.0;
            num += static_cast<double>(maskRow[k]) * c;
            den += c;
          }
          if (canvasActive) maskBox[i] = boxOf(fullCoverage.empty() ? nullptr : fullCoverage.data(), plane.data(), cw, ch);
          maskWeight[i] = den > 0 ? num / (255.0 * den) : 0.0;
          maskAbsent[i] = (den > 0 && maskWeight[i] < 1.0 / 1000.0) ? 1 : 0;
        }
        std::uint8_t* weightRow = maskPlanes.data() + i * kQ;
        if (maskAbsent[i]) {
          std::fill(weightRow, weightRow + kQ, static_cast<std::uint8_t>(255));  // General weights (V only)
        } else {
          std::copy(maskRow, maskRow + kQ, weightRow);
          maskSha[i] = sha256Hex(maskRow, kQ);
        }
      }
      progress(Stage::Reading, readScale * static_cast<float>(++done) / total);
    }
  } catch (const WorkerExitUnconfirmed&) {
    throw;
  } catch (...) {
    if (session) session->stop();  // never leave the worker running
    throw;
  }
  if (session) session->finish();

  // People ROI for the initial FastSolve: a preliminary whole-range People view (the shots do not exist yet). Only the kept
  // Target boxes of each row are used, which never depend on the shot partition.
  std::vector<std::int64_t> targetNativeOrdinals;
  double targetNativeRate = 1.0, sourceNativeRate = 1.0;
  Inputs preInputs;
  std::unique_ptr<PeopleCost> roiCost;
  if (people) {
    targetNative(target, targetNativeOrdinals, targetNativeRate);
    Shot whole;
    whole.targetEnd = static_cast<std::uint32_t>(nT);
    whole.sourceEnd = static_cast<std::uint32_t>(nS);
    preInputs = fastInputs(source, donors, std::vector<std::uint8_t>(nS, 0), nT, {whole}, false);
    sourceNativeRate = rateValue(preInputs.coverage.rate);
    if (!(sourceNativeRate > 0)) sourceNativeRate = 1.0;
    const PeopleInput roiInput{preInputs, canvas, targetQ, targetCoverage, sourceQ, sourceCoverage,
                               source.formatWidth, source.formatHeight, targetNativeOrdinals, targetNativeRate,
                               sourceNativeRate};
    roiCost = std::make_unique<PeopleCost>(roiInput, *detections, cancel);
  }

  // V0 (C2, initial FastSolve only): covT(t) x covS(nominal(t)); a row with a partial V0 is multiplied by its Custom Mask
  // plane unless it is mask-absent (D6), and a People row by its ROI plane. Mask-absent rows get V0 alone, and constant 255
  // when V0 is full. Rows without people keep the General guidance.
  bool needGuidance = customMask;
  if (guidanceActive) {
    std::vector<float> coverageTarget(kQ), coverageNominal(kQ);
    std::vector<std::uint8_t> v0, roiRow(roiCost ? kQ : 0);
    const auto combine = [](std::uint8_t a, std::uint8_t b) {
      return static_cast<std::uint8_t>((static_cast<int>(a) * static_cast<int>(b) + 127) / 255);
    };
    for (std::size_t i = 0; i < nT; ++i) {
      checkCancel(cancel);
      std::uint8_t* row = targetMask.data() + i * kQ;
      bool partial = false;
      if (canvasActive) {
        const std::size_t d = nominalDonor(i, target, source, donors);
        for (std::size_t k = 0; k < kQ; ++k) {
          coverageTarget[k] = static_cast<float>(targetCoverage[i * kQ + k]) / 255.0f;
          coverageNominal[k] = static_cast<float>(nominalCoverage[d * kQ + k]) / 255.0f;
        }
        partial = initialSupportPlane(coverageTarget.data(), coverageNominal.data(), kQ, v0);
      }
      bool hasRoi = false;
      if (roiCost) {
        roiCost->roiQ(i, roiRow.data());
        hasRoi = std::any_of(roiRow.begin(), roiRow.end(), [](std::uint8_t v) { return v != 0; });
      }
      const bool useMask = customMask && maskAbsent[i] == 0;
      if (partial || hasRoi) {
        needGuidance = true;
        for (std::size_t k = 0; k < kQ; ++k) {
          std::uint8_t v = partial ? v0[k] : static_cast<std::uint8_t>(255);
          if (useMask) v = combine(v, row[k]);
          if (hasRoi) v = combine(v, roiRow[k]);
          row[k] = v;
        }
      } else if (!useMask) {
        std::fill(row, row + kQ, static_cast<std::uint8_t>(255));
      }
    }
  }
  roiCost.reset();
  preInputs = Inputs();
  // No guidance: targetMask stays absent, exactly as the legacy unmasked solve.
  if (!needGuidance) targetMask.clear();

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
  options.targetMask = needGuidance ? targetMask.data() : nullptr;
  options.cancelRequested = cancel;
  const std::uint64_t units =
      std::max<std::uint64_t>(1, fastSolveWorkUnits(nT, nS, fastTimingStageActive(options, nT)));
  const float solveEnd = fractional ? 0.70f : 1.0f;
  options.progress = [units, readScale, solveEnd, &progress](const char*, std::uint64_t d, std::uint64_t) {
    progress(Stage::Solving, readScale + (solveEnd - readScale) * static_cast<float>(std::min(d, units)) / static_cast<float>(units));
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

  // Fast mode pins exact pairs without changing the solved recipes at other frames. Pins apply before refinement.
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
  if (fractional && !tiers) broke("the solver returned no retime phases");

  // The shots exist now: every per-shot decision below is made from them.
  std::vector<Shot> shots;
  for (std::size_t j = 0; j < result.targetShots.size(); ++j) {
    const auto& t = result.targetShots[j];
    const auto& s = result.sourceShots.at(j);
    Shot shot;
    shot.targetBegin = t.begin;
    shot.targetEnd = t.end;
    shot.sourceBegin = s.begin;
    shot.sourceEnd = s.end;
    shots.push_back(shot);
  }
  if (result.sourceVeto.size() != nS) broke("the solver returned an incomplete cut table");
  Inputs inputs = fastInputs(source, donors, result.sourceVeto, nT, shots, fractional);
  if (fractional) {
    out.donorNative = inputs.coverage.native;
    out.sourceRate = inputs.coverage.rate;
  }
  std::vector<std::string> notices;

  // Custom Mask: a shot whose every row is mask-absent is refused; other absent rows use General weights (C7, D6).
  // A derived (legacy) Custom Mask stays unguided and unreported (D3).
  if (customMask && request.settings.analysisExplicit) {
    const MaskAbsence absence = decideMaskAbsence(shots, maskAbsent);
    if (!absence.refusal.empty()) refuse(absence.refusal);
    if (!absence.warning.empty()) notices.push_back(absence.warning);
  }

  // People: the cost over the real shots; a shot without a person on either side is refused (C6, D7).
  std::unique_ptr<PeopleCost> peopleCost;
  if (people) {
    const PeopleInput peopleInput{inputs, canvas, targetQ, targetCoverage, sourceQ, sourceCoverage, source.formatWidth,
                                  source.formatHeight, targetNativeOrdinals, targetNativeRate, sourceNativeRate};
    peopleCost = std::make_unique<PeopleCost>(peopleInput, *detections, cancel);
    for (std::size_t j = 0; j < shots.size(); ++j) {
      const PeopleShotCounts counts = peopleCost->shotPeople(j);
      if (counts.targetFrames == 0 || counts.sourceFrames == 0)
        refuse("People: no person in shot " + std::to_string(j + 1) + ".");
    }
  }

  // Donor-table advance per Target row (r), shared by the nominal prior and the refinement.
  const double rowRate = rateValue(target.fps), sourceRate = rateValue(inputs.coverage.rate);
  const double density = inputs.coverage.native.size() > 1 && inputs.coverage.native.back() > inputs.coverage.native.front()
                             ? static_cast<double>(inputs.coverage.native.size() - 1) /
                                   static_cast<double>(inputs.coverage.native.back() - inputs.coverage.native.front())
                             : 1.0;
  const double advance = rowRate > 0 && sourceRate > 0 ? sourceRate / rowRate * density : 1.0;
  // A canvas whose layers are transformed (not the exact identity on the Target format).
  const bool transformed = canvasActive && !(exactIdentity(canvas.target) && exactIdentity(canvas.source) &&
                                             exactIdentity(canvas.sourceNominal) && target.formatWidth == cw &&
                                             target.formatHeight == ch && source.formatWidth == cw && source.formatHeight == ch);

  // Prior timing: one sample per Target row from the solved recipe (Fast fractional phases when sampling). With cuts on and
  // FastSolve timing inactive (no tiers), the prior is the shot's first donor + (t - first row) * r, clamped to its donors (D2).
  std::vector<ResolvedSample> resolved(nT);
  for (std::size_t j = 0; j < shots.size(); ++j) {
    const Shot& shot = shots[j];
    double previous = shot.sourceBegin;
    for (std::size_t i = shot.targetBegin; i < shot.targetEnd; ++i) {
      auto& sample = resolved[i];
      sample.shot = static_cast<std::uint32_t>(j);
      auto donor = fractional ? out.recipes[i].donorIndex[0] : recipeDonor(out.recipes[i]);
      if (!tiers && options.detectCuts && !pinned[i] && shot.sourceEnd > shot.sourceBegin) {
        const double nominal = static_cast<double>(shot.sourceBegin) + static_cast<double>(i - shot.targetBegin) * advance;
        const double clamped = std::min(std::max(nominal, static_cast<double>(shot.sourceBegin)),
                                        static_cast<double>(shot.sourceEnd - 1));
        donor = static_cast<decltype(donor)>(std::llround(clamped));
      }
      sample.phase = donor;
      sample.op.a = donor;
      sample.reason = SampleReason::Strict;
      if (!fractional) continue;
      const double phase = result.timing[i].fractionalPhase;
      const bool interpolate = phase >= previous && phase < shot.sourceEnd - 1 && phase != std::floor(phase);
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

  // Timing refinement, then (fractional paths only) the two postpasses. Pins, cuts, vetoes and native adjacency hold.
  std::vector<bool> locked(nT, false);
  std::vector<RefineReport> reports;
  // D2: Automatic on an identity canvas keeps FastSolve's warp/blend rows (recipe and fields) locked; only Direct rows refine.
  if (!fractional && !request.settings.wholeFrames && !transformed)
    for (std::size_t i = 0; i < nT; ++i)
      if (!pinned[i] && out.recipes[i].method != 0) locked[i] = true;
  {
    CostProvider costs;
    costs.mask = customMask ? &maskPlanes : nullptr;
    costs.people = peopleCost.get();
    const RefineInput refineInput{inputs, canvas, targetQ, targetCoverage, sourceQ, sourceCoverage, source.formatWidth,
                                  source.formatHeight, pinned, advance, options.maxResidentBytes, cancel};
    refineTiming(refineInput, costs, !fractional, locked, resolved, reports);
  }
  for (RefineReport& report : reports) {
    const Shot& shot = shots.at(report.shot);
    report.maskAbsentRows = 0;
    for (std::size_t i = shot.targetBegin; i < shot.targetEnd; ++i) report.maskAbsentRows += maskAbsent[i];
    if (!canvasActive) continue;
    // A23: Target and chosen-donor support boxes, the Custom Mask edge box and the 16x9 fingerprints of the three printed rows.
    for (std::size_t k = 0; k < kReportRows; ++k) {
      const std::size_t row = report.reportRow[k];
      if (row >= nT || shot.sourceEnd <= shot.sourceBegin) continue;
      const std::size_t d = std::min<std::size_t>(
          std::max<std::size_t>(static_cast<std::size_t>(std::llround(std::max(0.0, resolved[row].phase))), shot.sourceBegin),
          shot.sourceEnd - 1);
      const Placement sourcePlacement = placementAt(canvas.source, row);
      report.supportBoxes[k][0] = targetBox[row];
      report.supportBoxes[k][1] = mapBox(donorBox[d], sourcePlacement, cw, ch);
      if (customMask && !maskAbsent[row]) report.maskBoxes[k] = maskBox[row];
      targetFingerprint(targetQ.data() + row * kQ, report.fingerprints[k][0]);
      donorFingerprint(sourceQ.data() + d * kQ, coverageActive ? sourceCoverage.data() + d * kQ : nullptr, sourcePlacement, cw, ch,
                       source.formatWidth, source.formatHeight, report.fingerprints[k][1]);
    }
  }
  if (people) {
    std::uint32_t fallback = 0;
    for (const RefineReport& report : reports) fallback += report.peopleFallbackRows;
    if (fallback) notices.push_back("People: no person on " + std::to_string(fallback) + " frames; General used there.");
  }
  if (canvasActive) {  // only a whole range without any support is refused; single rows carry timing by the advance term
    std::size_t free = 0;
    for (std::size_t i = 0; i < nT; ++i) free += pinned[i] ? 0 : 1;
    std::size_t absent = 0;
    for (const RefineReport& report : reports) absent += report.absentRows;
    if (free > 0 && absent == free)
      refuse(canvas.origin == kCanvasOriginNuke ? "Target and Source do not overlap in the Target format."
                                                : "Target and Source do not overlap in the composition.");
  }
  if (fractional) {
    spreadRepeats(inputs, shots, resolved, pinned, false, locked);
    limitFastStalls(inputs, shots, targetQ, maskPlanes, cancel, resolved, pinned, locked);
    for (std::size_t i = 0; i < nT; ++i)
      if (resolved[i].op.kind == SampleOpKind::Between) out.recipes[i].held = false;
  } else {
    // Whole Source frames: the refined donor of every row becomes its Direct recipe. Automatic with transformed layers
    // (a non-identity canvas) emits Direct rows only, since Reconstruction regenerates warp fields from native pictures.
    const bool direct = transformed && !request.settings.wholeFrames;
    std::uint32_t converted = 0;
    for (std::size_t i = 0; i < nT; ++i) {
      if (pinned[i]) continue;
      if (resolved[i].op.kind != SampleOpKind::Direct) broke("the whole-frame refinement returned a fractional row");
      Recipe& r = out.recipes[i];
      const std::uint32_t wanted = resolved[i].op.a;
      const bool changed = wanted != recipeDonor(r);
      if (!changed && !(direct && r.method != 0)) continue;
      if (r.method != 0) ++converted;
      r.method = 0;
      r.donorIndex[0] = r.donorIndex[1] = wanted;
      r.weight = 1.0;
      r.fieldDigest[0] = r.fieldDigest[1] = Digest{};
      if (changed) r.held = false;
    }
    if (direct && converted > 0) notices.push_back("Automatic used whole Source frames because the layers are transformed.");
  }

  // The v2 record: canvas, timing revision, reports, mask rows and the pose model. Without a per-row canvas (an older
  // host) the record stays v1 exactly as before.
  if (canvasActive && canvasFits(canvas, nT, nS)) {
    out.recordVersion = 2;
    out.canvas = canvas;
    out.settings.analysis = mode;
    out.timingRevision = 1;
    out.shots = shots;
    out.refineReports = reports;
    if (customMask) {
      out.maskBinding.present = true;
      out.maskRows.resize(nT);
      for (std::size_t i = 0; i < nT; ++i) {
        out.maskRows[i].present = !maskAbsent[i];
        out.maskRows[i].planeSha256 = maskAbsent[i] ? std::string() : maskSha[i];
      }
    }
    if (people) out.poseModelSha256 = poseModelSha256();
  } else if (fractional) {
    out.shots = shots;
  }
  const auto emit = [&]() {
    if (hooks.notice)
      for (const std::string& text : notices) hooks.notice(text);
  };
  if (!fractional) {
    emit();
    return;
  }
  cp.tick();
  cp.rethrow();
  const auto backend = sampleBackend(request.settings.performance.sampling);
  out.samples = stageSamples(inputs, resolved, backend, hooks.rife, *hooks.reader, *hooks.identity, *hooks.slots,
                             cancel, [&](float f) { progress(Stage::Solving, 0.70f + 0.29f * f); });
  cp.tick();
  cp.rethrow();
  out.sampled = true;
  emit();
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
  const bool canvasLegacy = request.canvas.target.empty() && request.canvas.source.empty() && request.canvas.mask.empty();
  Inputs inputs = collectShots(request.target, request.source, request.canvas, request.settings.matchMask, request.settings.detectCuts, fractional,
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
  // Follow results depend on the canvas: with a per-row canvas the record is v2 (no timing revision, no reports).
  if (!canvasLegacy && canvasFits(request.canvas, decisions.size(), inputs.coverage.frames.size())) {
    out.recordVersion = 2;
    out.canvas = request.canvas;
    out.settings.analysis = deriveAnalysis(request.settings, request.settings.matchMask);
  }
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

MaskAbsence decideMaskAbsence(const std::vector<Shot>& shots, const std::vector<std::uint8_t>& maskAbsentRows) {
  MaskAbsence out;
  for (std::size_t j = 0; j < shots.size(); ++j) {
    const Shot& shot = shots[j];
    std::uint32_t absent = 0;
    for (std::size_t i = shot.targetBegin; i < shot.targetEnd && i < maskAbsentRows.size(); ++i) absent += maskAbsentRows[i] ? 1 : 0;
    out.rows += absent;
    if (out.refusal.empty() && shot.targetEnd > shot.targetBegin && absent == shot.targetEnd - shot.targetBegin)
      out.refusal = "Custom Mask: the mask is empty in shot " + std::to_string(j + 1) + ".";
  }
  if (out.rows > 0) out.warning = "Custom Mask: empty on " + std::to_string(out.rows) + " frames; General used there.";
  return out;
}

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
    // Face and Lips run Follow Performance (P); General, People and Custom Mask run Fast (F). Explicit settings must agree.
    if (request.settings.analysisExplicit) {
      const AnalysisMode mode = request.settings.analysis;
      const bool follows = mode == AnalysisMode::Face || mode == AnalysisMode::Lips;
      if (follows != request.settings.followPerformance ||
          (follows && request.settings.performance.priority != (mode == AnalysisMode::Face ? Priority::Face : Priority::Lips)))
        refuse("the analysis mode does not match the Follow settings");
    }
    if (request.settings.followPerformance)
      solvePerformance(request, hooks, next, progress, cp);
    else
      solveFast(request, hooks, next, progress, cp);
    cp.tick();
    cp.rethrow();
    checkCancel(hooks.cancelled);
    progress(Stage::Solving, 1.0f);
    if (next.recordVersion == 2) next.timingKeySha256 = timingKey(next, request.timingKeyInputs);
    out = std::move(next);  // last: a throwing host progress callback must not leave `out` changed.
    return Status::Ok;
  } catch (const WorkerExitUnconfirmed& e) {  // Face and pose workers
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
