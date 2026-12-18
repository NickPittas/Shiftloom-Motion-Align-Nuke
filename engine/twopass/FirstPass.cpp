// FirstPass.cpp: stage M2 and M2b of the MA2 two-pass method (plan r4 M2, M2b, D3, Appendix D items 1-6). Ports the region and
// cost B of prep_rg.py (mode 'motion', with the person-area limit of mode 'pw') and the method B walk of walk3_rg.py (MOVE rule,
// look back, margin). Each step names its script line (folder ma2-precision-test/results-ref/scripts). Slot p shows AI file
// fmap[p]. The scripts write p = t + s; here p = h(t) + s with the home slot h(t) = t - slotOffset, and the table column of slot p
// in row t is p - h(t) + kSlotRange.
#include "engine/twopass/FirstPass.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

#include <opencv2/imgproc.hpp>

#include "engine/perf/Common.h"
#include "engine/twopass/Limits.h"

namespace shiftloom::ma::twopass {
namespace {

using limits::kEps;
using limits::kKappa;
using limits::kMarginGuard;
using limits::kMarginMinTriples;
using limits::kMarginMult;
using limits::kMotionMinPixels;
using limits::kMotionThreshold;
using limits::kRatioGuard;
using limits::kRho;
using limits::kSlotRange;
using limits::kWindowHalf;

constexpr int kColumns = 2 * kSlotRange + 1;

// numpy median: the middle value, or the mean of the two middle values for an even count.
double median(std::vector<double> v) {
  std::sort(v.begin(), v.end());
  const std::size_t n = v.size();
  return n % 2 == 1 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2.0;
}

// walk_rg.py:27-34 Level: the costs of the last kLevelWindow matched rows, and the threshold a new cost must not exceed.
class Level {
 public:
  void add(double x) {
    values_.push_back(x);
    if (values_.size() > static_cast<std::size_t>(limits::kLevelWindow)) values_.pop_front();
  }
  bool ok(double x) const {
    const std::size_t n = values_.size();
    if (n == 0) return true;
    const std::vector<double> a(values_.begin(), values_.end());
    const double med = median(a);
    double thr = limits::kLevelFewFactor * med;  // walk_rg.py:33: 2.0*median while fewer than 8 matched rows
    if (n >= static_cast<std::size_t>(limits::kLevelFewCount)) {
      std::vector<double> dev(n);
      for (std::size_t i = 0; i < n; ++i) dev[i] = std::fabs(a[i] - med);
      // walk_rg.py:33: max(1.3*median, median + 3*1.4826*MAD)
      thr = std::max(limits::kLevelFloor * med, med + limits::kLevelMadSigmas * limits::kMadScale * median(dev));
    }
    return x <= thr;
  }

 private:
  std::deque<double> values_;
};

// One candidate of a walk window: a slot and its table cost.
struct Rep {
  int p = 0;
  double c = 0;
};

// walk3_rg.py:31-40 info_at(): one rep per AI picture in the window p0-2 .. p0+2.
struct Info {
  std::vector<Rep> reps;   // slot order
  int best = 0;            // darkest rep; ties by distance to p0, then slot
  int second = -1;         // next rep, -1 when there is none
  double bestCost = 0;
  double ratio = 1.0;      // bestCost / max(second cost, 1e-9); 1 when there is no second rep
  const Rep* find(int p) const {
    for (const Rep& r : reps) {
      if (r.p == p) return &r;
    }
    return nullptr;
  }
};

// Result of keep(), slip() or drift(): ok decides, p is the slot, stat is the cost the level takes.
struct Verdict {
  bool ok = false;
  int p = -1;
  double stat = 0;
};

// The candidate table of one walk with its own Level (walk3_rg.py:21-29 Scal, walk_rg.py:36-88 Shot and ScalarMethod).
class Scorer {
 public:
  Scorer(const cv::Mat& cost, const std::vector<int>& uid, int offset)
      : cost_(cost), uid_(uid), lp_(static_cast<int>(uid.size())), offset_(offset) {}

  Level lv;  // walk_rg.py:64 (fresh per walk)

  int home(int t) const { return t - offset_; }

  // walk_rg.py:56-57 valid(): slot inside 0..Lp-1, column inside the table, cost not NaN.
  bool valid(int t, int p) const {
    const int k = p - home(t) + kSlotRange;
    if (p < 0 || p >= lp_ || k < 0 || k >= kColumns) return false;
    return !std::isnan(cost_.at<float>(t, k));
  }

  // The table cost as double (float32 in the table, double before any arithmetic). Only for valid slots.
  double cost(int t, int p) const { return static_cast<double>(cost_.at<float>(t, p - home(t) + kSlotRange)); }

  // walk_rg.py:58-59 window and walk3_rg.py:31-40 info_at(). Empty when no slot of the window is valid.
  std::optional<Info> info(int t, int p0) const;

  // walk_rg.py:74-79 keep().
  std::optional<Verdict> keep(int t, int p0) const;

  // walk_rg.py:80-88 slip().
  std::optional<Verdict> slip(int t, int p0) const;

  // walk3_rg.py:41-55 drift(): the MOVE rule.
  std::optional<Verdict> drift(int t, int p0, double margin) const;

 private:
  // walk3_rg.py:25-29 group(): the run of slots that show the same picture, over the whole table.
  std::pair<int, int> group(int p) const;

  const cv::Mat& cost_;
  const std::vector<int>& uid_;
  int lp_;
  int offset_;
};

std::optional<Info> Scorer::info(int t, int p0) const {
  // walk_rg.py:58-59: the valid slots p0-2 .. p0+2, ascending.
  std::vector<int> win;
  for (int p = p0 - kWindowHalf; p <= p0 + kWindowHalf; ++p) {
    if (valid(t, p)) win.push_back(p);
  }
  if (win.empty()) return std::nullopt;

  // walk3_rg.py:33-35: slots grouped by picture; the rep of a picture is p0 when p0 is in it, else the nearest slot, then the lower.
  std::vector<int> pictureIds;
  std::vector<std::vector<int>> pictures;
  for (int p : win) {
    const int u = uid_[p];
    const auto it = std::find(pictureIds.begin(), pictureIds.end(), u);
    if (it == pictureIds.end()) {
      pictureIds.push_back(u);
      pictures.push_back({p});
    } else {
      pictures[static_cast<std::size_t>(it - pictureIds.begin())].push_back(p);
    }
  }
  std::vector<int> repSlots;
  for (const std::vector<int>& ps : pictures) {
    if (std::find(ps.begin(), ps.end(), p0) != ps.end()) {
      repSlots.push_back(p0);
    } else {
      repSlots.push_back(*std::min_element(ps.begin(), ps.end(), [p0](int a, int b) {
        const int da = std::abs(a - p0);
        const int db = std::abs(b - p0);
        return da != db ? da < db : a < b;
      }));
    }
  }
  std::sort(repSlots.begin(), repSlots.end());  // walk3_rg.py:35 sorted()

  Info result;
  for (int p : repSlots) result.reps.push_back(Rep{p, cost(t, p)});

  // walk3_rg.py:37: sorted by (cost, distance to p0); equal keys keep the slot order.
  std::vector<Rep> order = result.reps;
  std::stable_sort(order.begin(), order.end(), [p0](const Rep& a, const Rep& b) {
    if (a.c != b.c) return a.c < b.c;
    return std::abs(a.p - p0) < std::abs(b.p - p0);
  });
  result.best = order[0].p;
  result.bestCost = order[0].c;
  if (order.size() > 1) {
    result.second = order[1].p;
    result.ratio = order[0].c / std::max(order[1].c, kRatioGuard);  // walk3_rg.py:39
  }
  return result;
}

std::optional<Verdict> Scorer::keep(int t, int p0) const {
  const std::optional<Info> e = info(t, p0);
  if (!e) return std::nullopt;
  const Rep* own = e->find(p0);
  if (own == nullptr) return std::nullopt;  // walk_rg.py:76: p0 is not a rep of the window
  const double c0 = own->c;
  // walk_rg.py:78: within (1 + kappa) of the window's best plus the absolute guard, and the level test.
  const bool ok = (c0 <= (1.0 + kKappa) * e->bestCost + kEps) && lv.ok(c0);
  return Verdict{ok, p0, c0};
}

std::optional<Verdict> Scorer::slip(int t, int p0) const {
  const std::optional<Info> e = info(t, p0);
  if (!e) return std::nullopt;
  const int b = e->best;
  if (b == p0 || e->second < 0) return std::nullopt;  // walk_rg.py:84
  const bool ok = (e->ratio <= kRho) && lv.ok(e->bestCost);  // walk_rg.py:85
  return Verdict{ok, b, e->bestCost};
}

std::optional<Verdict> Scorer::drift(int t, int p0, double margin) const {
  const std::optional<Info> e = info(t, p0);
  if (!e || e->find(p0) == nullptr) return std::nullopt;  // walk3_rg.py:43-44
  const int b = e->best;
  if (uid_[b] == uid_[p0]) return std::nullopt;  // walk3_rg.py:46: the darkest is the same picture
  const double cb = e->bestCost;

  // walk3_rg.py:47-49: the darkest must be clearly below the others, by the margin and the absolute guard.
  bool anyOther = false;
  double minOther = 0.0;
  for (const Rep& r : e->reps) {
    if (r.p == b) continue;
    if (!anyOther || r.c < minOther) minOther = r.c;
    anyOther = true;
  }
  if (!anyOther) return std::nullopt;  // walk3_rg.py:48
  if (!(cb < (1.0 - margin) * minOther - kEps)) return std::nullopt;

  // walk3_rg.py:50-53: a real minimum in candidate space: the slots just outside its picture run cost more (one must exist).
  const std::pair<int, int> run = group(b);
  bool haveNeighbour = false;
  bool allHigher = true;
  for (int q : {run.first - 1, run.second + 1}) {
    if (q < 0 || q >= lp_ || !valid(t, q)) continue;
    haveNeighbour = true;
    if (!(cost(t, q) > cb)) allHigher = false;
  }
  if (!haveNeighbour || !allHigher) return std::nullopt;

  if (!lv.ok(cb)) return std::nullopt;  // walk3_rg.py:54
  return Verdict{true, b, cb};
}

std::pair<int, int> Scorer::group(int p) const {
  const int u = uid_[p];
  int lo = p;
  while (lo - 1 >= 0 && uid_[lo - 1] == u) --lo;
  int hi = p;
  while (hi + 1 < lp_ && uid_[hi + 1] == u) ++hi;
  return {lo, hi};
}

// dec[t] of walk3_rg.py: a slot, NOAI, or None (flagged or cut).
enum class DecKind : std::uint8_t { None, NoAi, Slot };
struct Dec {
  DecKind kind = DecKind::None;
  int slot = -1;
};

// log[t] of walk3_rg.py: the action and the script's centre. centre -1 = none.
struct Logged {
  FirstAction action = FirstAction::Frozen;
  int centre = -1;
};

struct WalkResult {
  std::vector<Dec> dec;
  std::vector<Logged> log;
};

// walk3_rg.py:57-89 walk(), with the look back of walk_rg.py:151-162. `move` = the MOVE rule is on (the final walk, with margin).
// Each walk starts with an empty Level (Scorer).
WalkResult walk(const cv::Mat& cost, const std::vector<int>& uid, int offset, const std::vector<int>& real, int plateRows, bool move,
                double margin) {
  Scorer sc(cost, uid, offset);
  const int lp = static_cast<int>(uid.size());
  WalkResult out;
  out.dec.assign(static_cast<std::size_t>(plateRows), Dec{});
  out.log.assign(static_cast<std::size_t>(plateRows), Logged{});
  int s = 0;  // current shift, in slots from the home slot

  auto put = [&](int t, Dec d, FirstAction a, int centre) {
    out.dec[t] = d;
    out.log[t] = Logged{a, centre};
  };

  // walk3_rg.py:63-77 shift_to(): the new shift is taken by row t, then rows i-1 .. 0 are looked at again.
  auto shiftTo = [&](std::size_t i, int t, const Verdict& v, FirstAction action) {
    const int sOld = s;
    const int sNew = v.p - sc.home(t);  // walk3_rg.py:65 (r['p'] - t)
    put(t, Dec{DecKind::Slot, v.p}, action, v.p);
    sc.lv.add(v.stat);  // walk3_rg.py:65: the level takes the new value before the look back; BACK-NEW adds nothing
    s = sNew;
    for (std::size_t j = i; j-- > 0;) {  // walk3_rg.py:66: range(i-1, -1, -1)
      const int u = real[j];
      const int hu = sc.home(u);
      const Dec d = out.dec[u];
      if (d.kind == DecKind::None) {  // walk3_rg.py:68: flagged or cut earlier, only the new shift can rescue it
        const std::optional<Verdict> rn = sc.keep(u, hu + sNew);
        if (rn && rn->ok) put(u, Dec{DecKind::Slot, hu + sNew}, FirstAction::BackNew, hu + sNew);
        continue;
      }
      // walk3_rg.py:72: mo is True when dec[u] is the old shift. A NOAI row is never equal, so keep() is asked.
      bool mo = d.kind == DecKind::Slot && d.slot == hu + sOld;
      if (!mo) {
        const std::optional<Verdict> q = sc.keep(u, hu + sOld);
        mo = q.has_value() && q->ok;
      }
      const std::optional<Verdict> rn = sc.keep(u, hu + sNew);  // walk3_rg.py:73
      const bool mn = rn.has_value() && rn->ok;
      if (mn && mo) continue;  // ambiguous: keep as is, look further back
      if (mn) {
        put(u, Dec{DecKind::Slot, hu + sNew}, FirstAction::BackNew, hu + sNew);
        continue;
      }
      if (mo) break;  // settled on the old shift
      put(u, Dec{}, FirstAction::BackCut, hu + sOld);  // matches neither: cut, flagged
    }
  };

  for (std::size_t i = 0; i < real.size(); ++i) {  // walk3_rg.py:78
    const int t = real[i];
    const int p0 = sc.home(t) + s;  // walk3_rg.py:79
    if (p0 >= lp || p0 < 0) {       // walk3_rg.py:80
      put(t, Dec{DecKind::NoAi, -1}, FirstAction::NoAiFrame, -1);
      continue;
    }
    if (move) {  // walk3_rg.py:81-83
      if (const std::optional<Verdict> dr = sc.drift(t, p0, margin)) {
        shiftTo(i, t, *dr, FirstAction::Move);
        continue;
      }
    }
    const std::optional<Verdict> r = sc.keep(t, p0);  // walk3_rg.py:84-85
    if (r && r->ok) {
      put(t, Dec{DecKind::Slot, p0}, FirstAction::Keep, p0);
      sc.lv.add(r->stat);
      continue;
    }
    const std::optional<Verdict> sl = sc.slip(t, p0);  // walk3_rg.py:86-87
    if (sl && sl->ok) {
      shiftTo(i, t, *sl, FirstAction::Slip);
      continue;
    }
    put(t, Dec{}, FirstAction::Flag, p0);  // walk3_rg.py:88
  }
  return out;
}

// walk3_rg.py:99-102: relative second difference |c1 - (c0 + c2)/2| / max(c1, 1e-6) over triples of consecutive real rows that sit
// on one shift.
std::vector<double> triples(const Scorer& sc, const std::vector<Dec>& dec, const std::vector<char>& isReal, int plateRows) {
  std::vector<double> r;
  for (int t = 1; t < plateRows - 1; ++t) {  // walk3_rg.py:95
    if (!isReal[t - 1] || !isReal[t] || !isReal[t + 1]) continue;
    const Dec a = dec[t - 1];
    const Dec b = dec[t];
    const Dec c = dec[t + 1];
    if (a.kind != DecKind::Slot || b.kind != DecKind::Slot || c.kind != DecKind::Slot) continue;
    if (!(a.slot - sc.home(t - 1) == b.slot - sc.home(t) && b.slot - sc.home(t) == c.slot - sc.home(t + 1))) continue;
    if (!(sc.valid(t - 1, a.slot) && sc.valid(t, b.slot) && sc.valid(t + 1, c.slot))) continue;
    const double c0 = sc.cost(t - 1, a.slot);
    const double c1 = sc.cost(t, b.slot);
    const double c2 = sc.cost(t + 1, c.slot);
    r.push_back(std::fabs(c1 - (c0 + c2) / 2.0) / std::max(c1, kMarginGuard));
  }
  return r;
}

// walk3_rg.py:91-107 noise_margin(): margin = kMarginMult x median of the triples of the plain walk; fewer than kMarginMinTriples:
// the same over shift 0 (dec[t] = home slot); none: 0.
double noiseMargin(const cv::Mat& cost, const std::vector<int>& uid, int offset, const std::vector<int>& real,
                   const std::vector<char>& isReal, int plateRows, const WalkResult& plain) {
  const Scorer sc(cost, uid, offset);
  std::vector<double> r = triples(sc, plain.dec, isReal, plateRows);
  if (r.size() < static_cast<std::size_t>(kMarginMinTriples)) {  // walk3_rg.py:104-105
    std::vector<Dec> shift0(static_cast<std::size_t>(plateRows));
    for (int t : real) shift0[t] = Dec{DecKind::Slot, sc.home(t)};
    r = triples(sc, shift0, isReal, plateRows);
  }
  const double med = r.empty() ? 0.0 : median(r);  // walk3_rg.py:106
  return kMarginMult * med;                        // walk3_rg.py:107
}

// prep_rg.py:92-100 for one picture pair: mean over the region of |gT - gA|, the sum in double. The caller stores it as float32.
float regionCost(const cv::Mat& gT, const cv::Mat& gA, const cv::Mat& region, const cv::Rect& box, double rsum) {
  double acc = 0.0;
  for (int y = box.y; y < box.y + box.height; ++y) {
    const float* g1 = gT.ptr<float>(y);
    const float* g2 = gA.ptr<float>(y);
    const std::uint8_t* m = region.ptr<std::uint8_t>(y);
    for (int x = box.x; x < box.x + box.width; ++x) {
      if (m[x] != 0) acc += std::fabs(g1[x] - g2[x]);  // prep_rg.py:99: absdiff; dpad *= regpad (outside the region is 0)
    }
  }
  return static_cast<float>(acc / rsum);  // prep_rg.py:100: dpad.sum() / rsum
}

// Region and cost of one plate row (prep_rg.py:41-51, :75-77, :92-100). Writes the row's entries of `cost`; frozen rows stay NaN.
void scoreRow(const Frames& frames, int t, int plateRows, const std::vector<int>& fmap, int offset, const FirstPassInput& input,
              cv::Mat& cost) {
  if (frames.frozen(t)) return;  // frozen rows need no cost
  const int lp = static_cast<int>(fmap.size());
  const int h = t - offset;
  const cv::Mat plate = frames.plate(t);
  const int H = plate.rows;
  const int W = plate.cols;

  // Candidate files of this row: the non-raw files of the slots h-kSlotRange .. h+kSlotRange inside the table.
  std::vector<int> files;
  for (int p = h - kSlotRange; p <= h + kSlotRange; ++p) {
    if (p < 0 || p >= lp) continue;
    const int f = fmap[p];
    if (frames.rawFile(f)) continue;  // walk_rg.py:43-48: raw files are never candidates
    if (std::find(files.begin(), files.end(), f) == files.end()) files.push_back(f);
  }

  // Valid pixels of the row: plateValid(t) AND aiValid(f) of every candidate file (plan M2 step 2).
  cv::Mat valid = frames.plateValid(t).clone();
  for (int f : files) cv::bitwise_and(valid, frames.aiValid(f), valid);
  if (cv::countNonZero(valid) == 0) perf::refuse("The two videos do not overlap in the picture.");

  // prep_rg.py:42-45: pixels where the plate changes between t-1 and t+1 (ends clamped), Gaussian sigma 2 of the max-channel
  // difference, above kMotionThreshold, dilated by the ellipse of motionDilateSize(H).
  const cv::Mat diff = maxChannelDiff(frames.plate(std::max(t - 1, 0)), frames.plate(std::min(t + 1, plateRows - 1)));
  cv::Mat diffF;
  diff.convertTo(diffF, CV_32FC1);
  cv::Mat blurred;
  cv::GaussianBlur(diffF, blurred, cv::Size(0, 0), limits::kMotionBlurSigma);
  cv::Mat motion;
  cv::compare(blurred, cv::Scalar(static_cast<double>(kMotionThreshold)), motion, cv::CMP_GT);
  const int dilate = limits::motionDilateSize(H);
  const cv::Mat kernel = cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(dilate, dilate));
  cv::Mat region;
  cv::dilate(motion, region, kernel);

  // prep_rg.py:46-49 (M2b rule 2, D3): motion AND the limit, kept when at least kMotionMinPixels remain. Empty limit = no limit.
  if (input.area) {
    const cv::Mat limit = input.area(t);
    if (!limit.empty()) {
      cv::Mat inside;
      cv::compare(limit, cv::Scalar(0), inside, cv::CMP_NE);  // non-zero = inside
      cv::Mat q;
      cv::bitwise_and(region, inside, q);
      if (cv::countNonZero(q) >= kMotionMinPixels) region = q;
    }
  }
  // prep_rg.py:50: a motion region under kMotionMinPixels is the whole canvas.
  if (cv::countNonZero(region) < kMotionMinPixels) region = cv::Mat(H, W, CV_8UC1, cv::Scalar(255));

  // prep_rg.py:75-77: AND with the valid pixels; fewer than kMotionMinPixels left = the valid pixels alone.
  cv::Mat use;
  cv::bitwise_and(region, valid, use);
  if (cv::countNonZero(use) < kMotionMinPixels) use = valid;

  // prep_rg.py:78 bounding box of the region, prep_rg.py:92 rsum (the region pixel count, exact).
  cv::Mat usePoints;
  cv::findNonZero(use, usePoints);
  const cv::Rect box = cv::boundingRect(usePoints);
  const double rsum = static_cast<double>(cv::countNonZero(use));

  // prep_rg.py:94-100: B of every slot of the row. One calculation per file; the slots that show the same file share it.
  const cv::Mat gT = frames.plateGradient(t);
  std::vector<std::pair<int, float>> done;
  for (int p = h - kSlotRange; p <= h + kSlotRange; ++p) {
    if (p < 0 || p >= lp) continue;
    const int f = fmap[p];
    if (frames.rawFile(f)) continue;  // walk_rg.py:43-48: a raw file stays NaN
    float value = 0.0f;
    bool found = false;
    for (const std::pair<int, float>& d : done) {
      if (d.first == f) {
        value = d.second;
        found = true;
        break;
      }
    }
    if (!found) {
      value = regionCost(gT, frames.aiGradient(f), use, box, rsum);
      done.emplace_back(f, value);
    }
    cost.at<float>(t, p - h + kSlotRange) = value;
  }
}

}  // namespace

FirstPassResult runFirstPass(const Frames& frames, int plateRows, int aiFiles, const FirstPassInput& input, RowPool& pool) {
  // prep_rg.py:137: slots at plate rate. Lp = ceil(aiFiles / r - guard); fmap[p] = floor(p*r + guard), never above aiFiles-1.
  const double r = input.filesPerRow;
  FirstPassResult res;
  res.slotOffset = input.slotOffset;
  const int lp = static_cast<int>(std::ceil(aiFiles / r - limits::kRateGuard));
  res.fileOfSlot.resize(static_cast<std::size_t>(lp));
  for (int p = 0; p < lp; ++p) {
    res.fileOfSlot[static_cast<std::size_t>(p)] =
        std::min(static_cast<int>(std::floor(p * r + limits::kRateGuard)), aiFiles - 1);
  }

  // Cost table: NaN everywhere; the rows that have a cost are written by scoreRow.
  res.cost = cv::Mat(plateRows, kColumns, CV_32FC1);
  res.cost.setTo(std::numeric_limits<float>::quiet_NaN());
  beginStage(input.hooks);
  StepTicker ticker(StepSpan{input.hooks, 0.0, 1.0}, plateRows);
  pool.parallelFor(plateRows, [&](int t, int /*worker*/) {
    scoreRow(frames, t, plateRows, res.fileOfSlot, input.slotOffset, input, res.cost);
    // Plan D12: offer the row's home-slot file as the live picture (never read back by the analysis).
    if (input.hooks && input.hooks->look && !frames.frozen(t)) {
      const int home = t - input.slotOffset;
      if (home >= 0 && home < lp) input.hooks->look->offer(frames, t, res.fileOfSlot[static_cast<std::size_t>(home)]);
    }
    ticker.tick();
  });
  ticker.finish();

  // walk3_rg.py:131: uid, the picture of every slot (groupOfFile of the slot's file).
  std::vector<int> uid(res.fileOfSlot.size());
  for (std::size_t p = 0; p < uid.size(); ++p) uid[p] = frames.groupOfFile(res.fileOfSlot[p]);
  const std::vector<int>& real = frames.realRows();
  std::vector<char> isReal(static_cast<std::size_t>(plateRows), 0);
  for (int t : real) isReal[static_cast<std::size_t>(t)] = 1;

  // walk3_rg.py:133-139: the plain walk (no MOVE rule) gives the margin; the final walk with it is the result.
  const WalkResult plain = walk(res.cost, uid, input.slotOffset, real, plateRows, false, 0.0);
  res.margin = noiseMargin(res.cost, uid, input.slotOffset, real, isReal, plateRows, plain);
  const WalkResult fin = walk(res.cost, uid, input.slotOffset, real, plateRows, true, res.margin);

  // Labels. Frozen rows keep the default (Frozen, no slot, no file, no centre).
  res.rows.assign(static_cast<std::size_t>(plateRows), FirstRow{});
  for (int t = 0; t < plateRows; ++t) {
    if (!isReal[static_cast<std::size_t>(t)]) continue;
    FirstRow& row = res.rows[static_cast<std::size_t>(t)];
    row.action = fin.log[t].action;
    row.centre = fin.log[t].centre;
    if (fin.dec[t].kind == DecKind::Slot) {
      row.slot = fin.dec[t].slot;
      row.file = res.fileOfSlot[static_cast<std::size_t>(row.slot)];
    }
  }
  return res;
}

// p3_final.py:17-18: the smallest finite cost of the row over the slots that show this file.
double FirstPassResult::edge(int row, int file) const {
  const int h = row - slotOffset;
  const int lp = static_cast<int>(fileOfSlot.size());
  bool found = false;
  double best = 0.0;
  for (int i = 0; i < kColumns; ++i) {
    const int p = h + i - kSlotRange;
    if (p < 0 || p >= lp || fileOfSlot[static_cast<std::size_t>(p)] != file) continue;
    const float c = cost.at<float>(row, i);
    if (!std::isfinite(c)) continue;
    if (!found || static_cast<double>(c) < best) best = static_cast<double>(c);
    found = true;
  }
  return found ? best : limits::kNoEdgeValue;
}

// person_area.py:16-18, kind 'wide': each box grown by kPersonBoxGrow x its height, both corners included, truncated to int.
cv::Mat personArea(const std::vector<PersonBox>& boxes, cv::Size canvas) {
  if (boxes.empty()) return cv::Mat();
  cv::Mat mask = cv::Mat::zeros(canvas, CV_8UC1);
  for (const PersonBox& b : boxes) {
    const double h = std::max(b.y1 - b.y0, 1.0);  // person_area.py:16 h = max(hi-lo, 1)
    const double e = limits::kPersonBoxGrow * h;   // person_area.py:17
    const int x0 = static_cast<int>(std::max(b.x0 - e, 0.0));
    const int y0 = static_cast<int>(std::max(b.y0 - e, 0.0));
    const int x1 = static_cast<int>(std::min(b.x1 + e, static_cast<double>(canvas.width - 1)));
    const int y1 = static_cast<int>(std::min(b.y1 + e, static_cast<double>(canvas.height - 1)));
    cv::rectangle(mask, cv::Point(x0, y0), cv::Point(x1, y1), cv::Scalar(255), cv::FILLED);
  }
  return mask;
}

bool bodyVisibleEnough(int realRowsWithBody, int realRows) {
  return realRows > 0 && static_cast<double>(realRowsWithBody) >= limits::kBodyVisibleShare * static_cast<double>(realRows);
}

}  // namespace shiftloom::ma::twopass
