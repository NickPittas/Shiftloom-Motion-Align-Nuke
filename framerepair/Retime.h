#pragma once
#include "framerepair/Rife.h"
#include <stdexcept>
namespace shiftloom::fr {
// Host pixels are associated. The model consumes straight RGB only.
template<class Interpolate>
Image retimeWith(Image a, Image b, double phase, Interpolate interpolate) {
  if (a.width != b.width || a.height != b.height || !(phase > 0 && phase < 1))
    throw std::runtime_error("Invalid RIFE donor pair");
  for (auto *frame : {&a, &b})
    for (auto &p : frame->data)
      if (p[3] != 1)
        for (int c = 0; c < 3; c++)
          p[c] = p[3] > 0 ? p[c] / p[3] : 0;
  auto out = interpolate(a, b, phase);
  for (size_t i = 0; i < out.data.size(); ++i) {
    auto &p = out.data[i];
    p[3] = float(a.data[i][3] * (1 - phase) + b.data[i][3] * phase);
    for (int c = 0; c < 3; c++)
      p[c] *= p[3];
  }
  return out;
}

inline Image retime(Image a, Image b, double phase,
                    const std::filesystem::path &worker,
                    const CancelFn &cancel, Model model = Model::Rife) {
  return retimeWith(std::move(a), std::move(b), phase,
                    [&](const Image& x, const Image& y, double t) {
                      return RifeSession::retimeFrame(x, y, t, worker, cancel, model);
                    });
}
} // namespace shiftloom::fr
