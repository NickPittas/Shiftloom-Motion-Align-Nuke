// Frames.cpp: stage M1 of the MA2 two-pass method (plan r4 M1, D13). Interface and threading rules in Frames.h.
// Script paths are relative to ma2-precision-test/results-ref/scripts.
#include "engine/twopass/Frames.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <list>
#include <map>
#include <new>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>

#include <opencv2/imgproc.hpp>
#include <opencv2/video.hpp>

#include "engine/twopass/Limits.h"

namespace shiftloom::ma::twopass {
namespace {

namespace lim = limits;

// Wait step of every blocked call on the calling thread (the pump cadence of plan D12).
constexpr std::chrono::milliseconds kStep{30};
// Pictures that may wait for placement per pool thread: a backlog bound of this object, not a method constant.
constexpr int kPicturesPerThread = 2;
// Corners of a clip polygon: perf::ClipPoly holds at most eight (Mode.h); fewer than three is no polygon.
constexpr int kClipMinPoints = 3;
constexpr int kClipMaxPoints = 8;
// Tolerance of the clip sign test; the same value as Dispatch.cpp insideConvex.
constexpr double kClipTolerance = 1e-9;
constexpr const char* kNoMemory = "Not enough memory for this analysis.";

// A memory failure at a public entry point becomes perf::broke (plan Appendix note on std::bad_alloc).
template <class F>
auto guardMemory(F&& f) -> decltype(f()) {
  try {
    return f();
  } catch (const std::bad_alloc&) {
    perf::broke(kNoMemory);
  } catch (const cv::Exception& e) {
    if (e.code == cv::Error::StsNoMem) perf::broke(kNoMemory);
    throw;
  }
}

// ---- Per-picture maths ---------------------------------------------------------------------------------------------------

// Clip polygon: sign test of the convex polygon, the same rule as Dispatch.cpp insideConvex. A pixel centre counts when it
// lies inside or on the boundary (positive and negative cross products never both occur).
bool clipHasArea(const perf::ClipPoly& clip) {
  const int n = clip.n;
  double area2 = 0;
  for (int i = 0; i < n; ++i) {
    const int j = (i + 1) % n;
    area2 += clip.x[i] * clip.y[j] - clip.x[j] * clip.y[i];
  }
  return std::fabs(area2) > kClipTolerance;
}

bool insideClip(const perf::ClipPoly& clip, double x, double y) {
  const int n = clip.n;
  bool positive = false, negative = false;
  for (int i = 0; i < n; ++i) {
    const int j = (i + 1) % n;
    const double cross = (clip.x[j] - clip.x[i]) * (y - clip.y[i]) - (clip.y[j] - clip.y[i]) * (x - clip.x[i]);
    if (cross > kClipTolerance) positive = true;
    if (cross < -kClipTolerance) negative = true;
    if (positive && negative) return false;
  }
  return true;
}

}  // namespace

// ---- RowPool -----------------------------------------------------------------------------------------------------------------

RowPool::RowPool(perf::CancelFn cancel, int threads) : cancel_(std::move(cancel)) {
  // OpenCV's own threads stay at one while the pool lives; the old count returns after the workers are joined.
  savedCvThreads_ = cv::getNumThreads();
  cv::setNumThreads(1);
  int count = threads;
  if (count <= 0) {
    const unsigned hardware = std::thread::hardware_concurrency();
    count = std::max(1, std::min(lim::kRowWorkerLimit, static_cast<int>(hardware * 3 / 4)));
  }
  try {
    workers_.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) workers_.emplace_back([this, i] { workerLoop(i); });
  } catch (...) {
    join();
    cv::setNumThreads(savedCvThreads_);
    throw;
  }
}

RowPool::~RowPool() {
  join();
  cv::setNumThreads(savedCvThreads_);
}

void RowPool::join() {
  {
    std::lock_guard<std::mutex> lk(m_);
    stop_ = true;
  }
  workCv_.notify_all();
  for (std::thread& w : workers_) {
    if (w.joinable()) w.join();
  }
}

void RowPool::checkNotWorker(const char* what) const {
  const std::thread::id self = std::this_thread::get_id();
  for (const std::thread& w : workers_) {
    if (w.get_id() == self) throw std::logic_error(std::string(what) + " must not be called from a row worker");
  }
}

bool RowPool::stopped() const { return error_ != nullptr || perf::isCancelled(cancel_); }

// Under m_: the next item of a parallelFor batch, else the next submitted job. Nothing is taken after a failure or cancel.
bool RowPool::take(Item& item) {
  if (stop_ || stopped()) return false;
  for (Batch* b : batches_) {
    if (b->next < b->n) {
      item.batch = b;
      item.index = b->next++;
      ++b->running;
      ++running_;
      return true;
    }
  }
  if (jobs_.empty()) return false;
  item.job = std::move(jobs_.front());
  jobs_.pop_front();
  ++running_;
  return true;
}

void RowPool::workerLoop(int worker) {
  std::unique_lock<std::mutex> lk(m_);
  for (;;) {
    Item item;
    while (!take(item)) {
      if (stop_) return;
      workCv_.wait_for(lk, kStep);
    }
    lk.unlock();
    std::exception_ptr failure;
    try {
      if (item.batch != nullptr) {
        (*item.batch->fn)(item.index, worker);
      } else {
        item.job(worker);
      }
    } catch (...) {
      failure = std::current_exception();
    }
    lk.lock();
    if (failure && !error_) error_ = failure;
    --running_;
    if (item.batch != nullptr) --item.batch->running;
    idleCv_.notify_all();
  }
}

// Calling thread, under lk: waits until done() holds. Between wait steps the pump runs without the lock; a pump failure
// counts as a failure of the pool, so no new work starts and the caller rethrows it once the running items ended.
void RowPool::waitIdle(std::unique_lock<std::mutex>& lk, const std::function<bool()>& done) {
  auto next = std::chrono::steady_clock::now() + kStep;
  while (!done()) {
    if (idleCv_.wait_until(lk, next) == std::cv_status::no_timeout) continue;
    lk.unlock();
    std::exception_ptr pumpFailure;
    if (pump_) {
      try {
        pump_();
      } catch (...) {
        pumpFailure = std::current_exception();
      }
    }
    lk.lock();
    if (pumpFailure && !error_) error_ = pumpFailure;
    next = std::chrono::steady_clock::now() + kStep;
  }
}

void RowPool::parallelFor(int n, const std::function<void(int, int)>& fn) {
  checkNotWorker("RowPool::parallelFor");
  if (n <= 0) return;
  Batch batch;
  batch.n = n;
  batch.fn = &fn;
  std::unique_lock<std::mutex> lk(m_);
  batches_.push_back(&batch);
  workCv_.notify_all();
  waitIdle(lk, [&batch, this] { return batch.running == 0 && (batch.next >= batch.n || stopped()); });
  batches_.erase(std::find(batches_.begin(), batches_.end(), &batch));
  if (error_) std::rethrow_exception(error_);
  if (batch.next < batch.n) perf::cancelledError();
}

void RowPool::submit(std::function<void(int)> job) {
  std::lock_guard<std::mutex> lk(m_);
  if (stop_ || error_) return;
  jobs_.push_back(std::move(job));
  workCv_.notify_one();
}

void RowPool::drain() {
  checkNotWorker("RowPool::drain");
  std::unique_lock<std::mutex> lk(m_);
  waitIdle(lk, [this] { return running_ == 0 && (jobs_.empty() || stopped()); });
  if (error_) std::rethrow_exception(error_);
  if (!jobs_.empty()) perf::cancelledError();
}

void RowPool::poll() {
  if (pump_) pump_();
  perf::checkCancel(cancel_);
  std::lock_guard<std::mutex> lk(m_);
  if (error_) std::rethrow_exception(error_);
}

// ---- Free functions ----------------------------------------------------------------------------------------------------------

// perf::Affine2 maps pixel centres (x + 0.5); cv::warpAffine uses pixel indices. ma2lib.py:45 place_matrix has the same
// 0.5 * (s - 1) term: tx' = tx + 0.5 (a + b - 1), ty' = ty + 0.5 (c + d - 1).
cv::Mat indexMatrix(const perf::Affine2& m) {
  cv::Mat out(2, 3, CV_64FC1);
  out.at<double>(0, 0) = m.a;
  out.at<double>(0, 1) = m.b;
  out.at<double>(0, 2) = m.tx + lim::kAeCentreOffset * (m.a + m.b - 1.0);
  out.at<double>(1, 0) = m.c;
  out.at<double>(1, 1) = m.d;
  out.at<double>(1, 2) = m.ty + lim::kAeCentreOffset * (m.c + m.d - 1.0);
  return out;
}

// ma2lib.py:50-56 (place_ai) and prep_rg.py:138-140: identity with the same size and no clip keeps the picture and marks
// every pixel valid. Otherwise cubic warp with a constant border of 0; validity is a warped plane of kValidPlane (linear,
// constant 0 border) that reaches kValidMin, and the clip polygon when it has corners.
void place(const cv::Mat& rgb, const perf::Affine2& m, const perf::ClipPoly& clip, cv::Size size, cv::Mat& outRgb,
           cv::Mat& outValid) {
  const cv::Mat M = indexMatrix(m);
  const bool identity = M.at<double>(0, 0) == 1.0 && M.at<double>(0, 1) == 0.0 && M.at<double>(0, 2) == 0.0 &&
                        M.at<double>(1, 0) == 0.0 && M.at<double>(1, 1) == 1.0 && M.at<double>(1, 2) == 0.0;
  if (identity && clip.n == 0 && rgb.size() == size) {
    outRgb = rgb;
    outValid = cv::Mat(size, CV_8UC1, cv::Scalar(lim::kValidPlane));
    return;
  }
  cv::warpAffine(rgb, outRgb, M, size, cv::INTER_CUBIC, cv::BORDER_CONSTANT, cv::Scalar());
  const cv::Mat plane(rgb.rows, rgb.cols, CV_8UC1, cv::Scalar(lim::kValidPlane));
  cv::Mat warpedPlane;
  cv::warpAffine(plane, warpedPlane, M, size, cv::INTER_LINEAR, cv::BORDER_CONSTANT, cv::Scalar());
  // Integer values: ">= kValidMin" is "> kValidMin - 1".
  cv::threshold(warpedPlane, outValid, lim::kValidMin - 1, lim::kValidPlane, cv::THRESH_BINARY);
  if (clip.n == 0) return;
  if (!clipHasArea(clip)) {
    // A zero-area clip is AE's fully clipped layer: nothing shows (as Dispatch.cpp insideConvex).
    outValid.setTo(cv::Scalar(0));
    return;
  }
  for (int y = 0; y < size.height; ++y) {
    std::uint8_t* row = outValid.ptr<std::uint8_t>(y);
    for (int x = 0; x < size.width; ++x) {
      if (!insideClip(clip, x + lim::kAeCentreOffset, y + lim::kAeCentreOffset)) row[x] = 0;
    }
  }
}

// frz_all.py:5 and ai_dup.py:3 read cv2 luma; r3lib.py:10 uses cv2.cvtColor(RGB2GRAY) too.
cv::Mat grey(const cv::Mat& rgb) {
  cv::Mat out;
  cv::cvtColor(rgb, out, cv::COLOR_RGB2GRAY);
  return out;
}

// prep_rg.py:19-24: float32 luma r*wr + g*wg + b*wb (in this order), GaussianBlur sigma 1 with ksize (0, 0), Sobel x and y
// (CV_32F, ksize 3), sqrt(gx*gx + gy*gy) / 4.
cv::Mat edgeGradient(const cv::Mat& rgb) {
  cv::Mat luma(rgb.rows, rgb.cols, CV_32FC1);
  for (int y = 0; y < rgb.rows; ++y) {
    const std::uint8_t* src = rgb.ptr<std::uint8_t>(y);
    float* dst = luma.ptr<float>(y);
    for (int x = 0; x < rgb.cols; ++x) {
      const float r = static_cast<float>(src[3 * x]);
      const float g = static_cast<float>(src[3 * x + 1]);
      const float b = static_cast<float>(src[3 * x + 2]);
      dst[x] = r * lim::kLumaWeightR + g * lim::kLumaWeightG + b * lim::kLumaWeightB;
    }
  }
  cv::Mat blurred, gx, gy;
  cv::GaussianBlur(luma, blurred, cv::Size(0, 0), lim::kGradBlurSigma);
  cv::Sobel(blurred, gx, CV_32F, 1, 0, lim::kSobelKsize);
  cv::Sobel(blurred, gy, CV_32F, 0, 1, lim::kSobelKsize);
  cv::Mat out(rgb.rows, rgb.cols, CV_32FC1);
  for (int y = 0; y < rgb.rows; ++y) {
    const float* px = gx.ptr<float>(y);
    const float* py = gy.ptr<float>(y);
    float* dst = out.ptr<float>(y);
    for (int x = 0; x < rgb.cols; ++x) {
      dst[x] = std::sqrt(px[x] * px[x] + py[x] * py[x]) / lim::kGradDivisor;
    }
  }
  return out;
}

// frz_all.py:6 and ai_dup.py:4: absdiff, then the maximum of the three channels, 8 bit.
cv::Mat maxChannelDiff(const cv::Mat& a, const cv::Mat& b) {
  cv::Mat diff;
  cv::absdiff(a, b, diff);
  std::vector<cv::Mat> channels;
  cv::split(diff, channels);
  cv::Mat first;
  cv::max(channels[0], channels[1], first);
  cv::Mat out;
  cv::max(first, channels[2], out);
  return out;
}

// frz_all.py:6: cv2.blur 25x25 (default border) of the float32 max-channel difference, then its maximum.
double boxPeak(const cv::Mat& a, const cv::Mat& b) {
  cv::Mat diff;
  maxChannelDiff(a, b).convertTo(diff, CV_32FC1);
  cv::Mat box;
  cv::blur(diff, box, cv::Size(lim::kFrozenBoxSize, lim::kFrozenBoxSize));
  double peak = 0.0;
  cv::minMaxLoc(box, nullptr, &peak);
  return peak;
}

// r3lib.py:7-15 (pair_stats): crop to whole 16x16 blocks, float32 absolute difference, INTER_AREA to the block grid, then
// the 99th percentile with numpy's default linear rule: position (n-1) q, interpolated as numpy's _lerp.
double blockP99(const cv::Mat& greyA, const cv::Mat& greyB) {
  const int h = (greyA.rows / lim::kBlockSize) * lim::kBlockSize;
  const int w = (greyA.cols / lim::kBlockSize) * lim::kBlockSize;
  cv::Mat a, b;
  greyA(cv::Rect(0, 0, w, h)).convertTo(a, CV_32FC1);
  greyB(cv::Rect(0, 0, w, h)).convertTo(b, CV_32FC1);
  cv::Mat diff;
  cv::absdiff(a, b, diff);
  cv::Mat blocks;
  cv::resize(diff, blocks, cv::Size(w / lim::kBlockSize, h / lim::kBlockSize), 0, 0, cv::INTER_AREA);
  std::vector<float> values;
  values.reserve(static_cast<std::size_t>(blocks.rows) * static_cast<std::size_t>(blocks.cols));
  for (int y = 0; y < blocks.rows; ++y) {
    const float* row = blocks.ptr<float>(y);
    values.insert(values.end(), row, row + blocks.cols);
  }
  const std::size_t n = values.size();
  const double q = static_cast<double>(lim::kBlockPercentile) / 100.0;
  const double pos = static_cast<double>(n - 1) * q;
  const std::size_t lo = static_cast<std::size_t>(std::floor(pos));
  std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(lo), values.end());
  const double low = values[lo];
  double high = low;
  if (lo + 1 < n) high = *std::min_element(values.begin() + static_cast<std::ptrdiff_t>(lo) + 1, values.end());
  const double t = pos - static_cast<double>(lo);
  const double d = high - low;
  return t >= 0.5 ? high - d * (1.0 - t) : low + d * t;
}

// ---- Frames::Impl -----------------------------------------------------------------------------------------------------------

namespace {

enum class Layer : std::uint8_t { Plate, Ai };
enum class What : std::uint8_t { Grey, Gradient, Flow };

struct Key {
  Layer layer;
  What what;
  int a;
  int b;
  bool operator<(const Key& o) const { return std::tie(layer, what, a, b) < std::tie(o.layer, o.what, o.a, o.b); }
};

// Derived pictures with a byte budget. A slot exists while its value is computed or kept. Two callers for one missing
// entry: the first computes outside the lock, the others wait and get the same value or the same error.
class Cache {
 public:
  explicit Cache(std::size_t budget) : budget_(budget) {}

  cv::Mat get(const Key& key, const std::function<cv::Mat()>& compute) {
    std::unique_lock<std::mutex> lk(m_);
    const auto it = slots_.find(key);
    if (it != slots_.end()) {
      const std::shared_ptr<Slot> slot = it->second;
      if (slot->kept) lru_.splice(lru_.begin(), lru_, slot->pos);
      cv_.wait(lk, [&slot] { return slot->done; });
      if (slot->error) std::rethrow_exception(slot->error);
      return slot->value;
    }
    const auto slot = std::make_shared<Slot>();
    slots_.emplace(key, slot);
    lk.unlock();
    cv::Mat value;
    std::exception_ptr failure;
    try {
      value = compute();
    } catch (...) {
      failure = std::current_exception();
    }
    lk.lock();
    slot->done = true;
    // Kept only while the slot is still the one in the map (an erase during the computation drops it).
    const auto found = slots_.find(key);
    const bool present = found != slots_.end() && found->second == slot;
    if (failure) {
      slot->error = failure;
      if (present) slots_.erase(found);
      cv_.notify_all();
      std::rethrow_exception(failure);
    }
    slot->value = value;
    if (present) {
      slot->bytes = value.total() * value.elemSize();
      if (slot->bytes > budget_) {
        slots_.erase(found);
      } else {
        lru_.push_front(key);
        slot->pos = lru_.begin();
        slot->kept = true;
        used_ += slot->bytes;
        evict();
      }
    }
    cv_.notify_all();
    return value;
  }

  // Drops every entry the predicate selects (kept or still computing). The caller's Mats stay valid.
  void eraseIf(const std::function<bool(const Key&)>& drop) {
    std::lock_guard<std::mutex> lk(m_);
    for (auto it = slots_.begin(); it != slots_.end();) {
      if (!drop(it->first)) {
        ++it;
        continue;
      }
      if (it->second->kept) {
        used_ -= it->second->bytes;
        lru_.erase(it->second->pos);
      }
      it = slots_.erase(it);
    }
  }

 private:
  struct Slot {
    bool done = false;
    bool kept = false;
    cv::Mat value;
    std::size_t bytes = 0;
    std::list<Key>::iterator pos;
    std::exception_ptr error;
  };

  // m_ held: the least recently used kept entries go until the budget holds.
  void evict() {
    while (used_ > budget_ && !lru_.empty()) {
      const auto it = slots_.find(lru_.back());
      used_ -= it->second->bytes;
      it->second->kept = false;
      slots_.erase(it);
      lru_.pop_back();
    }
  }

  std::mutex m_;
  std::condition_variable cv_;
  std::size_t budget_;
  std::size_t used_ = 0;
  std::map<Key, std::shared_ptr<Slot>> slots_;
  std::list<Key> lru_;  // kept keys, most recent first
};

// Shared by the object and its jobs. A job touches the object only while it is counted in `active`; the destructor closes
// the gate and waits until none is. A job that starts after that does nothing and never reads the object.
struct Gate {
  std::mutex m;
  std::condition_variable cv;
  bool closing = false;
  int active = 0;
};

class Leave {
 public:
  explicit Leave(std::shared_ptr<Gate> g) : g_(std::move(g)) {}
  ~Leave() {
    std::lock_guard<std::mutex> lk(g_->m);
    --g_->active;
    g_->cv.notify_all();
  }
  Leave(const Leave&) = delete;
  Leave& operator=(const Leave&) = delete;

 private:
  std::shared_ptr<Gate> g_;
};

// Pictures of one role. Pair statistics sit at the later index of their pair.
struct Side {
  explicit Side(int count)
      : rgb(count), valid(count), thumb(count), added(count, '\0'), placed(count, '\0'), box(count, 0.0), p99(count, 0.0) {}
  std::vector<cv::Mat> rgb, valid, thumb;  // placed RGB, validity, 96x54 thumbnail
  std::vector<char> added, placed;
  std::vector<double> box, p99;  // box: plate and AI (frz_all.py:6); p99: AI only (r3lib.py:7-15)
  bool haveRef = false;          // the first placement of this role; later equal placements share its validity
  perf::Affine2 refM;
  perf::ClipPoly refClip;
  cv::Mat refValid;
};

bool samePlacement(const perf::Affine2& a, const perf::ClipPoly& ca, const perf::Affine2& b, const perf::ClipPoly& cb) {
  if (a.a != b.a || a.b != b.b || a.c != b.c || a.d != b.d || a.tx != b.tx || a.ty != b.ty) return false;
  if (ca.n != cb.n) return false;
  for (int i = 0; i < ca.n; ++i) {
    if (ca.x[i] != cb.x[i] || ca.y[i] != cb.y[i]) return false;
  }
  return true;
}

std::string label(Layer layer, int index) { return (layer == Layer::Plate ? "plate row " : "AI file ") + std::to_string(index); }

}  // namespace

struct Frames::Impl {
  Impl(int w, int h, int rows, int files, std::size_t cacheBytes, RowPool& p, perf::CancelFn c)
      : width(w), height(h), pool(p), cancel(std::move(c)), gate(std::make_shared<Gate>()), cache(cacheBytes),
        plate(rows), ai(files) {}

  int width, height;
  RowPool& pool;
  perf::CancelFn cancel;
  std::shared_ptr<Gate> gate;
  Cache cache;
  Side plate, ai;
  int unplaced = 0;  // pictures not yet placed; guarded by gate->m
  bool finished = false;
  std::vector<char> frozenRow;
  std::vector<int> realRowList, groupOf, firstOf, lastOf;
  std::vector<char> rawOf;
  cv::Mat validAll;  // shared all-valid validity, set by warpAi

  Side& side(Layer layer) { return layer == Layer::Plate ? plate : ai; }
  int countOf(Layer layer) { return static_cast<int>(side(layer).added.size()); }

  void requireFinished() const {
    if (!finished) perf::refuse("Frames: finish() has not been called.");
  }
  void checkIndex(Layer layer, int index) {
    const int count = countOf(layer);
    if (index < 0 || index >= count) {
      perf::refuse("Frames: " + label(layer, index) + " is outside 0.." + std::to_string(count - 1) + ".");
    }
  }
  void requireRead(Layer layer, int index) {
    requireFinished();
    checkIndex(layer, index);
  }
  void requirePicture(int picture) const {
    requireFinished();
    if (picture < 0 || picture >= static_cast<int>(firstOf.size())) {
      perf::refuse("Frames: picture " + std::to_string(picture) + " does not exist.");
    }
  }

  // Runs body on this object while the gate is open (see Gate). Never blocks.
  void post(std::function<void()> body) {
    std::shared_ptr<Gate> g = gate;
    pool.submit([g, body = std::move(body)](int) {
      {
        std::lock_guard<std::mutex> lk(g->m);
        if (g->closing) return;
        ++g->active;
      }
      Leave leave(g);
      body();
    });
  }

  // Calling thread, under lk: waits for ready(). Steps of kStep: pump and cancel check, then a rethrow of a job failure.
  void awaitLocked(std::unique_lock<std::mutex>& lk, const std::function<bool()>& ready) {
    auto next = std::chrono::steady_clock::now() + kStep;
    while (!ready()) {
      if (gate->cv.wait_until(lk, next) == std::cv_status::no_timeout) continue;
      lk.unlock();
      pool.poll();
      perf::checkCancel(cancel);
      lk.lock();
      next = std::chrono::steady_clock::now() + kStep;
    }
  }

  void addFrame(Layer layer, int index, cv::Mat rgb, const perf::Affine2& m, const perf::ClipPoly& clip) {
    checkIndex(layer, index);
    Side& s = side(layer);
    if (s.added[index] != '\0') perf::refuse("Frames: " + label(layer, index) + " was given twice.");
    if (rgb.empty() || rgb.type() != CV_8UC3) perf::refuse("Frames: pictures must be 8-bit RGB (CV_8UC3).");
    if (clip.n != 0 && (clip.n < kClipMinPoints || clip.n > kClipMaxPoints)) {
      perf::refuse("Frames: a clip polygon needs 3 to 8 points, or none.");
    }
    if (finished) perf::refuse("Frames: pictures cannot be added after finish().");
    {
      std::unique_lock<std::mutex> lk(gate->m);
      awaitLocked(lk, [this] { return unplaced < kPicturesPerThread * pool.threads(); });
      ++unplaced;
    }
    s.added[index] = '\1';
    post([this, layer, index, rgb, m, clip] { placeFrame(layer, index, rgb, m, clip); });
  }

  // Background job: placement, the gradient (cached, prep_rg.py:19-24) and the raw thumbnail (raw_all.py:3). Then the pairs
  // whose two pictures are both placed now get their pair job.
  void placeFrame(Layer layer, int index, const cv::Mat& rgb, const perf::Affine2& m, const perf::ClipPoly& clip) {
    Side& s = side(layer);
    cv::Mat placed, valid;
    place(rgb, m, clip, cv::Size(width, height), placed, valid);
    {
      std::lock_guard<std::mutex> lk(gate->m);
      if (!s.haveRef) {
        s.haveRef = true;
        s.refM = m;
        s.refClip = clip;
        s.refValid = valid;
      } else if (samePlacement(s.refM, s.refClip, m, clip)) {
        valid = s.refValid;
      }
    }
    cv::Mat thumb;
    cv::resize(placed, thumb, cv::Size(lim::kRawPlateWidth, lim::kRawPlateHeight), 0, 0, cv::INTER_AREA);
    cache.get(Key{layer, What::Gradient, index, 0}, [&placed] { return edgeGradient(placed); });
    std::vector<int> lows;
    {
      std::lock_guard<std::mutex> lk(gate->m);
      s.rgb[index] = placed;
      s.valid[index] = valid;
      s.thumb[index] = thumb;
      s.placed[index] = '\1';
      --unplaced;
      const int count = countOf(layer);
      if (index > 0 && s.placed[index - 1] != '\0') lows.push_back(index - 1);
      if (index + 1 < count && s.placed[index + 1] != '\0') lows.push_back(index);
      gate->cv.notify_all();
    }
    for (const int lo : lows) post([this, layer, lo] { pairJob(layer, lo); });
  }

  // Background job for the pair (lo, lo + 1). Plate: the box peak of the later row (frz_all.py:6); a moving pair gets its two
  // flows computed ahead (plan D13.3). AI: the duplicate statistics of the later file (r3lib.py:7-15, frz_all.py:6).
  void pairJob(Layer layer, int lo) {
    Side& s = side(layer);
    const int hi = lo + 1;
    if (layer == Layer::Plate) {
      const double box = boxPeak(s.rgb[hi], s.rgb[lo]);
      s.box[hi] = box;
      if (box >= lim::kFrozenThreshold) {
        flowOf(lo, hi);
        flowOf(hi, lo);
      }
    } else {
      s.p99[hi] = blockP99(greyOf(layer, lo), greyOf(layer, hi));
      s.box[hi] = boxPeak(s.rgb[hi], s.rgb[lo]);
    }
  }

  cv::Mat greyOf(Layer layer, int index) {
    return cache.get(Key{layer, What::Grey, index, 0}, [this, layer, index] { return grey(side(layer).rgb[index]); });
  }

  cv::Mat gradientOf(Layer layer, int index) {
    return cache.get(Key{layer, What::Gradient, index, 0},
                     [this, layer, index] { return edgeGradient(side(layer).rgb[index]); });
  }

  // n10_verify.py:726-730: DIS MEDIUM from the luma of a to the luma of b. One object per call, never shared between threads.
  cv::Mat flowOf(int a, int b) {
    return cache.get(Key{Layer::Plate, What::Flow, a, b}, [this, a, b] {
      cv::Ptr<cv::DISOpticalFlow> dis = cv::DISOpticalFlow::create(cv::DISOpticalFlow::PRESET_MEDIUM);
      cv::Mat flow;
      dis->calc(greyOf(Layer::Plate, a), greyOf(Layer::Plate, b), flow);
      return flow;
    });
  }

  void finish() {
    if (finished) perf::refuse("Frames: finish() was already called.");
    for (int t = 0; t < countOf(Layer::Plate); ++t) {
      if (!plate.added[t]) perf::refuse("Frames: " + label(Layer::Plate, t) + " has no picture.");
    }
    for (int f = 0; f < countOf(Layer::Ai); ++f) {
      if (!ai.added[f]) perf::refuse("Frames: " + label(Layer::Ai, f) + " has no picture.");
    }
    pool.drain();
    const int rows = countOf(Layer::Plate);
    const int files = countOf(Layer::Ai);

    // Cleared here so that a finish() that was cancelled part way and is retried does not keep partial lists.
    realRowList.clear();
    firstOf.clear();
    lastOf.clear();
    // frz_all.py:6-8: a plate row is a frozen copy when the box peak against the row before is below kFrozenThreshold.
    frozenRow.assign(static_cast<std::size_t>(rows), '\0');
    for (int t = 1; t < rows; ++t) frozenRow[t] = plate.box[t] < lim::kFrozenThreshold ? '\1' : '\0';
    for (int t = 0; t < rows; ++t) {
      if (frozenRow[t] == '\0') realRowList.push_back(t);
    }

    // r3lib.py:34-38 (ai_roots) with M1 (plan): a file repeats the one before when both statistics are below their limits.
    groupOf.assign(static_cast<std::size_t>(files), 0);
    for (int f = 0; f < files; ++f) {
      const bool repeats = f > 0 && ai.p99[f] < lim::kAiDuplicateThreshold && ai.box[f] < lim::kAiDuplicateBoxMax;
      if (repeats) {
        groupOf[f] = groupOf[f - 1];
        lastOf[groupOf[f]] = f;
      } else {
        groupOf[f] = static_cast<int>(firstOf.size());
        firstOf.push_back(f);
        lastOf.push_back(f);
      }
    }

    // raw_all.py:3-4: mean absolute difference over all pixels and channels of 96x54 thumbnails, smallest over the plate
    // rows, divided by the median over all files. The sums are exact integers, so the order of rows does not matter.
    const double samples = static_cast<double>(lim::kRawPlateWidth) * static_cast<double>(lim::kRawPlateHeight) * 3.0;
    std::vector<double> meanOf(static_cast<std::size_t>(files), 0.0);
    pool.parallelFor(files, [this, rows, samples, &meanOf](int f, int) {
      double best = std::numeric_limits<double>::max();
      cv::Mat d;
      for (int t = 0; t < rows; ++t) {
        cv::absdiff(plate.thumb[t], ai.thumb[f], d);
        const cv::Scalar sums = cv::sum(d);
        best = std::min(best, sums[0] + sums[1] + sums[2]);
      }
      meanOf[f] = best / samples;
    });
    std::vector<double> sorted = meanOf;
    std::sort(sorted.begin(), sorted.end());
    const std::size_t half = sorted.size() / 2;
    const double median = sorted.size() % 2 == 1 ? sorted[half] : (sorted[half - 1] + sorted[half]) / 2.0;
    rawOf.assign(static_cast<std::size_t>(files), '\0');
    for (int f = 0; f < files; ++f) {
      // Median 0: nothing is raw (the ratio is undefined).
      if (median > 0.0 && meanOf[f] / median < lim::kRawPlateRatio) rawOf[f] = '\1';
    }
    finished = true;
  }

  void warpAi(const std::vector<cv::Matx23d>& perFile) {
    requireFinished();
    const int files = countOf(Layer::Ai);
    if (static_cast<int>(perFile.size()) != files) {
      perf::refuse("Frames: warpAiForAnalysis needs one matrix per AI file.");
    }
    pool.drain();
    const cv::Size size(width, height);
    std::vector<cv::Mat> warped(static_cast<std::size_t>(files));
    pool.parallelFor(files, [this, &perFile, &warped, size](int f, int) {
      // mp_apply.py:4: cubic, replicated border, in index coordinates.
      cv::warpAffine(ai.rgb[f], warped[f], cv::Mat(perFile[f]), size, cv::INTER_CUBIC, cv::BORDER_REPLICATE);
    });
    if (validAll.empty()) validAll = cv::Mat(size, CV_8UC1, cv::Scalar(lim::kValidPlane));
    for (int f = 0; f < files; ++f) {
      ai.rgb[f] = warped[f];
      ai.valid[f] = validAll;
    }
    cache.eraseIf([](const Key& k) { return k.layer == Layer::Ai; });
  }
};

// ---- Frames ------------------------------------------------------------------------------------------------------------------

Frames::Frames(int canvasWidth, int canvasHeight, int plateRows, int aiFiles, std::size_t cacheBytes, RowPool& pool,
               perf::CancelFn cancel) {
  if (canvasWidth < lim::kBlockSize || canvasHeight < lim::kBlockSize) {
    perf::refuse("Frames: the canvas must be at least 16 x 16 pixels.");
  }
  if (plateRows < 1 || aiFiles < 1) perf::refuse("Frames: needs at least one plate row and one AI file.");
  impl_ = std::make_unique<Impl>(canvasWidth, canvasHeight, plateRows, aiFiles, cacheBytes, pool, std::move(cancel));
}

Frames::~Frames() {
  std::unique_lock<std::mutex> lk(impl_->gate->m);
  impl_->gate->closing = true;
  impl_->gate->cv.wait(lk, [this] { return impl_->gate->active == 0; });
}

void Frames::addPlate(int row, cv::Mat rgb, const perf::Affine2& m, const perf::ClipPoly& clip) {
  guardMemory([&] { impl_->addFrame(Layer::Plate, row, std::move(rgb), m, clip); });
}

void Frames::addAi(int file, cv::Mat rgb, const perf::Affine2& m, const perf::ClipPoly& clip) {
  guardMemory([&] { impl_->addFrame(Layer::Ai, file, std::move(rgb), m, clip); });
}

void Frames::finish() {
  guardMemory([&] { impl_->finish(); });
}

void Frames::warpAiForAnalysis(const std::vector<cv::Matx23d>& perFile) {
  guardMemory([&] { impl_->warpAi(perFile); });
}

bool Frames::frozen(int row) const {
  return guardMemory([&] {
    impl_->requireRead(Layer::Plate, row);
    return impl_->frozenRow[row] != '\0';
  });
}

const std::vector<int>& Frames::realRows() const {
  impl_->requireFinished();
  return impl_->realRowList;
}

int Frames::groupOfFile(int file) const {
  return guardMemory([&] {
    impl_->requireRead(Layer::Ai, file);
    return impl_->groupOf[file];
  });
}

int Frames::pictureCount() const {
  impl_->requireFinished();
  return static_cast<int>(impl_->firstOf.size());
}

int Frames::firstFile(int picture) const {
  impl_->requirePicture(picture);
  return impl_->firstOf[picture];
}

int Frames::lastFile(int picture) const {
  impl_->requirePicture(picture);
  return impl_->lastOf[picture];
}

bool Frames::rawFile(int file) const {
  return guardMemory([&] {
    impl_->requireRead(Layer::Ai, file);
    return impl_->rawOf[file] != '\0';
  });
}

cv::Mat Frames::plate(int row) const {
  return guardMemory([&] {
    impl_->requireRead(Layer::Plate, row);
    return impl_->plate.rgb[row];
  });
}

cv::Mat Frames::ai(int file) const {
  return guardMemory([&] {
    impl_->requireRead(Layer::Ai, file);
    return impl_->ai.rgb[file];
  });
}

cv::Mat Frames::plateValid(int row) const {
  return guardMemory([&] {
    impl_->requireRead(Layer::Plate, row);
    return impl_->plate.valid[row];
  });
}

cv::Mat Frames::aiValid(int file) const {
  return guardMemory([&] {
    impl_->requireRead(Layer::Ai, file);
    return impl_->ai.valid[file];
  });
}

cv::Mat Frames::plateGrey(int row) const {
  return guardMemory([&] {
    impl_->requireRead(Layer::Plate, row);
    return impl_->greyOf(Layer::Plate, row);
  });
}

cv::Mat Frames::aiGrey(int file) const {
  return guardMemory([&] {
    impl_->requireRead(Layer::Ai, file);
    return impl_->greyOf(Layer::Ai, file);
  });
}

cv::Mat Frames::plateGradient(int row) const {
  return guardMemory([&] {
    impl_->requireRead(Layer::Plate, row);
    return impl_->gradientOf(Layer::Plate, row);
  });
}

cv::Mat Frames::aiGradient(int file) const {
  return guardMemory([&] {
    impl_->requireRead(Layer::Ai, file);
    return impl_->gradientOf(Layer::Ai, file);
  });
}

cv::Mat Frames::plateFlow(int a, int b) const {
  return guardMemory([&] {
    impl_->requireRead(Layer::Plate, a);
    impl_->checkIndex(Layer::Plate, b);
    return impl_->flowOf(a, b);
  });
}

}  // namespace shiftloom::ma::twopass
