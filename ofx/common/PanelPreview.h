#pragma once
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <vector>
#include "OfxCommon.h"

// The dock arms one synchronous OFX button invocation on the UI thread.
// Never store a Python pointer, an effect handle or a host-owned image.
namespace {
struct Preview {
  int role = 0, frame = 0, width = 0, height = 0;
  bool active = false;
  std::uint64_t token = 0;
  char error[512]{};
  std::vector<unsigned char> rgb;

  template<class Pixel>
  void sample(int w, int h, Pixel pixel) {
    if (w <= 0 || h <= 0) throw std::runtime_error("Empty preview");
    const double scale = std::min({1., 800. / w, 450. / h});
    width = std::max(1, int(w * scale));
    height = std::max(1, int(h * scale));
    rgb.resize(width * height * 3);
    for (int y = 0; y < height; ++y) {
      for (int x = 0; x < width; ++x) {
        const float* p = pixel(int((x + .5) * w / width), int((y + .5) * h / height));
        for (int c = 0; c < 3; ++c) {
          const double v = std::isfinite(p[c]) ? std::clamp(double(p[c]), 0., 1.) : 0.;
          const double display = v <= .0031308 ? 12.92 * v : 1.055 * std::pow(v, 1. / 2.4) - .055;
          rgb[(y * width + x) * 3 + c] = static_cast<unsigned char>(display * 255 + .5);
        }
      }
    }
  }
};
// A host progress callback can re-enter the dock during a job. Refuse
// nested actions without waiting for the UI thread, even from another dock.
std::atomic_flag actionBusy = ATOMIC_FLAG_INIT;
struct JobGuard {
  const bool acquired = !actionBusy.test_and_set();
  ~JobGuard() { if (acquired) actionBusy.clear(); }
};
thread_local Preview preview;
template<class Fn> OfxStatus previewAction(Fn evaluate) {
  if (!preview.token || preview.active || preview.width || preview.error[0]) return kOfxStatReplyDefault;
  preview.active = true;
  try {
    evaluate(preview);
  } catch (const std::exception& e) {
    std::snprintf(preview.error, sizeof preview.error, "%s", e.what());
  } catch (...) {
    std::snprintf(preview.error, sizeof preview.error, "Preview failed");
  }
  preview.active = false;
  return kOfxStatOK;
}

void definePreview(const shiftloom::ofx::OfxCommon& c, OfxParamSetHandle params) {
  namespace api = shiftloom::ofx;
  OfxPropertySetHandle p = nullptr;
  if (api::defineParam(c, params, kOfxParamTypePushButton, "shiftloomPreview", &p) != kOfxStatOK)
    throw std::runtime_error("Cannot register the Shiftloom preview control");
  api::setPropString(c, p, kOfxPropLabel, "Shiftloom preview");
  api::setParamSecretOnSet(c, p, true);
  api::setParamCanUndoOnSet(c, p, false);
  api::setParamPersistantOnSet(c, p, false);
  api::setPropInt(c, p, kOfxParamPropEvaluateOnChange, 0);
}
}
#ifdef _WIN32
#define PANEL_API extern "C" __declspec(dllexport)
#else
#define PANEL_API extern "C" __attribute__((visibility("default")))
#endif

PANEL_API int ShiftloomPreviewBegin(std::uint64_t token, int role, int frame) noexcept {
  if (!token || preview.token || role < 0 || role > 2 || actionBusy.test_and_set()) return 0;
  preview.token = token;
  preview.role = role;
  preview.frame = frame;
  return 1;
}

PANEL_API int ShiftloomPreviewEnd(std::uint64_t token, unsigned char* dst, int capacity,
                                   int* width, int* height, char* error, int size) noexcept {
  if (!token || token != preview.token || preview.active) return 0;
  Preview result = std::move(preview);
  preview = {};
  actionBusy.clear();
  if (!result.width || result.error[0] || !dst || !width || !height || capacity < int(result.rgb.size())) {
    if (error && size > 0) std::snprintf(error, size, "%s", result.error[0] ? result.error : "Preview callback unavailable");
    return 0;
  }
  *width = result.width;
  *height = result.height;
  std::copy(result.rgb.begin(), result.rgb.end(), dst);
  return 1;
}
#undef PANEL_API
