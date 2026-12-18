#include "engine/perf/Follow.h"
#include "engine/perf/Dispatch.h"
#include "engine/perf/Face.h"
#include "engine/perf/FaceArea.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <exception>
#include <future>
#include <limits>
#include <map>
#include <memory>
#include <new>
#include <thread>

#include <opencv2/core.hpp>

#include "engine/FastSolve.h"
#include "engine/Proxy.h"
#include "engine/NativeInput.h"
#include "engine/perf/Canvas.h"
#include "engine/perf/Images.h"
#include "engine/perf/Mode.h"
#include "engine/perf/People.h"
#include "engine/perf/TrackerPool.h"
#include "engine/twopass/Frames.h"
#include "engine/twopass/Run.h"

namespace shiftloom::ma::perf {
namespace {

constexpr std::size_t kQ = static_cast<std::size_t>(kProxyWidth) * kProxyHeight;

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

// The placement of a row; a row without one is the identity.
Placement placementAt(const std::vector<Placement>& placements, std::size_t row) {
  return row < placements.size() ? placements[row] : identityPlacement();
}

// Identity placement on a picture whose data window is the whole format and that carries no alpha: coverage is a
// constant 255. A cropped data window or an alpha picture goes through the real projection / coverage path.
bool identityRow(const Picture& p, const Placement& placement, std::uint32_t width, std::uint32_t height) {
  return isIdentityPlacement(placement) && placement.m.tx == 0.0 && placement.m.ty == 0.0 && p.formatWidth == width &&
         p.formatHeight == height && p.isFormatGrid() && p.alpha == Alpha::None;
}

// The canvas carries one placement per Target row and one nominal placement per donor, so it can be stored in a v2 record.
bool canvasFits(const AnalysisCanvas& c, std::size_t rows, std::size_t donors) {
  return c.width >= 1 && c.height >= 1 && c.target.size() == rows && c.source.size() == rows &&
         (c.mask.empty() || c.mask.size() == rows) && c.sourceNominal.size() == donors;
}

double rateValue(const Rate& r) { return r.num > 0 && r.den > 0 ? static_cast<double>(r.num) / static_cast<double>(r.den) : 0.0; }

// ---- Fast modes: the two-pass method (plan r4 M2b, M6, M6b, M7) ----------------------------------------------------------------

namespace tp = shiftloom::ma::twopass;

constexpr std::uint64_t kDefaultCacheBytes = 8ull << 30;  // the "no limit" default of fastBudgetBytes

// Shares of the progress bar after reading (plan D12): frames finish, line-up, first pass, check, second pass. `post` is where
// the part after reading begins.
struct Shares {
  double from[5], to[5], post;
};
constexpr Shares kPlainShares{{0.40, 0.55, 0.55, 0.63, 0.82}, {0.55, 0.55, 0.63, 0.82, 1.0}, 0.40};
constexpr Shares kTrackedShares{{0.55, 0.65, 0.70, 0.76, 0.88}, {0.65, 0.70, 0.76, 0.88, 1.0}, 0.55};

// The picture as RGB8 on its format grid, rows side by side on the pool.
cv::Mat encodePicture(const Picture& p, bool linear, tp::RowPool& pool) {
  cv::Mat rgb(static_cast<int>(p.formatHeight), static_cast<int>(p.formatWidth), CV_8UC3);
  const int h = rgb.rows;
  const int bands = std::max(1, std::min(h, pool.threads() * 4));
  pool.parallelFor(bands, [&](int band, int) {
    const auto y0 = static_cast<std::uint32_t>(static_cast<std::int64_t>(h) * band / bands);
    const auto y1 = static_cast<std::uint32_t>(static_cast<std::int64_t>(h) * (band + 1) / bands);
    encode8Rows(p, linear, y0, y1, rgb.data);
  });
  return rgb;
}

// A manual match: Target row and donor-table index.
struct Pin {
  std::size_t row = 0, donor = 0;
};

// The manual matches inside the input ranges, at most one per Target frame.
std::vector<Pin> checkedPins(const Request& request, const std::vector<std::int64_t>& donors, std::size_t rows) {
  std::vector<Pin> out;
  std::vector<bool> seen(rows, false);
  const std::int64_t first = request.target.start, last = first + static_cast<std::int64_t>(rows) - 1;
  for (const auto& pin : request.settings.performance.anchors) {
    const auto donor = std::lower_bound(donors.begin(), donors.end(), pin.source);
    if (pin.target < first || pin.target > last || donor == donors.end() || *donor != pin.source)
      refuse("Manual match outside the input ranges");
    const auto t = static_cast<std::size_t>(pin.target - first);
    if (seen[t]) refuse("Only one manual match is allowed per Target frame");
    seen[t] = true;
    out.push_back(Pin{t, static_cast<std::size_t>(donor - donors.begin())});
  }
  return out;
}

// The recipes of one shot from its rows (point 7 of the plan). Indices of `res` and `manual` are local to the shot. A row that
// borders a cut is always a key, so nothing is filled in across the cut.
void shotRecipes(const tp::RunResult& res, const std::map<int, int>& manual, const Shot& shot, bool cutBefore, bool cutAfter,
                 std::int64_t targetStart, bool customMask, const std::vector<std::uint8_t>& maskAbsent,
                 std::vector<Recipe>& recipes) {
  const int rows = static_cast<int>(shot.targetEnd - shot.targetBegin);
  const int files = static_cast<int>(shot.sourceEnd - shot.sourceBegin);
  if (static_cast<int>(res.rows.size()) != rows) broke("the two-pass method returned an incomplete result");
  const auto wholeFile = [files](double time) {
    return std::min(std::max(static_cast<int>(std::lround(time)), 0), files - 1);
  };
  std::vector<std::uint8_t> keyed(static_cast<std::size_t>(rows), 0), forced(static_cast<std::size_t>(rows), 0);
  std::vector<int> file(static_cast<std::size_t>(rows), -1);
  std::vector<int> keys;  // rows that carry a key of the engine
  for (int r = 0; r < rows; ++r) {
    const tp::RunRow& row = res.rows[static_cast<std::size_t>(r)];
    const bool pinned = manual.count(r) != 0;
    if (row.kind == tp::RowKind::Keep || row.kind == tp::RowKind::Fill || pinned) {
      file[static_cast<std::size_t>(r)] = wholeFile(row.aiTime);
      keyed[static_cast<std::size_t>(r)] = pinned || row.key ? 1 : 0;
      if (keyed[static_cast<std::size_t>(r)]) keys.push_back(r);
    }
  }
  // Frozen and NoAi rows: the file of the nearest key of the shot, a tie takes the earlier row.
  for (int r = 0; r < rows; ++r) {
    if (file[static_cast<std::size_t>(r)] >= 0) continue;
    int best = -1;
    for (const int k : keys)
      if (best < 0 || std::abs(k - r) < std::abs(best - r)) best = k;
    file[static_cast<std::size_t>(r)] = best < 0 ? 0 : wholeFile(res.rows[static_cast<std::size_t>(best)].aiTime);
  }
  const auto force = [&](int r) {
    if (keyed[static_cast<std::size_t>(r)]) return;
    keyed[static_cast<std::size_t>(r)] = 1;
    forced[static_cast<std::size_t>(r)] = 1;
  };
  if (cutBefore) force(0);
  if (cutAfter) force(rows - 1);
  for (int r = 0; r < rows; ++r) {
    const tp::RunRow& row = res.rows[static_cast<std::size_t>(r)];
    const std::size_t global = shot.targetBegin + static_cast<std::size_t>(r);
    Recipe& o = recipes[global];
    o = Recipe();
    o.targetFrame = targetStart + static_cast<std::int64_t>(global);
    o.donorIndex[0] = o.donorIndex[1] = shot.sourceBegin + static_cast<std::uint32_t>(file[static_cast<std::size_t>(r)]);
    o.guided = customMask && !maskAbsent[global];
    o.keyed = keyed[static_cast<std::size_t>(r)] != 0;
    o.keyTime = (forced[static_cast<std::size_t>(r)] ? static_cast<double>(file[static_cast<std::size_t>(r)]) : row.aiTime) +
                static_cast<double>(shot.sourceBegin);
    if (manual.count(r) != 0 || row.kind == tp::RowKind::Keep) {
      o.tier = 2;
    } else if (row.kind == tp::RowKind::Fill) {
      o.tier = 4;
      o.flagged = true;
    } else {  // Frozen, NoAi
      o.tier = 5;
      o.flagged = true;
    }
  }
}

// Plate and AI picture of the live picture of the engine, as the host's own type (tightly packed rows).
LivePicture livePictureOf(const tp::LookPicture& pic, std::int64_t targetFrame, std::int64_t sourceFrame) {
  LivePicture out;
  out.width = static_cast<std::uint32_t>(pic.rgb.cols);
  out.height = static_cast<std::uint32_t>(pic.rgb.rows);
  const std::size_t rowBytes = static_cast<std::size_t>(pic.rgb.cols) * 3;
  out.rgb.resize(rowBytes * static_cast<std::size_t>(pic.rgb.rows));
  for (int y = 0; y < pic.rgb.rows; ++y) std::memcpy(out.rgb.data() + rowBytes * static_cast<std::size_t>(y), pic.rgb.ptr(y), rowBytes);
  out.targetFrame = targetFrame;
  out.sourceFrame = sourceFrame;
  return out;
}

void solveFast(const Request& request, Hooks& hooks, Analysis& out, const std::function<void(Stage, float)>& progress,
               Checkpoints& cp) {
  const Timeline &target = request.target, &source = request.source;
  const bool mask = request.settings.matchMask;
  // Read the mask only in Custom Mask. Explicit settings state the mode; legacy settings derive it from the mask input.
  const bool legacy = request.canvas.target.empty() && request.canvas.source.empty() && request.canvas.mask.empty();
  const AnalysisMode mode =
      request.settings.analysisExplicit ? request.settings.analysis : deriveAnalysis(request.settings, mask);
  const bool customMask = mode == AnalysisMode::CustomMask;
  const bool people = mode == AnalysisMode::People;
  const bool lips = mode == AnalysisMode::Lips;
  const bool faceMode = mode == AnalysisMode::Face || lips;  // the face or mouth area of the plate, plan ma2-face-lips-two-pass r2
  const bool canvasActive = !legacy;
  const bool tracking = people || request.settings.lineUp;  // People always; General and Custom Mask with the line-up option
  const std::vector<std::int64_t> donors = legacyDonors(source).frames;
  const std::size_t nT = target.rows.size(), nS = donors.size();
  if (nT == 0) refuse("the Target range has no active rows");
  if (nS == 0) refuse("the Source range has no frames");
  if (customMask && !mask)
    refuse(request.canvas.origin == kCanvasOriginAe ? "Custom Mask: choose a mask layer." : "Custom Mask: connect a mask.");

  // Without a canvas from the host (older hosts) the canvas is the Target format with identity placements.
  AnalysisCanvas canvas = request.canvas;
  if (legacy) {
    canvas.width = target.formatWidth;
    canvas.height = target.formatHeight;
    canvas.par = Rate{1, 1};
    canvas.tick = target.fps.num > 0 && target.fps.den > 0 ? target.fps : Rate{1, 1};
    canvas.origin = kCanvasOriginLegacy;
    canvas.target.assign(nT, Placement());
    canvas.source.assign(nT, Placement());
    canvas.mask.clear();
    canvas.sourceNominal.assign(nS, Placement());
  } else if (!canvasFits(canvas, nT, nS)) {
    refuse("the analysis canvas does not match the frames");
  }
  const std::uint32_t cw = canvas.width, ch = canvas.height;

  const CancelFn cancel = cp.cancel();
  cp.tick();
  cp.rethrow();  // surface a retained checkpoint failure before more work.

  FastPolicyRequest policy;
  policy.expectedLibraryDir = request.expectedOpenCvDir;
  FastPolicyIdentity identity;
  std::string error;
  if (!initializeFastPolicy(policy, identity, error)) broke("OpenCV binding refused: " + error);

  const std::vector<Pin> pins = checkedPins(request, donors, nT);
  const double sourceRate = rateValue(source.fps), targetRate = rateValue(target.fps);
  const double filesPerRow = sourceRate > 0 && targetRate > 0 ? sourceRate / targetRate : 1.0;
  const bool linear = request.linearInput;
  const bool cuts = request.settings.detectCuts && nT >= 2 && nS >= 2;  // shots exist only then
  // Memory: the cache of derived pictures gets the budget, less the half the pose workers may use. No limit = 8 GiB.
  const std::uint64_t budget = request.fastBudgetBytes;
  const bool unlimited = budget == ~std::uint64_t(0);
  const bool workers = tracking || faceMode;  // pose or face workers share the budget
  const std::uint64_t trackBytes = unlimited ? budget : budget / 2;
  const std::uint64_t cacheBytes = unlimited ? kDefaultCacheBytes : workers ? budget - trackBytes : budget;
  const Shares& shares = workers ? kTrackedShares : kPlainShares;

  // ---- everything that runs side by side. Declaration order is destruction order backwards: the Frames go before the pool.
  tp::RowPool pool(cancel);
  tp::LookSink sink;
  std::atomic<double> fraction{0.0};
  std::atomic<int> runStage{0};
  std::atomic<bool> trackerStop{false};  // also read by the pose sessions
  const CancelFn trackerCancel = [&trackerStop, &cancel]() { return trackerStop.load() || cancel(); };
  std::unique_ptr<PeopleTracker> tracker;
  std::unique_ptr<FaceTracker> faceTracker;  // Face and Lips: the plate pictures only
  std::unique_ptr<tp::Frames> shared;  // the one Frames of a run without cuts

  // Progress: one number that never goes back.
  int phase = 0;  // 0 reading, 1 tracker finishing, 2 the engine runs
  std::size_t readDone = 0;
  double shotBase = 0, shotWeight = 1, best = 0;
  std::uint32_t liveTarget = 0, liveSource = 0;  // first Target row and donor of the running shot
  const double readEnd = tracking ? 0.35 : 0.40;
  const auto report = [&](double v, Stage stage) {
    best = std::max(best, std::min(v, 1.0));
    progress(stage, static_cast<float>(best));
  };
  const auto takeLook = [&]() {
    tp::LookPicture pic;
    if (!hooks.look || !sink.take(pic) || pic.rgb.empty() || pic.row < 0 || pic.file < 0) return;
    const std::size_t d = std::min<std::size_t>(liveSource + static_cast<std::size_t>(pic.file), nS - 1);
    try {
      hooks.look(livePictureOf(pic, target.start + static_cast<std::int64_t>(liveTarget) + pic.row, donors[d]));
    } catch (...) {
    }
  };
  const auto pump = [&]() {
    cp.tick();
    if (phase < 2) {
      report(phase == 0 ? readEnd * static_cast<double>(readDone) / static_cast<double>(nT + nS) : readEnd, Stage::Reading);
    } else {
      const int s = std::min(std::max(runStage.load(), 0), 4);
      const double f = std::min(std::max(fraction.load(), 0.0), 1.0);
      const double within = shares.from[s] + (shares.to[s] - shares.from[s]) * f;
      report(shares.post + (1.0 - shares.post) * shotBase + shotWeight * (within - shares.post), Stage::Solving);
    }
    takeLook();
  };
  pool.setPump(pump);
  if (tracking)
    tracker = std::make_unique<PeopleTracker>(
        static_cast<std::size_t>(trackerCount(trackBytes)),
        [&request](const CancelFn& c) { return openPoseSession(request.pose, c); }, trackerCancel, pump);
  if (faceMode) {
    verifyFaceProvision(request.face);  // refused here, before any frame is read
    faceTracker = std::make_unique<FaceTracker>(request.face, static_cast<std::size_t>(trackerCount(trackBytes)), trackerCancel, pump);
  }

  // ---- the result of the work below
  std::vector<Shot> shots;
  std::vector<std::string> notices;
  std::vector<std::uint8_t> maskAbsent(nT, 0);          // per-row mask-absent flags (C7, D6)
  std::vector<std::string> maskSha(customMask ? nT : 0);  // digest of each present row's post-channel proxy plane
  std::vector<Recipe> recipes(nT);
  std::vector<std::shared_ptr<FaceResult>> faceResults(faceMode ? nT : 0);  // answers, until their hulls are taken
  std::vector<AreaHulls> faceHulls(faceMode ? nT : 0);                        // per plate row; empty = no face
  std::uint32_t kept = 0, filled = 0;

  const auto work = [&]() {
    std::vector<cv::Mat> ai8, plate8;  // 8-bit pictures, kept only while the shots are searched
    std::vector<std::uint8_t> sourceQ, targetQ;  // 640x360 planes of the shot search
    std::vector<std::vector<std::uint8_t>> maskBits(customMask ? nT : 0);  // canvas mask >= 0.5, one bit per pixel; empty = no limit
    if (cuts) {
      ai8.resize(nS);
      plate8.resize(nT);
      sourceQ.resize(nS * kQ);
      targetQ.resize(nT * kQ);
    } else {
      shared = std::make_unique<tp::Frames>(static_cast<int>(cw), static_cast<int>(ch), static_cast<int>(nT), static_cast<int>(nS),
                                            static_cast<std::size_t>(cacheBytes), pool, cancel);
    }
    // One picture is done: to the tracker (as placed on the canvas), then to the Frames or to the shot search.
    const auto submit = [&](bool ai, std::size_t index, cv::Mat rgb, const Placement& placement, bool formatIsCanvas) {
      if (tracker || (faceTracker && !ai)) {
        cv::Mat placed;
        if (isIdentityPlacement(placement) && placement.m.tx == 0.0 && placement.m.ty == 0.0 && formatIsCanvas) {
          placed = rgb;
        } else {
          cv::Mat valid;
          tp::place(rgb, placement.m, placement.clip, cv::Size(static_cast<int>(cw), static_cast<int>(ch)), placed, valid);
        }
        if (placed.type() != CV_8UC3 || placed.cols != static_cast<int>(cw) || placed.rows != static_cast<int>(ch))
          broke("the placed picture is not RGB 8 bit");
        if (!placed.isContinuous()) placed = placed.clone();
        const std::int64_t frame = ai ? donors[index] : target.start + static_cast<std::int64_t>(index);
        std::vector<std::uint8_t> bytes(placed.data, placed.data + placed.total() * placed.elemSize());
        if (tracker)
          tracker->submit(ai ? index : nS + index, ai ? Role::Source : Role::Target, frame, cw, ch,
                          faceTracker && !ai ? std::vector<std::uint8_t>(bytes) : std::move(bytes));
        if (faceTracker && !ai) {
          faceResults[index] = std::make_shared<FaceResult>();
          faceTracker->submitPlaced(FaceKey{index, Stream::Target, frame}, std::move(bytes), cw, ch, faceResults[index]);
        }
      }
      if (shared) {
        if (ai)
          shared->addAi(static_cast<int>(index), std::move(rgb), placement.m, placement.clip);
        else
          shared->addPlate(static_cast<int>(index), std::move(rgb), placement.m, placement.clip);
      } else {
        (ai ? ai8 : plate8)[index] = std::move(rgb);
      }
    };

    // Identity of a frame. A host that allows it has the frame identified while the next one is read; then two pictures take
    // turns and their memory is used again for every frame.
    const bool recordsAside = hooks.identity->recordsAside();
    Picture spare;
    std::future<Picture> aside;
    const auto settle = [&]() {
      if (aside.valid()) spare = aside.get();
    };
    const auto recordNow = [&](Role role, std::int64_t frame, const Picture& p) {
      if (!recordsAside) record(hooks, role, frame, p);
    };
    const auto retire = [&](Role role, std::int64_t frame, Picture&& p) {
      if (!recordsAside) {
        p = Picture();
        return;
      }
      settle();  // one record() at a time
      aside = std::async(std::launch::async, [&hooks, role, frame, picture = std::move(p)]() mutable {
        record(hooks, role, frame, picture);
        return std::move(picture);
      });
    };

    // ---- reading: every frame once, on this thread; Source donors first, then the Target rows
    progress(Stage::Reading, 0.0f);
    for (std::size_t i = 0; i < nS; ++i) {
      checkCancel(cancel);
      Picture p = readFrame(*hooks.reader, Role::Source, donors[i], std::move(spare));
      sameFormat(p, source, "Source");
      recordNow(Role::Source, donors[i], p);
      if (cuts) {  // D1: Source Q is always the native analysis, read once per donor.
        const std::vector<std::uint8_t> q = analysisQ(p, "Source frame " + std::to_string(donors[i]));
        std::copy(q.begin(), q.end(), sourceQ.begin() + static_cast<std::ptrdiff_t>(i * kQ));
      }
      cv::Mat rgb = encodePicture(p, linear, pool);
      const bool onCanvas = p.formatWidth == cw && p.formatHeight == ch;
      retire(Role::Source, donors[i], std::move(p));  // only the 8-bit picture is kept
      submit(true, i, std::move(rgb), placementAt(canvas.sourceNominal, i), onCanvas);
      ++readDone;
      pump();
    }
    for (std::size_t i = 0; i < nT; ++i) {
      checkCancel(cancel);
      const std::int64_t frame = target.start + static_cast<std::int64_t>(i);
      Picture p = readFrame(*hooks.reader, Role::Target, frame, std::move(spare));
      sameFormat(p, target, "Target");
      recordNow(Role::Target, frame, p);
      const std::string label = "Target frame " + std::to_string(frame);
      const Placement placement = placementAt(canvas.target, i);
      // The proxy planes: the shot search needs the Q plane, the Custom Mask rule the coverage plane (255 everywhere = empty).
      std::vector<std::uint8_t> coverage;
      if (!canvasActive || identityRow(p, placement, cw, ch)) {
        if (cuts) {
          const std::vector<std::uint8_t> q = analysisQ(p, label);
          std::copy(q.begin(), q.end(), targetQ.begin() + static_cast<std::ptrdiff_t>(i * kQ));
        }
      } else if (cuts || customMask) {
        const CanvasPicture picture = project(p, placement, cw, ch, cancel);
        if (cuts) {
          const std::vector<std::uint8_t> q = canvasQ(picture, label);
          std::copy(q.begin(), q.end(), targetQ.begin() + static_cast<std::ptrdiff_t>(i * kQ));
        }
        if (customMask) coverage = coverageQ(picture);
      }
      cv::Mat rgb = encodePicture(p, linear, pool);
      const bool onCanvas = p.formatWidth == cw && p.formatHeight == ch;
      retire(Role::Target, frame, std::move(p));
      if (customMask) {
        settle();
        const Picture m = readFrame(*hooks.reader, Role::Mask, frame);
        if (legacy && (m.formatWidth != target.formatWidth || m.formatHeight != target.formatHeight))
          refuse("The Match mask must have the Target's size and frames");
        record(hooks, Role::Mask, frame, m);
        // A derived (legacy) Custom Mask without alpha stays unguided (D3): this row is mask-absent, never refused.
        const bool unguided = !request.settings.analysisExplicit && request.settings.maskChannel == MaskChannel::Alpha &&
                              !m.scalarMask && m.alpha == Alpha::None;
        if (unguided) {
          maskAbsent[i] = 1;
        } else {
          const std::vector<float> plane =
              maskPlaneCanvas(m, request.settings.maskChannel, placementAt(canvas.mask, i), cw, ch, cancel);
          std::vector<std::uint8_t> maskRow(kQ);
          bool nonFinite = false;
          buildMaskPlane8(plane.data(), static_cast<int>(cw), static_cast<int>(ch), false, maskRow.data(), nonFinite);
          // mu(t) = sum(mask * covT) / sum(covT) on the proxy grid. No support (sum = 0) is not mask absence (C7).
          double num = 0, den = 0;
          for (std::size_t k = 0; k < kQ; ++k) {
            const double c = coverage.empty() ? 255.0 : coverage[k];
            num += static_cast<double>(maskRow[k]) * c;
            den += c;
          }
          const double weight = den > 0 ? num / (255.0 * den) : 0.0;
          maskAbsent[i] = (den > 0 && weight < 1.0 / 1000.0) ? 1 : 0;
          if (!maskAbsent[i]) {
            maskSha[i] = sha256Hex(maskRow.data(), kQ);
            std::vector<std::uint8_t>& bits = maskBits[i];
            bits.assign((plane.size() + 7) / 8, 0);
            for (std::size_t k = 0; k < plane.size(); ++k)
              if (plane[k] >= 0.5f) bits[k >> 3] = static_cast<std::uint8_t>(bits[k >> 3] | (1u << (k & 7)));
          }
        }
      }
      submit(false, i, std::move(rgb), placement, onCanvas);
      ++readDone;
      pump();
    }
    settle();
    spare = Picture();
    cp.tick();
    cp.rethrow();

    // ---- the pose workers finish
    std::vector<TrackedPeople> tracked;
    if (tracker) {
      phase = 1;
      pump();
      tracked = tracker->finish();
      tracked.resize(nS + nT);
      cp.tick();
      cp.rethrow();
    }

    // ---- the face workers finish; the hulls are taken before the shots use them
    if (faceTracker) {
      phase = 1;
      pump();
      faceTracker->finish();
      for (std::size_t i = 0; i < nT; ++i) {
        if (!faceResults[i]->ready.load(std::memory_order_acquire)) broke("the face analysis did not deliver every frame");
        faceHulls[i] = faceAreaHulls(faceResults[i]->measurement.faces, lips);
      }
      // Still face: where the face (Face) or the mouth (Lips) does not move, the row follows the whole picture, as General (empty hull).
      std::vector<float> movement(nT, -1.0f);
      for (std::size_t i = 1; i < nT; ++i)
        movement[i] = faceMovement(faceResults[i - 1]->measurement.faces, faceResults[i]->measurement.faces, lips);
      const std::vector<char> still = stillRows(movement);
      for (std::size_t i = 0; i < nT; ++i)
        if (still[i]) faceHulls[i].clear();
      std::vector<std::shared_ptr<FaceResult>>().swap(faceResults);
      cp.tick();
      cp.rethrow();
    }

    // ---- the shots
    if (cuts) {
      std::vector<ShotSpan> ts, ss;
      std::string message;
      switch (fastShotSpans(targetQ.data(), static_cast<int>(nT), sourceQ.data(), static_cast<int>(nS), cancel, ts, ss, message)) {
        case FastSolveResult::Status::Ok: break;
        case FastSolveResult::Status::Cancelled: cancelledError();
        case FastSolveResult::Status::Refused: refuse("refused: " + message);
        case FastSolveResult::Status::InvalidInput: refuse(message);
        default: broke(message.empty() ? std::string("the shot search failed") : message);
      }
      for (std::size_t j = 0; j < ts.size() && j < ss.size(); ++j) {
        Shot shot;
        shot.targetBegin = ts[j].begin;
        shot.targetEnd = ts[j].end;
        shot.sourceBegin = ss[j].begin;
        shot.sourceEnd = ss[j].end;
        shots.push_back(shot);
      }
      std::vector<std::uint8_t>().swap(sourceQ);
      std::vector<std::uint8_t>().swap(targetQ);
    } else {
      Shot whole;
      whole.targetEnd = static_cast<std::uint32_t>(nT);
      whole.sourceEnd = static_cast<std::uint32_t>(nS);
      shots.push_back(whole);
    }
    if (shots.size() > 1)  // a manual match stays inside one shot
      for (const Pin& pin : pins)
        for (const Shot& shot : shots)
          if (pin.row >= shot.targetBegin && pin.row < shot.targetEnd && !(pin.donor >= shot.sourceBegin && pin.donor < shot.sourceEnd))
            refuse("Manual match crosses a detected cut");
    if (customMask && request.settings.analysisExplicit) {
      // A shot whose every row is mask-absent is refused; other absent rows use General weights (C7, D6).
      const MaskAbsence absence = decideMaskAbsence(shots, maskAbsent);
      if (!absence.refusal.empty()) refuse(absence.refusal);
      if (!absence.warning.empty()) notices.push_back(absence.warning);
    }

    // ---- one shot after the other
    phase = 2;
    tp::LookHooks look;
    look.look = hooks.look ? &sink : nullptr;
    look.fraction = &fraction;
    look.stage = &runStage;
    const auto areaOf = [&maskBits, cw, ch](std::size_t row) {
      const std::vector<std::uint8_t>& bits = maskBits[row];
      if (bits.empty()) return cv::Mat();  // mask-absent or unguided: no limit
      cv::Mat m(static_cast<int>(ch), static_cast<int>(cw), CV_8UC1);
      const std::size_t count = static_cast<std::size_t>(cw) * ch;
      for (std::size_t k = 0; k < count; ++k) m.data[k] = ((bits[k >> 3] >> (k & 7)) & 1) != 0 ? 255 : 0;
      return m;
    };
    std::uint32_t rowsDone = 0;
    for (std::size_t j = 0; j < shots.size(); ++j) {
      const Shot& shot = shots[j];
      const int rows = static_cast<int>(shot.targetEnd - shot.targetBegin), files = static_cast<int>(shot.sourceEnd - shot.sourceBegin);
      shotBase = static_cast<double>(rowsDone) / static_cast<double>(nT);
      shotWeight = static_cast<double>(rows) / static_cast<double>(nT);
      liveTarget = shot.targetBegin;
      liveSource = shot.sourceBegin;
      runStage.store(0);
      fraction.store(0.0);
      pump();

      std::unique_ptr<tp::Frames> own;
      tp::Frames* frames = shared.get();
      if (!frames) {
        own = std::make_unique<tp::Frames>(static_cast<int>(cw), static_cast<int>(ch), rows, files, static_cast<std::size_t>(cacheBytes), pool, cancel);
        frames = own.get();
        for (int r = 0; r < rows; ++r) {
          const std::size_t row = shot.targetBegin + static_cast<std::size_t>(r);
          const Placement& pl = canvas.target[row];
          frames->addPlate(r, std::move(plate8[row]), pl.m, pl.clip);
        }
        for (int f = 0; f < files; ++f) {
          const std::size_t file = shot.sourceBegin + static_cast<std::size_t>(f);
          const Placement& pl = canvas.sourceNominal[file];
          frames->addAi(f, std::move(ai8[file]), pl.m, pl.clip);
        }
      }

      tp::RunInput in;
      in.canvas = cv::Size(static_cast<int>(cw), static_cast<int>(ch));
      in.plateRows = rows;
      in.aiFiles = files;
      in.filesPerRow = filesPerRow;
      if (customMask) {
        const std::uint32_t begin = shot.targetBegin;
        in.firstPassArea = [areaOf, begin](int row) { return areaOf(begin + static_cast<std::size_t>(row)); };
        in.tileArea = in.firstPassArea;
      }
      if (faceMode) {
        const std::uint32_t begin = shot.targetBegin;
        in.firstPassArea = [&faceHulls, begin, cw, ch](int row) {
          return faceAreaPlane(faceHulls[begin + static_cast<std::size_t>(row)], static_cast<int>(cw), static_cast<int>(ch));
        };
        in.tileArea = in.firstPassArea;
      }
      for (const Pin& pin : pins)
        if (pin.row >= shot.targetBegin && pin.row < shot.targetEnd)
          in.manual[static_cast<int>(pin.row - shot.targetBegin)] = static_cast<int>(pin.donor - shot.sourceBegin);
      const std::int64_t first = target.start + static_cast<std::int64_t>(shot.targetBegin);
      in.rowName = [first](int row) { return std::to_string(first + row); };
      in.lineUp = people ? tp::LineUpMode::People : tracking ? tp::LineUpMode::Option : tp::LineUpMode::Off;
      if (tracking) {
        in.platePeople.assign(tracked.begin() + static_cast<std::ptrdiff_t>(nS + shot.targetBegin),
                              tracked.begin() + static_cast<std::ptrdiff_t>(nS + shot.targetEnd));
        in.aiPeople.assign(tracked.begin() + static_cast<std::ptrdiff_t>(shot.sourceBegin),
                           tracked.begin() + static_cast<std::ptrdiff_t>(shot.sourceEnd));
      }

      const tp::RunResult res = tp::run(*frames, in, pool, &look);
      takeLook();
      shotRecipes(res, in.manual, shot, j > 0, j + 1 < shots.size(), target.start, customMask, maskAbsent, recipes);
      kept += static_cast<std::uint32_t>(res.kept);
      filled += static_cast<std::uint32_t>(res.filled);
      for (const std::string& text : res.notices)
        if (std::find(notices.begin(), notices.end(), text) == notices.end()) notices.push_back(text);
      rowsDone += static_cast<std::uint32_t>(rows);
      cp.tick();
      cp.rethrow();
    }
  };

  // An error anywhere stops the pose workers and joins them; a worker exit that cannot be confirmed always gets through.
  try {
    try {
      work();
    } catch (const WorkerExitUnconfirmed&) {
      throw;
    } catch (const Error& e) {
      const std::string text = e.what(), needs = "People needs the pose model";
      if (!people && tracking && text.compare(0, needs.size(), needs) == 0) throw Error(e.status, "Line up" + text.substr(6));
      throw;
    }
  } catch (const WorkerExitUnconfirmed&) {
    throw;
  } catch (...) {
    const std::exception_ptr original = std::current_exception();
    if (tracker) {
      trackerStop.store(true);
      try {
        tracker->finish();
      } catch (const WorkerExitUnconfirmed&) {
        throw;
      } catch (...) {
      }
    }
    if (faceTracker) {
      trackerStop.store(true);
      try {
        faceTracker->finish();
      } catch (const WorkerExitUnconfirmed&) {
        throw;
      } catch (...) {
      }
    }
    std::rethrow_exception(original);
  }

  // The keys never go back. Inside a shot they rise (Keys.cpp); only a row held at a cut may repeat its neighbour key.
  double previousKey = -1;
  for (const Recipe& r : recipes) {
    if (!r.keyed) continue;
    if (r.keyTime < previousKey) broke("the keys of the two-pass method go back");
    previousKey = r.keyTime;
  }

  // The v3 record: canvas, timing revision, mask rows, pose model and the keys (Recipe::keyed / keyTime).
  out.recordVersion = 3;
  out.canvas = canvas;
  out.settings.analysis = mode;
  if (faceMode) {  // the record names Face or Lips explicitly; the Follow flag stays off (it belongs to the old route)
    out.settings.followPerformance = false;
    out.settings.analysisExplicit = true;
    out.settings.performance.priority = lips ? Priority::Lips : Priority::Face;
    out.settings.performance.holdAfter.reset();
  }
  out.settings.performance.sampling = Sampling::Whole;
  out.sampled = false;
  out.samples = SamplesData();
  out.timingRevision = 2;
  out.donorFrames = donors;
  out.donorNative.clear();
  out.recipes = std::move(recipes);
  out.shots = shots;
  out.refineReports.clear();
  out.kept = kept;
  out.filled = filled;
  if (customMask) {
    out.maskBinding.present = true;
    out.maskRows.resize(nT);
    for (std::size_t i = 0; i < nT; ++i) {
      out.maskRows[i].present = !maskAbsent[i];
      out.maskRows[i].planeSha256 = maskAbsent[i] ? std::string() : maskSha[i];
    }
  }
  if (tracking) out.poseModelSha256 = poseModelSha256();
  if (hooks.notice)
    for (const std::string& text : notices) hooks.notice(text);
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
    // Every mode runs the two-pass method. Explicit Face and Lips may carry the Follow flag either way, but their priority must
    // match; any other explicit mode must not carry it.
    if (request.settings.analysisExplicit) {
      const AnalysisMode mode = request.settings.analysis;
      const bool follows = mode == AnalysisMode::Face || mode == AnalysisMode::Lips;
      if (follows ? request.settings.performance.priority != (mode == AnalysisMode::Face ? Priority::Face : Priority::Lips)
                  : request.settings.followPerformance)
        refuse("the analysis mode does not match the Follow settings");
    }
    solveFast(request, hooks, next, progress, cp);
    cp.tick();
    cp.rethrow();
    checkCancel(hooks.cancelled);
    progress(Stage::Solving, 1.0f);
    if (next.recordVersion >= 2) next.timingKeySha256 = timingKey(next, request.timingKeyInputs);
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
