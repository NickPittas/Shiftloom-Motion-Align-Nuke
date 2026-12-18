// Several copies of one worker process side by side (plan R4 D10, D11, M7 step 1; T10).
//   * SessionPool<S>: any worker session (pose now, face later). Each session lives on its own thread.
//   * trackPeople: the script mp_track.py for one picture (full picture + 9 half-size windows, merge, keep 4).
//   * PeopleTracker: the pose pool plus the kept answers. Results go to their own slot, so they never depend on timing.
// Analysis only (never an output pixel).
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "engine/perf/Common.h"
#include "engine/perf/People.h"
#include "engine/perf/Worker.h"

namespace shiftloom::ma::perf {

// A pool of sessions, one per thread. `S` needs finish() and stop(); stop() may throw WorkerExitUnconfirmed.
// Only the thread that made the pool calls submit(), finish() and the destructor.
template <class S>
class SessionPool {
 public:
  using Open = std::function<std::unique_ptr<S>(const CancelFn& cancelled)>;  // runs on the session's own thread
  using Job = std::function<void(S&)>;                                         // runs on a session's thread
  using Pump = std::function<void()>;                                          // runs on the calling thread while it waits

  // `cancelled` is polled only on the calling thread. The function given to `open` also reports an abort of the pool.
  SessionPool(std::size_t workers, Open open, CancelFn cancelled, Pump pump = {})
      : workers_(std::max<std::size_t>(workers, 1)), open_(std::move(open)), cancelled_(std::move(cancelled)),
        pump_(std::move(pump)) {
    sessionCancel_ = [this]() { return abort_.load(std::memory_order_acquire) || isCancelled(cancelled_); };
  }
  SessionPool(const SessionPool&) = delete;
  SessionPool& operator=(const SessionPool&) = delete;

  // Same as finishing nothing: stops every session and joins, never throws.
  ~SessionPool() { stopAll(); }

  // Waits (pump, cancel check, steps of at most 20 ms) while 2 x workers jobs already wait.
  void submit(Job job) {
    if (closing_) broke("the worker pool is already finishing");
    const std::size_t cap = 2 * workers_;
    for (;;) {
      checkOnCaller();
      {
        std::unique_lock<std::mutex> lock(m_);
        if (queue_.size() < cap) {
          queue_.push_back(std::move(job));
          break;
        }
        if (pump_) {
          lock.unlock();
          pump_();
          lock.lock();
        }
        space_.wait_for(lock, kStep, [&] { return failed_ || queue_.size() < cap; });
      }
    }
    // One thread per job until `workers_`: never more sessions than jobs; they open in parallel.
    if (threads_.size() < workers_) {
      try {
        threads_.emplace_back([this] { run(); });
      } catch (...) {
        note(std::current_exception());
        stopAll();
        rethrow();
      }
    }
    work_.notify_one();
  }

  // Stops every session and joins; throws the unconfirmed worker exit if there was one. For the calling thread after any
  // error (also one thrown by the pump); safe to call again.
  void stop() {
    stopAll();
    std::exception_ptr e;
    {
      std::lock_guard<std::mutex> lock(m_);
      e = unconfirmed_;
    }
    if (e) std::rethrow_exception(e);
  }

  // Waits for every job, then finishes every session. Throws the first error (unconfirmed exit first).
  void finish() {
    if (closing_) return;
    {
      std::lock_guard<std::mutex> lock(m_);
      closing_ = true;
    }
    work_.notify_all();
    for (;;) {
      checkOnCaller();
      std::unique_lock<std::mutex> lock(m_);
      if (exited_ == threads_.size()) break;
      if (pump_) {
        lock.unlock();
        pump_();
        lock.lock();
      }
      done_.wait_for(lock, kStep, [&] { return failed_ || exited_ == threads_.size(); });
    }
    join();
    bool failed;
    {
      std::lock_guard<std::mutex> lock(m_);
      failed = failed_;
    }
    if (failed) rethrow();
  }

 private:
  static constexpr std::chrono::milliseconds kStep{20};

  // Calling thread: a failed worker or a cancel stops everything, then the first error is thrown.
  void checkOnCaller() {
    bool failed;
    {
      std::lock_guard<std::mutex> lock(m_);
      failed = failed_;
    }
    if (!failed && isCancelled(cancelled_)) {
      try {
        cancelledError();
      } catch (...) {
        note(std::current_exception());
      }
      failed = true;
    }
    if (failed) {
      stopAll();
      rethrow();
    }
  }

  // Keeps the first error; an unconfirmed worker exit is kept apart and always wins. Wakes everybody.
  void note(std::exception_ptr error) noexcept {
    bool unconfirmed = false;
    try {
      std::rethrow_exception(error);
    } catch (const WorkerExitUnconfirmed&) {
      unconfirmed = true;
    } catch (...) {
    }
    {
      std::lock_guard<std::mutex> lock(m_);
      if (!first_) first_ = error;
      if (unconfirmed && !unconfirmed_) unconfirmed_ = error;
      failed_ = true;
    }
    abort_.store(true, std::memory_order_release);
    work_.notify_all();
    space_.notify_all();
    done_.notify_all();
  }

  void join() noexcept {
    for (std::thread& t : threads_)
      if (t.joinable()) t.join();
    threads_.clear();
    exited_ = 0;
  }

  // No new job starts; every thread stops its session and ends; all are joined.
  void stopAll() noexcept {
    {
      std::lock_guard<std::mutex> lock(m_);
      failed_ = true;
      queue_.clear();
    }
    abort_.store(true, std::memory_order_release);
    work_.notify_all();
    space_.notify_all();
    join();
  }

  [[noreturn]] void rethrow() {
    std::exception_ptr e;
    {
      std::lock_guard<std::mutex> lock(m_);
      e = unconfirmed_ ? unconfirmed_ : first_;
    }
    if (e) std::rethrow_exception(e);
    broke("the worker pool stopped");
  }

  void run() noexcept {
    std::unique_ptr<S> session;
    try {
      session = open_(sessionCancel_);
    } catch (...) {
      note(std::current_exception());
    }
    bool clean = false;
    if (session) {
      for (;;) {
        Job job;
        {
          std::unique_lock<std::mutex> lock(m_);
          work_.wait(lock, [&] { return failed_ || !queue_.empty() || closing_; });
          if (failed_) break;
          if (queue_.empty()) {  // closing and nothing left
            clean = true;
            break;
          }
          job = std::move(queue_.front());
          queue_.pop_front();
        }
        space_.notify_all();
        try {
          job(*session);
        } catch (...) {
          note(std::current_exception());
          break;
        }
        job = nullptr;
      }
      try {
        if (clean) session->finish();
      } catch (...) {
        note(std::current_exception());
        clean = false;
      }
      if (!clean) {
        try {
          session->stop();
        } catch (...) {
          note(std::current_exception());  // a WorkerExitUnconfirmed is never lost
        }
      }
      session.reset();
    }
    {
      std::lock_guard<std::mutex> lock(m_);
      ++exited_;
    }
    done_.notify_all();
  }

  const std::size_t workers_;
  Open open_;
  CancelFn cancelled_, sessionCancel_;
  Pump pump_;
  std::mutex m_;
  std::condition_variable work_, space_, done_;
  std::deque<Job> queue_;
  std::vector<std::thread> threads_;  // touched by the calling thread only
  std::size_t exited_ = 0;
  bool closing_ = false;
  bool failed_ = false;
  std::exception_ptr first_, unconfirmed_;
  std::atomic<bool> abort_{false};
};

// ---- bodies ------------------------------------------------------------------------------------------------------

constexpr std::size_t kTrackPoints = 18;  // points 5..22 of the script's table

struct TrackedPerson {  // index 0 = point 5
  std::array<float, kTrackPoints> x{}, y{};  // picture pixels
  std::array<bool, kTrackPoints> visible{};
  float x0 = 0, y0 = 0, x1 = 0, y1 = 0;      // box of the visible points
};
using TrackedPeople = std::vector<TrackedPerson>;  // at most kTrackKeepPeople, largest first

// mp_track.py one(): the full picture, then 9 half-size windows; merged, at most 4 people, largest first.
// `rgb` is RGB8 top-down (width * height * 3). A worker failure throws; nobody found is an empty list.
TrackedPeople trackPeople(PoseSession& session, Role role, std::int64_t frame, std::uint32_t width, std::uint32_t height,
                          const std::uint8_t* rgb);

// Size of one pose worker while it tracks 1920x1080 pictures. NOT measured: the pose model file was not available when
// this was written, so this is the planning figure of 700 MB. Replace it by the measured resident size (PSS).
inline constexpr std::uint64_t kWorkerBytes = 700ull * 1024 * 1024;
// clamp(logical cores / 4, 1, 8), lowered so that workers x kWorkerBytes fits in `availableBytes`; never below 1.
int trackerCount(std::uint64_t availableBytes);

// Pose pool with kept answers (D11). Calling thread only.
class PeopleTracker {
 public:
  // `open` makes one pose session (it runs on the session's thread; sessions open on their first picture that needs one).
  using OpenPose = std::function<std::unique_ptr<PoseSession>(const CancelFn& cancelled)>;
  PeopleTracker(std::size_t workers, OpenPose open, CancelFn cancelled, SessionPool<PoseSession>::Pump pump = {});
  ~PeopleTracker();
  // Queues one picture (bytes moved in); its people end up in result slot `slot`.
  void submit(std::size_t slot, Role role, std::int64_t frame, std::uint32_t width, std::uint32_t height,
              std::vector<std::uint8_t> rgb);
  // Waits for all pictures; one TrackedPeople per slot (slots never submitted are empty). Throws on failure or cancel.
  std::vector<TrackedPeople> finish();

 private:
  struct Slots;
  std::shared_ptr<Slots> slots_;
  std::unique_ptr<SessionPool<PoseSession>> pool_;
};

}  // namespace shiftloom::ma::perf
