// Look.h: the optional live picture and progress of the MA2 two-pass engine (plan r4 D12). Header only, OpenCV and the standard
// library. Nothing here calls a host, writes a file or changes a result: a null LookHooks* means exactly the work without it.
#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <limits>
#include <mutex>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "engine/twopass/Frames.h"
#include "engine/twopass/Limits.h"

namespace shiftloom::ma::twopass {

// One live picture: |plate row - AI file| per channel as placed, RGB 8 bit, at most kLivePictureWidth wide (plan D12).
struct LookPicture {
  cv::Mat rgb;
  int row = -1;
  int file = -1;
};

// Workers offer pictures, the host's calling thread takes the latest one. One atomic time stamp lets at most one picture per
// kLivePictureIntervalMs through over all threads; a losing thread returns before any picture work.
class LookSink {
 public:
  // Any thread, after Frames::finish(). Never throws; a failure just means no picture.
  void offer(const Frames& frames, int row, int file) noexcept {
    const std::int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::steady_clock::now().time_since_epoch()).count();
    std::int64_t last = lastMs_.load(std::memory_order_relaxed);
    if (now - last < limits::kLivePictureIntervalMs) return;
    if (!lastMs_.compare_exchange_strong(last, now)) return;
    try {
      const cv::Mat a = frames.plate(row);
      const cv::Mat b = frames.ai(file);
      if (a.empty() || a.type() != CV_8UC3 || b.type() != a.type() || a.size() != b.size()) return;
      cv::Mat d;
      cv::absdiff(a, b, d);
      if (d.cols > limits::kLivePictureWidth) {
        const int w = limits::kLivePictureWidth;
        const int h = std::max(1, static_cast<int>(std::lround(static_cast<double>(d.rows) * w / d.cols)));
        cv::Mat small;
        cv::resize(d, small, cv::Size(w, h), 0, 0, cv::INTER_AREA);
        d = small;
      }
      std::lock_guard<std::mutex> lk(m_);
      latest_.rgb = d;
      latest_.row = row;
      latest_.file = file;
      has_ = true;
    } catch (...) {
    }
  }

  // Host calling thread: moves the latest picture out. False when there is none since the last call.
  bool take(LookPicture& out) {
    std::lock_guard<std::mutex> lk(m_);
    if (!has_) return false;
    out = std::move(latest_);
    latest_ = LookPicture();
    has_ = false;
    return true;
  }

 private:
  std::atomic<std::int64_t> lastMs_{std::numeric_limits<std::int64_t>::min() / 2};
  std::mutex m_;
  LookPicture latest_;
  bool has_ = false;
};

// All optional. `progress` runs on the calling thread only, with the fraction (0..1) of the current stage. `fraction` is the same
// number kept up to date by the workers while a parallelFor runs, for the host's pump (RowPool::setPump) to read; it never goes back
// inside a stage.
struct LookHooks {
  std::function<void(double)> progress;
  LookSink* look = nullptr;
  std::atomic<double>* fraction = nullptr;
  // Number of the running timed step of run(): 0 frames finish, 1 line-up, 2 first pass, 3 check, 4 second pass. run() sets it at
  // the start of each step (the fraction goes back to 0 there), so the host's pump can map the fraction onto its own progress.
  std::atomic<int>* stage = nullptr;
};

// Start of a stage (first pass, check, second pass): the shared fraction goes back to 0. Calling thread.
inline void beginStage(const LookHooks* hooks) {
  if (hooks && hooks->fraction) hooks->fraction->store(0.0);
}

// A part [from, to) of the current stage.
struct StepSpan {
  const LookHooks* hooks = nullptr;
  double from = 0, to = 1;
  // The i-th of n equal parts.
  StepSpan part(int i, int n) const {
    const double w = (to - from) / n;
    return StepSpan{hooks, from + w * i, from + w * (i + 1)};
  }
};

// Counts the items of one parallelFor and maps them onto a StepSpan.
class StepTicker {
 public:
  StepTicker(const StepSpan& span, int total) : span_(span), total_(std::max(total, 1)) {}
  // Any thread.
  void tick() {
    if (!span_.hooks || !span_.hooks->fraction) return;
    const int n = done_.fetch_add(1) + 1;
    raise(span_.from + (span_.to - span_.from) * n / total_);
  }
  // Calling thread, after the parallelFor.
  void finish() {
    if (!span_.hooks) return;
    raise(span_.to);
    if (span_.hooks->progress) span_.hooks->progress(span_.to);
  }

 private:
  void raise(double v) {
    std::atomic<double>* f = span_.hooks->fraction;
    if (!f) return;
    double cur = f->load();
    while (cur < v && !f->compare_exchange_weak(cur, v)) {
    }
  }
  StepSpan span_;
  int total_;
  std::atomic<int> done_{0};
};

}  // namespace shiftloom::ma::twopass
