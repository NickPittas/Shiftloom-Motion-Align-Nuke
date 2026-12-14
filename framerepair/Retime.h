#pragma once
#include "framerepair/Rife.h"
#include <chrono>
#include <mutex>
#include <stdexcept>
namespace shiftloom::fr {
// Host pixels are associated. The model consumes straight RGB only.
inline Image retime(Image a, Image b, double phase,
                    const std::filesystem::path &worker,
                    const CancelFn &cancel) {
  if (a.width != b.width || a.height != b.height || !(phase > 0 && phase < 1))
    throw std::runtime_error("Invalid RIFE donor pair");
  for (auto *frame : {&a, &b})
    for (auto &p : frame->data)
      if (p[3] != 1)
        for (int c = 0; c < 3; c++)
          p[c] = p[3] > 0 ? p[c] / p[3] : 0;
  static std::timed_mutex gpu;
  std::unique_lock<std::timed_mutex> lock(gpu, std::defer_lock);
  do {
    if (cancel())
      throw Error(ErrorKind::Cancelled, "Retime cancelled");
  } while (!lock.try_lock_for(std::chrono::milliseconds(25)));
  auto session = RifeSession::open({{}, worker}, Backend::Cuda, cancel);
  auto out = session->interpolate(a, b, phase, cancel);
  session->shutdownChecked(cancel);
  for (size_t i = 0; i < out.data.size(); ++i) {
    auto &p = out.data[i];
    p[3] = float(a.data[i][3] * (1 - phase) + b.data[i][3] * phase);
    for (int c = 0; c < 3; c++)
      p[c] *= p[3];
  }
  return out;
}
} // namespace shiftloom::fr
