// Frames.h: stage M1 of the MA2 two-pass method (plan r4 M1, D1, D7, D13). Pictures arrive one at a time, are placed on the
// analysis canvas, and every later step reads their luma, gradients, plate flow, frozen rows, picture groups and raw-plate
// flags from here. Also the row pool that runs rows side by side (D13.2). Each function names its script line in Frames.cpp.
#pragma once

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include <opencv2/core.hpp>

#include "engine/perf/Common.h"
#include "engine/perf/Mode.h"

namespace shiftloom::ma::twopass {

// Thread pool shared by every step. Workers: max(1, min(limits::kRowWorkerLimit, hardware threads * 3 / 4)) unless the caller
// gives a count. The calling thread never runs an item; it waits in steps of about 30 ms and calls the pump between them.
// While the pool lives OpenCV's own threads are 1; the old count is restored after the workers are joined. The pool must
// outlive every Frames built on it. `cancel` is called from several threads and must be safe for that.
class RowPool {
 public:
  explicit RowPool(perf::CancelFn cancel, int threads = 0);
  ~RowPool();
  RowPool(const RowPool&) = delete;
  RowPool& operator=(const RowPool&) = delete;

  int threads() const { return static_cast<int>(workers_.size()); }
  // Host progress hook, called on the calling thread between wait steps.
  void setPump(std::function<void()> pump) { pump_ = std::move(pump); }

  // Runs fn(i, worker) for every i in [0, n). Calling thread only; from a worker it throws std::logic_error. Workers take
  // no new item after a cancel or after an item threw; the first exception is rethrown once the running items ended.
  void parallelFor(int n, const std::function<void(int i, int worker)>& fn);
  // Background job; never blocks, so a job may call it. Dropped after a failure or once the pool is being destroyed.
  void submit(std::function<void(int worker)> job);
  // Waits until every submitted job ended, with the same pump, cancel and exception rule as parallelFor.
  void drain();
  // One wait step on the calling thread: pump, cancel check, rethrow the first job failure.
  void poll();

 private:
  struct Batch {
    int n = 0, next = 0, running = 0;
    const std::function<void(int, int)>* fn = nullptr;
  };
  struct Item {
    Batch* batch = nullptr;
    int index = 0;
    std::function<void(int)> job;
  };

  void workerLoop(int worker);
  bool take(Item& item);                      // m_ held
  bool stopped() const;                       // m_ held: a job failed or cancel was requested
  void waitIdle(std::unique_lock<std::mutex>& lk, const std::function<bool()>& done);
  void checkNotWorker(const char* what) const;
  void join();

  perf::CancelFn cancel_;
  std::function<void()> pump_;
  std::vector<std::thread> workers_;
  mutable std::mutex m_;
  std::condition_variable workCv_, idleCv_;
  std::vector<Batch*> batches_;
  std::deque<std::function<void(int)>> jobs_;
  int running_ = 0;
  bool stop_ = false;
  std::exception_ptr error_;
  int savedCvThreads_ = 1;
};

// ---- Per-picture steps. Colour order is RGB throughout. Each function names its script in Frames.cpp. --------------------

// Index form of an Affine2 for cv::warpAffine (pixel centre convention converted to pixel indices).
cv::Mat indexMatrix(const perf::Affine2& m);
// Places rgb on a canvas of `size`. Output: the placed picture and its validity (CV_8U 0/255).
void place(const cv::Mat& rgb, const perf::Affine2& m, const perf::ClipPoly& clip, cv::Size size, cv::Mat& outRgb,
           cv::Mat& outValid);
// 8-bit luma (cv::COLOR_RGB2GRAY).
cv::Mat grey(const cv::Mat& rgb);
// Float32 gradient magnitude of the blurred luma (prep_rg.py:19-24).
cv::Mat edgeGradient(const cv::Mat& rgb);
// Per-pixel maximum over the three channels of the absolute difference, 8 bit.
cv::Mat maxChannelDiff(const cv::Mat& a, const cv::Mat& b);
// Largest value of the 25x25 box mean of maxChannelDiff (frz_all.py:6).
double boxPeak(const cv::Mat& a, const cv::Mat& b);
// 99th percentile of the 16x16 block means of the luma difference (r3lib.py:7-15).
double blockP99(const cv::Mat& greyA, const cv::Mat& greyB);

// ---- The frames of one run ------------------------------------------------------------------------------------------------

class Frames {
 public:
  // canvasWidth/canvasHeight: the analysis canvas (each at least 16). plateRows, aiFiles: counts (at least 1). cacheBytes: budget
  // of derived pictures (grey, gradients, flows); placed pictures are always kept and do not count. pool and cancel must
  // outlive the object.
  Frames(int canvasWidth, int canvasHeight, int plateRows, int aiFiles, std::size_t cacheBytes, RowPool& pool,
         perf::CancelFn cancel);
  ~Frames();
  Frames(const Frames&) = delete;
  Frames& operator=(const Frames&) = delete;

  // Hands over one 8-bit RGB picture (CV_8UC3, its own size); the Mat is taken, not copied. Any order, one calling thread.
  // Waits while 2 x pool threads pictures are still waiting for placement. Refused: an index out of range, an index given
  // twice, an empty or wrongly typed picture, a clip that is neither empty nor 3 to 8 points.
  void addPlate(int row, cv::Mat rgb, const perf::Affine2& m, const perf::ClipPoly& clip);
  void addAi(int file, cv::Mat rgb, const perf::Affine2& m, const perf::ClipPoly& clip);
  // Every picture must be in. Waits for the background work, then computes the frozen rows, picture groups and raw flags.
  void finish();
  // After finish(): every placed AI picture is replaced by its warp (cubic, replicate border; matrices in index coordinates).
  // Its validity becomes all valid; groups and raw flags are not recomputed.
  void warpAiForAnalysis(const std::vector<cv::Matx23d>& perFile);

  // Results, after finish().
  bool frozen(int row) const;               // plate row is a frozen copy of the row before it (row 0 never is)
  const std::vector<int>& realRows() const; // rows that are not frozen, in order
  int groupOfFile(int file) const;          // picture number of an AI file
  int pictureCount() const;
  int firstFile(int picture) const;
  int lastFile(int picture) const;
  bool rawFile(int file) const;             // raw-plate AI file: never a candidate

  // Read access, after finish(). Every returned Mat shares data with the object: the caller must not write into it.
  // All of these are thread safe.
  cv::Mat plate(int row) const;             // placed RGB
  cv::Mat ai(int file) const;               // placed RGB (warped after warpAiForAnalysis)
  cv::Mat plateValid(int row) const;        // CV_8U 0/255
  cv::Mat aiValid(int file) const;
  cv::Mat plateGrey(int row) const;         // CV_8U
  cv::Mat aiGrey(int file) const;
  cv::Mat plateGradient(int row) const;     // CV_32F
  cv::Mat aiGradient(int file) const;
  cv::Mat plateFlow(int a, int b) const;    // CV_32FC2, DIS MEDIUM from plateGrey(a) to plateGrey(b)

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace shiftloom::ma::twopass
