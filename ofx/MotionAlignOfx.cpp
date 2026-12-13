// Shiftloom Motion Align: Nuke 17.1 OFX bundle (plan R3.1 T19, §2.3 and §3.2-3.5).
//
// Standard OpenFX single-view only: no named views, no host view extension. Every full frame is evaluated with
// clipGetImage inside the user's Analyse action or inside render, and all handles are released before the action
// returns. Analysis runs the shared engine (engine/perf/Dispatch.h) and publishes through the shared result store
// (store/ResultStore.h). Render reads only the saved snapshot, verifies every input it needs, and reconstructs with
// engine/perf/Reconstruction.h. Render never writes parameters and never runs a new analysis.
//
// Follow Performance and RIFE sampling are connected. The face worker and the RIFE worker come from the bundle's
// Contents/Resources/tools folder; the RIFE client uses the app's data folder; synthesized samples are staged in the
// publication job and read back from the verified generation at render. A missing resource is refused by name, with no
// fallback.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <map>
#include <numeric>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include "OfxCommon.h"
#include "PanelPreview.h"
#include "InputBounds.h"
#include "engine/perf/Analysis.h"
#include "engine/perf/Dispatch.h"
#include "engine/perf/Face.h"
#include "engine/perf/Reconstruction.h"
#include "engine/perf/RifeBinding.h"
#include "framerepair/Rife.h"
#include "store/ResultStore.h"

namespace ofx = shiftloom::ofx;
namespace perf = shiftloom::ma::perf;
namespace store = shiftloom::store;

namespace {

constexpr const char* kPluginId = "com.shiftloom.MotionAlign";
constexpr const char* kPluginLabel = "ShiftloomMotionAlign";
constexpr const char* kViewName = "ofx-single-stream";
constexpr const char* kAnalysisFile = "analysis.txt";
constexpr const char* kSourceClip = "Source";
constexpr const char* kTargetClip = "Target";
constexpr const char* kMaskClip = "Mask";
constexpr const char* kOutputClip = "Output";
constexpr const char* kNoResult = "No result yet. Press Analyse.";

ofx::OfxCommon gCommon;

[[noreturn]] void fail(const std::string& message) { throw std::runtime_error(message); }

// ---------------------------------------------------------------------------
// Property helpers (every host call is checked)
// ---------------------------------------------------------------------------

bool propInt(const ofx::Suites& s, OfxPropertySetHandle p, const char* name, int index, int* out) {
  return s.property->propGetInt(p, name, index, out) == kOfxStatOK;
}
bool propDouble(const ofx::Suites& s, OfxPropertySetHandle p, const char* name, int index, double* out) {
  return s.property->propGetDouble(p, name, index, out) == kOfxStatOK;
}
bool propPointer(const ofx::Suites& s, OfxPropertySetHandle p, const char* name, void** out) {
  return s.property->propGetPointer(p, name, 0, out) == kOfxStatOK;
}
bool propString(const ofx::Suites& s, OfxPropertySetHandle p, const char* name, std::string& out) {
  char* value = nullptr;
  if (s.property->propGetString(p, name, 0, &value) != kOfxStatOK || value == nullptr) return false;
  out = value;
  return true;
}

// ---------------------------------------------------------------------------
// Rates, times and text
// ---------------------------------------------------------------------------

perf::Rate rateOf(double fps) {
  if (!std::isfinite(fps) || fps <= 0.0) fail("clip frame rate must be finite and positive");
  static const std::pair<std::int64_t, std::int64_t> known[] = {
      {24000, 1001}, {30000, 1001}, {60000, 1001}, {24, 1}, {25, 1}, {30, 1}, {50, 1}, {60, 1}};
  for (const auto& k : known) {
    if (std::fabs(fps - static_cast<double>(k.first) / static_cast<double>(k.second)) < 1e-6) {
      return perf::Rate{k.first, k.second};
    }
  }
  const std::int64_t n = std::llround(fps * 1000.0);
  if (n <= 0) fail("clip frame rate is not representable");
  const std::int64_t g = std::gcd(n, static_cast<std::int64_t>(1000));
  return perf::Rate{n / g, 1000 / g};
}

store::Rational reduced(std::int64_t num, std::int64_t den) {
  if (den < 0) {
    num = -num;
    den = -den;
  }
  const std::int64_t g = std::gcd(num < 0 ? -num : num, den);
  if (g == 0) return store::Rational{0, 1};
  return store::Rational{num / g, den / g};
}

store::Rational frameTime(std::int64_t frame, const perf::Rate& fps) { return reduced(frame * fps.den, fps.num); }

store::Rational toStore(const perf::Rate& r) { return reduced(r.num, r.den); }

std::string trim(const std::string& s) {
  const char* ws = " \t\r\n";
  const std::size_t b = s.find_first_not_of(ws);
  if (b == std::string::npos) return std::string();
  const std::size_t e = s.find_last_not_of(ws);
  return s.substr(b, e - b + 1);
}

std::int64_t parseInteger(const std::string& text, const char* what) {
  const std::string t = trim(text);
  if (t.empty()) fail(std::string(what) + " is empty");
  char* end = nullptr;
  const long long v = std::strtoll(t.c_str(), &end, 10);
  if (end == nullptr || *end != '\0') fail(std::string(what) + " is not an integer: " + t);
  return static_cast<std::int64_t>(v);
}

// Pairs: one `target:source` per line, unbounded. Empty lines are ignored.
void parsePairs(const std::string& text, std::vector<perf::Anchor>& anchors) {
  std::size_t start = 0;
  int line = 0;
  while (start <= text.size()) {
    std::size_t end = text.find('\n', start);
    if (end == std::string::npos) end = text.size();
    const std::string row = trim(text.substr(start, end - start));
    ++line;
    if (!row.empty()) {
      const std::size_t colon = row.find(':');
      if (colon == std::string::npos) {
        fail("Pairs line " + std::to_string(line) + " must be target:source");
      }
      const std::int64_t t = parseInteger(row.substr(0, colon), "Pairs target");
      const std::int64_t s = parseInteger(row.substr(colon + 1), "Pairs source");
      anchors.push_back(perf::Anchor{t, s});
    }
    if (end == text.size()) break;
    start = end + 1;
  }
}

// Same rules as the engine's anchor resolution (engine/perf/Timing.cpp): sorted by Target, identical duplicates collapsed,
// conflicting duplicates and a decreasing Source refused with the app's wording. Used for both the solve and the identity.
void normalisePairs(const std::vector<perf::Anchor>& raw, std::vector<perf::Anchor>& out) {
  std::vector<perf::Anchor> sorted = raw;
  std::stable_sort(sorted.begin(), sorted.end(), [](const perf::Anchor& a, const perf::Anchor& b) { return a.target < b.target; });
  out.clear();
  for (const perf::Anchor& pin : sorted) {
    if (!out.empty() && out.back().target == pin.target) {
      if (out.back().source != pin.source) {
        fail("conflicting anchors on Target frame " + std::to_string(pin.target) + ": " + std::to_string(out.back().source) +
             " and " + std::to_string(pin.source));
      }
      continue;
    }
    if (!out.empty() && pin.source < out.back().source) {
      fail("anchors decrease on Source: frame " + std::to_string(pin.target) + " follows frame " +
           std::to_string(out.back().target));
    }
    out.push_back(pin);
  }
}

// ---------------------------------------------------------------------------
// Controls (the user's parameter values; read only in instanceChanged/Analyse)
// ---------------------------------------------------------------------------

struct Controls {
  bool followPerformance = false;
  bool detectCuts = false;
  bool wholeFrames = false;
  int priority = 0;   // 0 Face, 1 Lips
  int sampling = 0;   // 0 Automatic, 1 RIFE CPU, 2 RIFE CUDA, 3 Whole Frames
  std::string pairsText;
  bool holdEnabled = false;
  std::int64_t holdFrame = 0;
  std::string resultsFolder;
};

OfxStatus paramHandle(const ofx::OfxCommon& c, void* instance, const char* name, OfxParamHandle* out) {
  OfxParamSetHandle set = nullptr;
  const OfxStatus s = ofx::effectParamSet(c, instance, &set);
  if (s != kOfxStatOK) return s;
  return ofx::getParamHandle(c, set, name, out);
}

OfxParamHandle requireParam(const ofx::OfxCommon& c, void* instance, const char* name) {
  OfxParamHandle p = nullptr;
  if (paramHandle(c, instance, name, &p) != kOfxStatOK || p == nullptr) {
    fail(std::string("parameter missing: ") + name);
  }
  return p;
}

Controls readControls(const ofx::OfxCommon& c, void* instance) {
  Controls out;
  bool b = false;
  int i = 0;
  if (ofx::getParamBool(c, requireParam(c, instance, "followPerformance"), &b) != kOfxStatOK) fail("Follow Performance unreadable");
  out.followPerformance = b;
  if (ofx::getParamBool(c, requireParam(c, instance, "detectCuts"), &b) != kOfxStatOK) fail("Detect cuts unreadable");
  out.detectCuts = b;
  if (ofx::getParamBool(c, requireParam(c, instance, "wholeFrames"), &b) != kOfxStatOK) fail("Keep whole Source frames unreadable");
  out.wholeFrames = b;
  if (ofx::getParamChoice(c, requireParam(c, instance, "priority"), &i) != kOfxStatOK) fail("Priority unreadable");
  out.priority = i;
  if (ofx::getParamChoice(c, requireParam(c, instance, "sampling"), &i) != kOfxStatOK) fail("Sampling unreadable");
  if (i < 0 || i > 3) fail("Unknown retime method");
  out.sampling = i;
  if (i != 0) out.wholeFrames = i == 3;
  if (ofx::getParamString(c, requireParam(c, instance, "pairs"), out.pairsText) != kOfxStatOK) fail("Pairs unreadable");
  if (ofx::getParamBool(c, requireParam(c, instance, "holdEnabled"), &b) != kOfxStatOK) fail("Hold after frame unreadable");
  out.holdEnabled = b;
  if (ofx::getParamInt(c, requireParam(c, instance, "holdFrame"), &i) != kOfxStatOK) fail("Hold frame unreadable");
  out.holdFrame = i;
  if (ofx::getParamString(c, requireParam(c, instance, "resultsFolder"), out.resultsFolder) != kOfxStatOK) fail("Results folder unreadable");
  return out;
}

// Output-affecting values in the store's terms. Follow-only controls are neutralised while Follow is off, so they
// cannot make a Settings change without changing the output.
struct SnapshotInputs {
  store::Settings settings;
  store::Edits edits;
  std::vector<perf::Anchor> anchors;
  bool holdEnabled = false;
  std::int64_t holdFrame = 0;
};

SnapshotInputs snapshotInputs(const Controls& raw) {
  Controls ctl = raw;
  if (!ctl.followPerformance) {
    ctl.priority = 0;
    ctl.holdEnabled = false;
    ctl.holdFrame = 0;
  }
  SnapshotInputs out;
  std::vector<perf::Anchor> parsed;
  parsePairs(ctl.pairsText, parsed);
  normalisePairs(parsed, out.anchors);
  for (const perf::Anchor& a : out.anchors) out.edits.pairs.emplace_back(a.target, a.source);
  out.edits.holdEnabled = ctl.holdEnabled;
  out.edits.holdFrame = ctl.holdEnabled ? ctl.holdFrame : 0;
  out.holdEnabled = ctl.holdEnabled;
  out.holdFrame = out.edits.holdFrame;
  out.settings = {
      {"followPerformance", ctl.followPerformance ? "1" : "0"},
      {"detectCuts", ctl.detectCuts ? "1" : "0"},
      {"wholeFrames", ctl.wholeFrames ? "1" : "0"},
      {"priority", std::to_string(ctl.priority)},
      {"sampling", std::to_string(ctl.sampling)},
  };
  return out;
}

// ---------------------------------------------------------------------------
// Host clips and frames
// ---------------------------------------------------------------------------

struct Clip {
  OfxImageClipHandle handle = nullptr;
  bool connected = false;
  std::int64_t first = 0, last = 0;
  perf::Rate fps;
  std::uint32_t formatWidth = 0, formatHeight = 0;
};

struct Host {
  const ofx::OfxCommon* common = nullptr;
  void* instance = nullptr;
  Clip source, target, mask;
  std::atomic<bool>* cancelled = nullptr;
  std::atomic<float>* fraction = nullptr;
  ofx::ProgressScope* progress = nullptr;  // main thread only
};

const Clip& clipOf(const Host& h, perf::Role role) {
  switch (role) {
    case perf::Role::Source: return h.source;
    case perf::Role::Mask: return h.mask;
    case perf::Role::Target: break;
  }
  return h.target;
}

bool clipConnected(const ofx::OfxCommon& c, void* instance, const char* name) {
  OfxImageClipHandle handle = nullptr;
  if (ofx::getClipHandle(c, instance, name, &handle) != kOfxStatOK || handle == nullptr) return false;
  OfxPropertySetHandle props = nullptr;
  if (c.suites().imageEffect->clipGetPropertySet(handle, &props) != kOfxStatOK || props == nullptr) return false;
  int connected = 0;
  return propInt(c.suites(), props, kOfxImageClipPropConnected, 0, &connected) && connected != 0;
}

// The Nuke group supplies the connected nodes' native ranges. During a
// temporal render the OFX clip can instead report just a request interval.
// Bare OFX nodes and the optional mask continue to use clip properties.
void readBounds(const ofx::OfxCommon& c, void* instance, OfxPropertySetHandle props,
                const char* name, std::int64_t& first, std::int64_t& last) {
  const auto& s = c.suites();
  if (std::strcmp(name, kMaskClip) != 0 &&
      ofx::connectedBounds(c, instance, std::strcmp(name, kTargetClip) == 0, first, last)) return;
  double range[2] = {0.0, 0.0};
  if (!propDouble(s, props, kOfxImageEffectPropFrameRange, 0, &range[0]) ||
      !propDouble(s, props, kOfxImageEffectPropFrameRange, 1, &range[1])) {
    fail(std::string("frame range unreadable: ") + name);
  }
  if (!std::isfinite(range[0]) || !std::isfinite(range[1])) fail(std::string("frame range not finite: ") + name);
  first = std::llround(range[0]);
  last = std::llround(range[1]);
  if (last < first) fail(std::string("frame range is empty: ") + name);
}

Clip loadClip(const Host& h, const char* name) {
  Clip clip;
  const ofx::Suites& s = h.common->suites();
  if (ofx::getClipHandle(*h.common, h.instance, name, &clip.handle) != kOfxStatOK || clip.handle == nullptr) {
    fail(std::string("clip unavailable: ") + name);
  }
  OfxPropertySetHandle props = nullptr;
  if (s.imageEffect->clipGetPropertySet(clip.handle, &props) != kOfxStatOK || props == nullptr) {
    fail(std::string("clip properties unavailable: ") + name);
  }
  int connected = 0;
  if (!propInt(s, props, kOfxImageClipPropConnected, 0, &connected)) fail(std::string("connection unreadable: ") + name);
  clip.connected = connected != 0;
  if (!clip.connected) return clip;

  readBounds(*h.common, h.instance, props, name, clip.first, clip.last);
  double rate = 0.0;
  if (!propDouble(s, props, kOfxImageEffectPropFrameRate, 0, &rate)) fail(std::string("frame rate unreadable: ") + name);
  clip.fps = rateOf(rate);

  OfxRectD rod{};
  if (s.imageEffect->clipGetRegionOfDefinition(clip.handle, static_cast<OfxTime>(clip.first), &rod) != kOfxStatOK) {
    fail(std::string("region of definition unavailable: ") + name);
  }
  const long long w = std::llround(rod.x2 - rod.x1);
  const long long hh = std::llround(rod.y2 - rod.y1);
  if (w <= 0 || hh <= 0) fail(std::string("region of definition is empty: ") + name);
  clip.formatWidth = static_cast<std::uint32_t>(w);
  clip.formatHeight = static_cast<std::uint32_t>(hh);
  return clip;
}

// Synchronous host poll, only on the thread that owns the action. A host abort or a progress ReplyNo is a
// user cancellation: it caches the existing cancel flag and returns normally, so the pure hooks.cancelled
// atomic observes it and the dispatcher reports Status::Cancelled. It never throws a cancellation. A
// genuine progress failure throws and propagates distinctly as a failure.
void pollHost(Host& h) {
  if (h.cancelled->load()) return;  // cancellation already cached: nothing left to poll
  if (ofx::hostAborted(*h.common, h.instance)) {
    h.cancelled->store(true);
    return;
  }
  if (h.progress != nullptr && h.progress->active() && h.fraction != nullptr) {
    const OfxStatus s = h.progress->update(static_cast<double>(h.fraction->load()));
    if (s == kOfxStatReplyNo) {
      h.cancelled->store(true);
      return;
    }
    if (s != kOfxStatOK) fail("progress update failed");
  }
}

class ImageHold {
 public:
  ImageHold(const ofx::Suites& s, OfxPropertySetHandle image) : s_(s), image_(image) {}
  ~ImageHold() {
    if (image_ != nullptr) s_.imageEffect->clipReleaseImage(image_);
  }
  ImageHold(const ImageHold&) = delete;
  ImageHold& operator=(const ImageHold&) = delete;

 private:
  const ofx::Suites& s_;
  OfxPropertySetHandle image_;
};

perf::Alpha alphaOf(const std::string& premult) {
  if (premult == kOfxImagePreMultiplied) return perf::Alpha::Premultiplied;
  if (premult == kOfxImageUnPreMultiplied) return perf::Alpha::Straight;
  if (premult == kOfxImageOpaque) return perf::Alpha::None;
  fail("image premultiplication is not supported: " + premult);
}

// Reads one full frame, top row first. Validates depth, components, full region of definition, stride and origin.
void readPicture(Host& h, perf::Role role, std::int64_t frame, perf::Picture& out) {
  const Clip& clip = clipOf(h, role);
  if (clip.handle == nullptr) fail("clip unavailable");
  if (role == perf::Role::Mask && !clip.connected) fail("Match mask is not connected");
  if (!clip.connected) fail("clip is not connected");
  if (frame < clip.first || frame > clip.last) fail("frame " + std::to_string(frame) + " is outside the clip range");
  const ofx::Suites& s = h.common->suites();
  const OfxTime time = static_cast<OfxTime>(frame);

  OfxPropertySetHandle image = nullptr;
  if (s.imageEffect->clipGetImage(clip.handle, time, nullptr, &image) != kOfxStatOK || image == nullptr) {
    fail("clipGetImage failed at frame " + std::to_string(frame));
  }
  ImageHold hold(s, image);

  int b[4] = {0, 0, 0, 0};
  for (int i = 0; i < 4; ++i) {
    if (!propInt(s, image, kOfxImagePropBounds, i, &b[i])) fail("image bounds unreadable");
  }
  const std::int64_t w = static_cast<std::int64_t>(b[2]) - b[0];
  const std::int64_t hh = static_cast<std::int64_t>(b[3]) - b[1];
  if (w <= 0 || hh <= 0) fail("image bounds are empty");
  if (b[0] != 0 || b[1] != 0) fail("image bounds do not start at the region origin");
  if (w != clip.formatWidth || hh != clip.formatHeight) {
    fail("image does not cover the full region of definition");
  }

  std::string depth, components, premult;
  if (!propString(s, image, kOfxImageEffectPropPixelDepth, depth) || depth != kOfxBitDepthFloat) {
    fail("pixel depth must be float");
  }
  const bool isMask = role == perf::Role::Mask;
  if (!propString(s, image, kOfxImageEffectPropComponents, components)) fail("components unreadable");
  if (components != (isMask ? kOfxImageComponentAlpha : kOfxImageComponentRGBA)) {
    fail(std::string("components must be ") + (isMask ? "Alpha" : "RGBA"));
  }
  int rowBytes = 0;
  if (!propInt(s, image, kOfxImagePropRowBytes, 0, &rowBytes)) fail("row stride unreadable");
  const std::int64_t bytesPerPixel = isMask ? 4 : 16;
  if (std::llabs(static_cast<long long>(rowBytes)) < w * bytesPerPixel) fail("row stride is shorter than the row");
  void* data = nullptr;
  if (!propPointer(s, image, kOfxImagePropData, &data) || data == nullptr) fail("image data unavailable");
  if (!isMask && !propString(s, image, kOfxImageEffectPropPreMultiplication, premult)) fail("premultiplication unreadable");

  const std::uint32_t width = static_cast<std::uint32_t>(w);
  const std::uint32_t height = static_cast<std::uint32_t>(hh);
  out.width = width;
  out.height = height;
  out.formatWidth = width;
  out.formatHeight = height;
  out.originX = 0;
  out.originY = 0;
  out.rgba.assign(static_cast<std::size_t>(width) * height * 4, 0.0f);
  out.scalarMask = isMask;
  out.alpha = isMask ? perf::Alpha::None : alphaOf(premult);

  const char* base = static_cast<const char*>(data);
  // Copies are complete before the hold releases the image.
  for (std::uint32_t r = 0; r < height; ++r) {
    // OFX rows are bottom-up: top-first row r is host row (height - 1 - r) from the data pointer.
    const std::uint32_t row = height - 1 - r;
    const char* src = base + static_cast<std::ptrdiff_t>(row) * rowBytes;
    float* dst = &out.rgba[static_cast<std::size_t>(r) * width * 4];
    if (isMask) {
      const float* a = reinterpret_cast<const float*>(src);
      for (std::uint32_t x = 0; x < width; ++x) {
        const float v = a[x];
        dst[x * 4 + 0] = v;
        dst[x * 4 + 1] = v;
        dst[x * 4 + 2] = v;
        dst[x * 4 + 3] = v;
      }
    } else {
      std::memcpy(dst, src, static_cast<std::size_t>(width) * 16);
    }
  }
}

// Frame metadata for the store. The identity covers the independent role origin and rate.
store::FrameMeta frameMeta(const Host& h, perf::Role role, std::int64_t frame, std::uint32_t w, std::uint32_t hh) {
  const Clip& c = clipOf(h, role);
  store::FrameMeta m;
  m.role = role == perf::Role::Source ? "source" : "target";
  m.frame = frame;
  m.rangeFirst = c.first;
  m.rangeLast = c.last;
  m.time = frameTime(frame, c.fps);
  m.timeOrigin = frameTime(0, c.fps);
  m.fps = toStore(c.fps);
  m.par = store::Rational{1, 1};
  m.view = kViewName;
  m.proxy[0] = store::Rational{1, 1};
  m.proxy[1] = store::Rational{1, 1};
  m.format[0] = 0;
  m.format[1] = 0;
  m.format[2] = w;
  m.format[3] = hh;
  m.bbox[0] = 0;
  m.bbox[1] = 0;
  m.bbox[2] = w;
  m.bbox[3] = hh;
  m.channels = "RGBA";
  return m;
}

store::MaskMeta maskMeta(const Host& h, std::int64_t frame, std::uint32_t w, std::uint32_t hh) {
  const Clip& c = h.mask;
  store::MaskMeta m;
  m.frame = frame;
  m.rangeFirst = c.first;
  m.rangeLast = c.last;
  m.time = frameTime(frame, c.fps);
  m.timeOrigin = frameTime(0, c.fps);
  m.fps = toStore(c.fps);
  m.par = store::Rational{1, 1};
  m.view = kViewName;
  m.proxy[0] = store::Rational{1, 1};
  m.proxy[1] = store::Rational{1, 1};
  m.format[0] = 0;
  m.format[1] = 0;
  m.format[2] = w;
  m.format[3] = hh;
  m.bbox[0] = 0;
  m.bbox[1] = 0;
  m.bbox[2] = w;
  m.bbox[3] = hh;
  return m;
}

perf::Role toPerf(store::Role role) {
  switch (role) {
    case store::Role::Source: return perf::Role::Source;
    case store::Role::Mask: return perf::Role::Mask;
    case store::Role::Target: break;
  }
  return perf::Role::Target;
}

store::Role toStoreRole(perf::Role role) {
  switch (role) {
    case perf::Role::Source: return store::Role::Source;
    case perf::Role::Mask: return store::Role::Mask;
    case perf::Role::Target: break;
  }
  return store::Role::Target;
}

// Feeds one evaluated picture to the store in its own encoding: rows bottom-to-top, columns left-to-right.
void feedPicture(const Host& h, perf::Role role, std::int64_t frame, const perf::Picture& pic, store::FrameConsumer& consumer) {
  const std::size_t w = pic.width, hh = pic.height;
  const bool mask = role == perf::Role::Mask;
  if (mask) consumer.mask(maskMeta(h, frame, pic.width, pic.height));
  else consumer.image(frameMeta(h, role, frame, pic.width, pic.height));
  std::vector<float> alpha(mask ? w : 0);
  for (std::size_t y = hh; y > 0; --y) {
    const float* row = pic.rgba.data() + (y - 1) * w * 4;
    if (mask) {
      for (std::size_t x = 0; x < w; ++x) alpha[x] = row[x * 4];
      row = alpha.data();
    }
    consumer.pixels(reinterpret_cast<const std::uint8_t*>(row), w);
  }
}

// Store reader that evaluates the host now (fresh read for publication and for render verification).
store::InputReader hostInputReader(Host& h) {
  return [&h](const store::InputKey& key, store::FrameConsumer& consumer) {
    if (key.view != kViewName) fail("input view does not match the single stream");
    const perf::Role role = toPerf(key.role);
    perf::Picture pic;
    pollHost(h);
    // A cached cancellation stops the read immediately: an aborted host is never hashed or fed, so the
    // store's own cancelled contract reports the abort instead of a hashing or InputsChanged outcome.
    if (h.cancelled->load()) throw store::StoreError(store::Code::Cancelled, "result store: cancelled");
    readPicture(h, role, key.frame, pic);
    feedPicture(h, role, key.frame, pic, consumer);
  };
}

// Store reader over an already evaluated picture (analysis recording and render verification).
store::InputReader pictureReader(const Host& h, const perf::Picture& pic, perf::Role role, std::int64_t frame) {
  return [&h, &pic, role, frame](const store::InputKey& key, store::FrameConsumer& consumer) {
    if (key.view != kViewName || key.frame != frame || toPerf(key.role) != role) {
      fail("input key does not match the evaluated picture");
    }
    feedPicture(h, role, frame, pic, consumer);
  };
}

// Engine reader: each read is a full host evaluation; failures return false with the reason.
class HostReader final : public perf::FrameReader {
 public:
  explicit HostReader(Host& h) : h_(h) {}
  bool read(perf::Role role, std::int64_t frame, perf::Picture& out, std::string& error) override {
    try {
      pollHost(h_);
      // A cached cancellation stops the read before the host is touched. The engine classifies a failed
      // read through its own cancelled hook, so this stays a cancellation, never a genuine failure.
      if (h_.cancelled->load()) {
        error = "cancelled";
        return false;
      }
      readPicture(h_, role, frame, out);
      return true;
    } catch (const std::exception& e) {
      error = e.what();
      return false;
    }
  }

 private:
  Host& h_;
};

// A render owns only one row of evaluated pictures. Store verification must
// finish before the engine can read them. No host handles survive readPicture.
class VerifiedRow final : public perf::FrameReader, public perf::InputIdentity {
 public:
  store::InputReader collect(Host& h) {
    return [this, &h](const store::InputKey& key, store::FrameConsumer& consumer) {
      if (key.view != kViewName || pictures_.size() >= 4) fail("Invalid row dependencies");
      pollHost(h);
      if (h.cancelled->load()) throw store::StoreError(store::Code::Cancelled, "Render cancelled");
      const auto role = toPerf(key.role);
      auto& pic = pictures_[{role, key.frame}];
      readPicture(h, role, key.frame, pic);
      feedPicture(h, role, key.frame, pic, consumer);
    };
  }
  bool read(perf::Role role, std::int64_t frame, perf::Picture& out, std::string& error) override {
    const auto it = pictures_.find({role, frame});
    if (it == pictures_.end()) {
      error = "Missing verified row dependency";
      return false;
    }
    // A pair of proofs may refer to the same Source. Keep only the two
    // possible Source entries reusable, transfer Target and mask directly.
    if (role == perf::Role::Source) out = it->second;
    else out = std::move(it->second);
    last_ = it->first;
    pixels_ = out.rgba.data();
    return true;
  }
  bool record(perf::Role, std::int64_t, const perf::Picture&, std::string&) override { return false; }
  bool verify(perf::Role role, std::int64_t frame, const perf::Picture& picture) override {
    // Reconstruction calls verify immediately on the same freshly returned buffer.
    const bool match = last_ == std::make_pair(role, frame) && pixels_ && pixels_ == picture.rgba.data();
    pixels_ = nullptr;
    return match;
  }
 private:
  std::map<std::pair<perf::Role, std::int64_t>, perf::Picture> pictures_;
  std::pair<perf::Role, std::int64_t> last_{};
  const float* pixels_ = nullptr;
};

// Analysis-time identity: records each evaluated input into the publication job. verify() re-checks a later read of the
// same input against the digest recorded here (the sampling stage refuses a Source frame that changed since staging).
class RecordingIdentity final : public perf::InputIdentity {
 public:
  RecordingIdentity(Host& h, store::PublishJob& job) : h_(h), job_(job) {}
  bool record(perf::Role role, std::int64_t frame, const perf::Picture& picture, std::string& error) override {
    try {
      const store::InputKey key{toStoreRole(role), frame, kViewName};
      recorded_[{static_cast<int>(role), frame}] = job_.recordInput(key, pictureReader(h_, picture, role, frame));
      return true;
    } catch (const std::exception& e) {
      error = e.what();
      return false;
    }
  }
  bool verify(perf::Role role, std::int64_t frame, const perf::Picture& picture) override {
    const auto known = recorded_.find({static_cast<int>(role), frame});
    if (known == recorded_.end()) return false;
    const store::InputKey key{toStoreRole(role), frame, kViewName};
    return store::digestInput(key, pictureReader(h_, picture, role, frame)) == known->second;
  }

 private:
  Host& h_;
  store::PublishJob& job_;
  std::map<std::pair<int, std::int64_t>, store::Digest> recorded_;
};

// Name of the payload that holds one synthesized sample. Slot indices are the engine's (SampledRow::index).
std::string slotName(std::uint32_t slot) { return "slot-" + std::to_string(slot) + ".bin"; }

// Analysis-time sample storage: each synthesized picture becomes a payload of the publication job. reserve() checks the
// bytes against the free space of the results root before the RIFE worker opens. Reads are not used during analysis.
class PublishSlots final : public perf::SlotStore {
 public:
  PublishSlots(store::PublishJob& job, const std::string& root) : job_(job), root_(root) {}
  bool reserve(std::uint64_t bytes, std::string& error) override {
    std::error_code ec;
    std::filesystem::path p = std::filesystem::u8path(root_);
    while (!std::filesystem::exists(p, ec) && p.has_parent_path() && p.parent_path() != p) p = p.parent_path();
    if (ec) {
      error = "unavailable";
      return false;
    }
    const std::filesystem::space_info info = std::filesystem::space(p, ec);
    if (ec) {
      error = "unavailable";
      return false;
    }
    if (info.available < bytes) {
      error = "insufficient";
      return false;
    }
    return true;
  }
  bool put(std::uint32_t slot, const std::uint8_t* bytes, std::size_t size, std::string& error) override {
    try {
      job_.addPayload(slotName(slot), bytes, size);
      return true;
    } catch (const std::exception& e) {
      error = e.what();
      return false;
    }
  }
  bool get(std::uint32_t, std::vector<std::uint8_t>&, std::string& error) override {
    error = "analysis storage is write-only";
    return false;
  }

 private:
  store::PublishJob& job_;
  std::string root_;
};

// Render-time sample storage: the saved sample payloads of the one output being rendered, already verified against
// the manifest by verifyForRender. Read-only; render never writes.
class RecordedSlots final : public perf::SlotStore {
 public:
  RecordedSlots(const store::OutputRecord& record, const std::vector<std::vector<std::uint8_t>>& files)
      : record_(record), files_(files) {}
  bool reserve(std::uint64_t, std::string& error) override {
    error = "read-only";
    return false;
  }
  bool put(std::uint32_t, const std::uint8_t*, std::size_t, std::string& error) override {
    error = "read-only";
    return false;
  }
  bool get(std::uint32_t slot, std::vector<std::uint8_t>& bytes, std::string& error) override {
    const std::string name = slotName(slot);
    for (std::size_t i = 0; i < record_.files.size() && i < files_.size(); ++i) {
      if (record_.files[i] == name) {
        bytes = files_[i];
        return true;
      }
    }
    error = "saved sample is not part of this result";
    return false;
  }

 private:
  const store::OutputRecord& record_;
  const std::vector<std::vector<std::uint8_t>>& files_;
};

// Resolves the packaged tools folder: <bundle>/Contents/Resources/tools, the same layout Frame Repair uses. The address
// of this function identifies the module, so the lookup does not depend on the working directory or the host program.
// Empty when the bundle cannot be located.
std::string bundleToolsFolder() {
  std::filesystem::path binary;
#ifdef _WIN32
  HMODULE handle = nullptr;
  if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         reinterpret_cast<LPCWSTR>(&bundleToolsFolder), &handle) != 0) {
    constexpr DWORD kCapacity = 32768;
    std::wstring buffer(kCapacity, L'\0');
    const DWORD length = GetModuleFileNameW(handle, buffer.data(), kCapacity);
    // A length at capacity means the module path was truncated: the bundle is not located.
    if (length > 0 && length < kCapacity) binary = std::filesystem::path(std::wstring(buffer.data(), length));
  }
#else
  Dl_info info{};
  if (dladdr(reinterpret_cast<void*>(&bundleToolsFolder), &info) != 0 && info.dli_fname != nullptr) {
    binary = std::filesystem::path(info.dli_fname);
  }
#endif
  if (binary.empty()) return std::string();
  return (binary.parent_path().parent_path() / "Resources" / "tools").u8string();
}

// A required packaged file. Refuses by name when the tools folder or the file is missing: there is no fallback.
std::string requiredTool(const std::string& tools, const char* name) {
  std::error_code ec;
  const std::filesystem::path p = std::filesystem::u8path(tools) / name;
  if (tools.empty() || !std::filesystem::is_regular_file(p, ec)) {
    fail(std::string("Shiftloom Motion Align: ") + name + " is missing from the bundle's Resources/tools folder.");
  }
  return p.u8string();
}

// The app's per-user data folder (SHIFTLOOM_DATA_DIR, else the app default). Holds the RIFE profiles and face runtime.
std::string dataDirectory() { return shiftloom::fr::defaultDataDir().u8string(); }

// Only parsed structure is reused. verifyForRender checks the file and
// current upstream identities on every request, even on a cache hit.
const perf::Analysis& parsedRowAnalysis(const store::Manifest& m, const std::vector<std::uint8_t>& bytes,
                                        std::int64_t frame) {
  struct Entry {
    std::string root, generation;
    std::vector<std::uint8_t> bytes;
    perf::Analysis analysis;
  };
  thread_local Entry last;
  if (last.root != m.root || last.generation != m.relativeGeneration() || last.bytes != bytes) {
    Entry next{m.root, m.relativeGeneration(), bytes, {}};
    std::string error;
    if (!perf::parseAnalysis(std::string(bytes.begin(), bytes.end()), next.analysis, error))
      fail(store::renderFailureText(store::Kind::MotionAlign, frame, store::Reason::DamagedRecord));
    last = std::move(next);
  }
  return last.analysis;
}

// Alpha conversion of an evaluated picture into the output clip's convention.
std::vector<float> convertAlpha(const perf::Picture& in, perf::Alpha target) {
  std::vector<float> out = in.rgba;
  if (target == perf::Alpha::None) {
    for (std::size_t i = 0; i < out.size(); i += 4) out[i + 3] = 1.0f;
    return out;
  }
  if (in.alpha == perf::Alpha::None || in.alpha == target) return out;
  for (std::size_t i = 0; i < out.size(); i += 4) {
    const float a = out[i + 3];
    if (in.alpha == perf::Alpha::Premultiplied && target == perf::Alpha::Straight) {
      for (int k = 0; k < 3; ++k) out[i + k] = a > 0.0f ? out[i + k] / a : 0.0f;
    } else if (in.alpha == perf::Alpha::Straight && target == perf::Alpha::Premultiplied) {
      for (int k = 0; k < 3; ++k) out[i + k] *= a;
    }
  }
  return out;
}

void writeOutput(const ofx::Suites& s, OfxPropertySetHandle image, const perf::Picture& picture) {
  int b[4] = {0, 0, 0, 0};
  for (int i = 0; i < 4; ++i) {
    if (!propInt(s, image, kOfxImagePropBounds, i, &b[i])) fail("output bounds unreadable");
  }
  if (b[0] != 0 || b[1] != 0 || b[2] != static_cast<int>(picture.width) || b[3] != static_cast<int>(picture.height)) {
    fail("output window does not match the full Target frame (tiled output is not supported)");
  }
  std::string depth, premult;
  if (!propString(s, image, kOfxImageEffectPropPixelDepth, depth) || depth != kOfxBitDepthFloat) fail("output depth must be float");
  if (!propString(s, image, kOfxImageEffectPropPreMultiplication, premult)) fail("output premultiplication unreadable");
  const perf::Alpha target = alphaOf(premult);
  int rowBytes = 0;
  if (!propInt(s, image, kOfxImagePropRowBytes, 0, &rowBytes)) fail("output stride unreadable");
  void* data = nullptr;
  if (!propPointer(s, image, kOfxImagePropData, &data) || data == nullptr) fail("output data unavailable");
  const std::uint32_t w = picture.width, hh = picture.height;
  if (std::llabs(static_cast<long long>(rowBytes)) < static_cast<long long>(w) * 16) fail("output stride is shorter than the row");

  const std::vector<float> rgba = convertAlpha(picture, target);
  char* base = static_cast<char*>(data);
  for (std::uint32_t r = 0; r < hh; ++r) {
    const std::uint32_t row = hh - 1 - r;
    std::memcpy(base + static_cast<std::ptrdiff_t>(row) * rowBytes, &rgba[static_cast<std::size_t>(r) * w * 4], static_cast<std::size_t>(w) * 16);
  }
}

// ---------------------------------------------------------------------------
// Timelines, outputs and status
// ---------------------------------------------------------------------------

perf::Timeline buildTimeline(const Clip& clip, perf::Role role) {
  perf::Timeline t;
  t.start = clip.first;
  t.fps = clip.fps;
  t.formatWidth = clip.formatWidth;
  t.formatHeight = clip.formatHeight;
  t.originX = 0;
  t.originY = 0;
  t.rows.reserve(static_cast<std::size_t>(clip.last - clip.first + 1));
  for (std::int64_t f = clip.first; f <= clip.last; ++f) {
    perf::RowSample row;
    row.kind = perf::SampleKind::Native;
    row.ordinal = f;
    row.rate = clip.fps;
    row.sourceId = role == perf::Role::Source ? 2u : 1u;
    t.rows.push_back(row);
  }
  return t;
}

// One output per Target row. Each output lists exactly what its render reads (mirrors engine/perf/Reconstruction.cpp
// renderRow): the Target, the Match mask when connected, the donor Source frames, and for a synthesized sample its
// saved payload. The analysis payload is always first.
std::vector<store::OutputRecord> outputsFor(const perf::Analysis& an, bool mask) {
  if (an.sampled && an.samples.rows.size() != an.recipes.size()) fail("analysis sample rows do not match the Target rows");
  std::vector<store::OutputRecord> outputs;
  outputs.reserve(an.recipes.size());
  for (std::size_t row = 0; row < an.recipes.size(); ++row) {
    const perf::Recipe& recipe = an.recipes[row];
    store::OutputRecord rec;
    rec.frame = recipe.targetFrame;
    rec.view = kViewName;
    rec.state = store::OutputState::Resolved;
    rec.required.push_back(store::InputKey{store::Role::Target, recipe.targetFrame, kViewName});
    const auto needSource = [&rec](std::int64_t frame) {
      const store::InputKey key{store::Role::Source, frame, kViewName};
      if (std::find(rec.required.begin(), rec.required.end(), key) == rec.required.end()) rec.required.push_back(key);
    };
    if (!an.sampled) {
      const std::size_t donorCount = recipe.method == 2 ? 2 : 1;
      for (std::size_t k = 0; k < donorCount; ++k) {
        const std::uint32_t idx = recipe.donorIndex[k];
        if (idx >= an.donorFrames.size()) fail("analysis donor index out of range");
        needSource(an.donorFrames[idx]);
      }
    } else {
      // A held row renders its active row's sample (renderRow).
      perf::SampledRow sample = an.samples.rows[row];
      if (sample.op == perf::SampleOpKind::Hold) {
        if (sample.index >= an.samples.rows.size()) fail("analysis hold row is out of range");
        sample = an.samples.rows[sample.index];
      }
      if (sample.op == perf::SampleOpKind::Direct) {
        if (sample.index >= an.donorFrames.size()) fail("analysis donor index out of range");
        needSource(an.donorFrames[sample.index]);
      } else if (sample.op == perf::SampleOpKind::Between) {
        if (sample.index >= an.samples.slots.size()) fail("analysis sample index out of range");
        const perf::Slot& slot = an.samples.slots[sample.index];
        needSource(slot.proof[0].graph);
        needSource(slot.proof[1].graph);
        rec.files.push_back(slotName(sample.index));
      } else {
        fail("analysis sample operation is not supported");
      }
    }
    if (mask) rec.required.push_back(store::InputKey{store::Role::Mask, recipe.targetFrame, kViewName});
    // Versioned inspection metadata, advisory only. Older manifests have an empty recipe.
    const bool held = recipe.held || (an.sampled && an.samples.rows[row].op == perf::SampleOpKind::Hold);
    rec.recipe = {1, recipe.method, std::uint8_t(held), std::uint8_t(recipe.flagged), recipe.tier};
    if (an.sampled) {
      const auto phase = an.samples.rows[row].phaseBits;
      for (int bit = 0; bit < 64; bit += 8) rec.recipe.push_back(std::uint8_t(phase >> bit));
    }
    rec.files.insert(rec.files.begin(), kAnalysisFile);
    outputs.push_back(std::move(rec));
  }
  return outputs;
}

void setStatus(const ofx::OfxCommon& c, void* instance, const std::string& text) {
  OfxParamHandle p = nullptr;
  if (paramHandle(c, instance, "status", &p) == kOfxStatOK && p != nullptr) {
    if (ofx::setParamString(c, p, text.c_str()) != kOfxStatOK)
      std::fprintf(stderr, "ShiftloomMotionAlign: %s\n", text.c_str());
  }
}

// Checked read (T20): a failed manifest read throws instead of reporting a false "no result yet".
std::string manifestText(const ofx::OfxCommon& c, void* instance) {
  std::string text;
  if (ofx::getParamString(c, requireParam(c, instance, "manifest"), text) != kOfxStatOK) {
    fail("the saved manifest could not be read");
  }
  return text;
}

// The definite outcome of a manifest switch. The store reports every false or throwing switch as
// "the previous result is kept"; only PreviousKept makes that claim true, so the caller needs the
// distinction to suppress the misleading claim when the active manifest is unknown.
enum class SwitchState { NotAttempted, PreviousKept, Applied, Indeterminate };

struct SwitchResult {
  SwitchState state = SwitchState::NotAttempted;
  std::string hostError;      // the write or the undo group reported a failure
  std::string rollbackError;  // restoring the previous value failed
};

// Transactional switch: snapshot the previous value, write inside one balanced undo group, and on any
// host failure attempt restoration and read the parameter back so the outcome is definite: previous
// confirmed -> false; the new value still active despite the host error -> true, with the host and
// rollback errors reported separately; neither confirmed -> Indeterminate.
bool switchManifest(const ofx::OfxCommon& c, void* instance, const std::string& text, SwitchResult& result) {
  result = SwitchResult{};
  OfxParamSetHandle set = nullptr;
  if (ofx::effectParamSet(c, instance, &set) != kOfxStatOK || set == nullptr) {
    result.state = SwitchState::PreviousKept;  // the parameter was never addressed; nothing was written
    return false;
  }
  OfxParamHandle p = nullptr;
  if (ofx::getParamHandle(c, set, "manifest", &p) != kOfxStatOK || p == nullptr) {
    result.state = SwitchState::PreviousKept;
    return false;
  }
  std::string previous;
  if (ofx::getParamString(c, p, previous) != kOfxStatOK) {
    // Refuse the publication before any edit when the old value cannot be snapshotted: nothing is
    // written, so the previous manifest is untouched and the kept claim stays true. The reason is
    // thrown through the store's callback-exception path so the status names it.
    result.state = SwitchState::PreviousKept;
    result.hostError = "the previous manifest value could not be snapshotted; the switch was refused before any edit";
    throw std::runtime_error(result.hostError);
  }
  ofx::ParamEditGroup group;
  if (group.begin(c, set, "Motion Align analysis") != kOfxStatOK) {
    result.state = SwitchState::PreviousKept;  // the group never opened; nothing was written
    return false;
  }
  // Indeterminate from the first mutation on and retained until an outcome is confirmed: an exception
  // anywhere after this point leaves the unconfirmed state, suppressing the "previous is kept" claim.
  result.state = SwitchState::Indeterminate;
  const OfxStatus wrote = ofx::setParamString(c, p, text.c_str());
  const OfxStatus ended = group.end();  // balanced exactly once; the destructor is a no-op afterwards
  if (wrote == kOfxStatOK && ended == kOfxStatOK) {
    result.state = SwitchState::Applied;
    return true;
  }
  result.hostError = wrote != kOfxStatOK ? "manifest write failed (" + std::to_string(wrote) + ")"
                                         : "manifest undo group failed (" + std::to_string(ended) + ")";
  const OfxStatus restored = ofx::setParamString(c, p, previous.c_str());
  if (restored != kOfxStatOK)
    result.rollbackError = "restoring the previous manifest failed (" + std::to_string(restored) + ")";
  std::string current;
  if (ofx::getParamString(c, p, current) != kOfxStatOK) {
    result.state = SwitchState::Indeterminate;  // the readback reported no definite state
    return false;
  }
  if (current == text) {
    result.state = SwitchState::Applied;  // the new value is active despite the host error
    return true;
  }
  if (current == previous) {
    result.state = SwitchState::PreviousKept;  // the previous value is confirmed active
    return false;
  }
  result.state = SwitchState::Indeterminate;
  return false;
}

// Status is a pure function of the saved manifest and the current controls (S-2a). Never writes the manifest.
void refreshStatus(const ofx::OfxCommon& c, void* instance) {
  std::string text;
  try {
    text = manifestText(c, instance);
  } catch (const std::exception&) {
    setStatus(c, instance, "The saved manifest could not be read.");
    return;
  }
  if (text.empty()) {
    setStatus(c, instance, kNoResult);
    return;
  }
  store::Manifest m;
  try {
    m = store::parseManifest(text);
  } catch (const std::exception&) {
    setStatus(c, instance, "Saved result is damaged or made by a newer plug-in. Press Analyse.");
    return;
  }
  try {
    const SnapshotInputs in = snapshotInputs(readControls(c, instance));
    const store::Pending pending = store::pendingChanges(m, in.settings, in.edits);
    if (pending.edits || pending.settings) {
      setStatus(c, instance, "Settings changed since Analyse. Press Analyse.");
      return;
    }
    if (clipConnected(c, instance, kMaskClip) != m.snapshot.maskConnected) {
      setStatus(c, instance, "Match mask changed since Analyse. Press Analyse.");
      return;
    }
    setStatus(c, instance, "Result ready.");
  } catch (const std::exception& e) {
    setStatus(c, instance, std::string("Settings invalid: ") + e.what());
  }
}

// Status for an exit that kept the saved manifest (failed or cancelled Analyse). Reuses the pending
// comparison refreshStatus applies — the saved manifest against the current controls and mask — and
// composes it with the outcome, so the status never claims a state the retained manifest does not
// support and never drops a saved-result error. Never throws.
std::string retainedStatus(const ofx::OfxCommon& c, void* instance, const std::string& outcome) {
  std::string text;
  try {
    text = manifestText(c, instance);
  } catch (const std::exception&) {
    return outcome + " The saved manifest could not be read.";
  }
  if (text.empty()) return outcome + " " + kNoResult;
  store::Manifest m;
  try {
    m = store::parseManifest(text);
  } catch (const std::exception&) {
    return outcome + " Saved result is damaged or made by newer plug-in. Press Analyse.";
  }
  try {
    const SnapshotInputs in = snapshotInputs(readControls(c, instance));
    const store::Pending pending = store::pendingChanges(m, in.settings, in.edits);
    if (pending.edits || pending.settings) return outcome + " Settings changed since Analyse. Press Analyse.";
    if (clipConnected(c, instance, kMaskClip) != m.snapshot.maskConnected)
      return outcome + " Match mask changed since Analyse. Press Analyse.";
    return outcome + " The previous result is still ready.";
  } catch (const std::exception& e) {
    return outcome + " Settings invalid: " + e.what();
  }
}

void updateVisibility(const ofx::OfxCommon& c, void* instance, bool follow) {
  int method = 0;
  OfxPropertySetHandle whole = nullptr;
  if (ofx::getParamChoice(c, requireParam(c, instance, "sampling"), &method) == kOfxStatOK &&
      c.suites().parameter->paramGetPropertySet(requireParam(c, instance, "wholeFrames"), &whole) == kOfxStatOK)
    ofx::setPropInt(c, whole, kOfxParamPropEnabled, !follow && method == 0);
  const char* conditional[] = {"priority", "holdEnabled", "holdFrame"};
  for (const char* name : conditional) {
    OfxPropertySetHandle props = nullptr;
    if (c.suites().parameter->paramGetPropertySet(requireParam(c, instance, name), &props) == kOfxStatOK)
      ofx::setPropInt(c, props, kOfxParamPropEnabled, follow ? 1 : 0);
  }
}

std::string resultsRoot(const std::string& folder) {
  if (folder.empty()) return store::defaultResultsRoot();
  const bool absolute = folder[0] == '/' || (folder.size() > 2 && folder[1] == ':' && (folder[2] == '\\' || folder[2] == '/'));
  if (!absolute) fail("Results folder must be an absolute path");
  return folder;
}

// ---------------------------------------------------------------------------
// Analyse (user button action) and Render
// ---------------------------------------------------------------------------

// The host's temporal clip access (kOfxImageEffectPropTemporalClipAccess on the host property set). Required for any
// frame other than the current one: Analyse reads every frame, and render reads saved donor frames.
bool hostTemporalAccess(const ofx::OfxCommon& c) {
  const OfxHost* host = c.host();
  if (host == nullptr || host->host == nullptr) return false;
  int supported = 0;
  return propInt(c.suites(), host->host, kOfxImageEffectPropTemporalClipAccess, 0, &supported) && supported != 0;
}

void runAnalyse(const ofx::OfxCommon& c, void* instance) {
  const Controls ctl = readControls(c, instance);
  std::atomic<bool> cancelled{false};
  std::atomic<float> fraction{0.0f};
  ofx::ProgressScope progress;
  SwitchResult switchResult;  // filled by the switchManifest callback; read after/around publish
  Host h;
  h.common = &c;
  h.instance = instance;
  h.cancelled = &cancelled;
  h.fraction = &fraction;
  h.progress = &progress;
  try {
    h.source = loadClip(h, kSourceClip);
    h.target = loadClip(h, kTargetClip);
    h.mask = loadClip(h, kMaskClip);
    if (!h.source.connected || !h.target.connected) fail("connect Source and Target before Analyse");
    if (!hostTemporalAccess(c)) {
      fail("the host does not provide temporal clip access, which Motion Align Analyse needs to read every frame");
    }
    if (progress.start(c, instance, "Analysing Motion Align") != kOfxStatOK) {
      // Route through the retained status: a previous result may still be active; never claim no result.
      setStatus(c, instance,
                retainedStatus(c, instance, "Progress is unavailable on this host; Analyse was not run."));
      return;
    }

    setStatus(c, instance, "Analysing Motion Align…");
    const SnapshotInputs in = snapshotInputs(ctl);
    const bool maskConnected = h.mask.connected;
    const bool fractional = ctl.sampling == 1 || ctl.sampling == 2;
    std::string toolsDir;
    if (ctl.followPerformance || fractional) {
      toolsDir = bundleToolsFolder();
      if (toolsDir.empty()) fail("Shiftloom Motion Align: the bundle's Resources/tools folder could not be located.");
    }
    perf::Request request;
    request.sampleFast = fractional;
    request.settings.followPerformance = ctl.followPerformance;
    request.settings.detectCuts = ctl.detectCuts;
    request.settings.wholeFrames = ctl.wholeFrames;
    request.settings.matchMask = maskConnected;
    request.settings.performance.priority = ctl.priority == 1 ? perf::Priority::Lips : perf::Priority::Face;
    request.settings.performance.anchors = in.anchors;
    if (in.holdEnabled) request.settings.performance.holdAfter = in.holdFrame;
    request.settings.performance.sampling =
        !fractional ? perf::Sampling::Whole : ctl.sampling == 2 ? perf::Sampling::RifeCuda : perf::Sampling::RifeCpu;
    request.target = buildTimeline(h.target, perf::Role::Target);
    request.source = buildTimeline(h.source, perf::Role::Source);

    const std::string root = resultsRoot(ctl.resultsFolder);
    store::PublishJob job(store::Kind::MotionAlign, root);
    HostReader reader(h);
    RecordingIdentity identity(h, job);
    PublishSlots slots(job, root);
    perf::Hooks hooks;
    hooks.reader = &reader;
    hooks.identity = &identity;
    hooks.slots = &slots;
    if (ctl.followPerformance) {
      // Face worker and its provisioning are resolved here; the engine verifies the runtime and refuses by name.
      request.face = perf::appFaceProvision(dataDirectory(), toolsDir, job.scratchDirectory());
      requiredTool(toolsDir, "motion_align_face.py");
      requiredTool(toolsDir, "motion-align-face-lock.txt");
    }
    if (fractional) {
      hooks.rife = perf::makeRifeFactory(dataDirectory(), requiredTool(toolsDir, "rife_worker.py"));
    }
    // Cancellation and progress hooks stay pure atomics: solver threads may call them and they never
    // touch the host. Host polling runs only through the callerCheckpoint, invoked synchronously on
    // the thread that entered analyse(); the dispatcher retains any thrown checkpoint exception, signals
    // stop across the solver lanes and surfaces Status::Failed before any result is interpreted.
    hooks.cancelled = [&cancelled]() { return cancelled.load(); };
    hooks.progress = [&fraction](perf::Stage, float f) { fraction.store(f); };
    hooks.callerCheckpoint = [&h]() { pollHost(h); };

    perf::Analysis analysis;
    perf::Failure failure;
    const perf::Status st = perf::analyse(request, hooks, analysis, failure);
    if (st == perf::Status::Cancelled || cancelled.load()) {
      setStatus(c, instance, retainedStatus(c, instance, "Analyse cancelled."));
      return;
    }
    if (st != perf::Status::Ok) {
      setStatus(c, instance, retainedStatus(c, instance, "Analyse failed: " + failure.message));
      return;
    }

    // The engine ran synchronously; poll the host now so an abort or progress refusal cancels before
    // serialization and any publication work start. A user cancellation caches and returns normally;
    // the cached flag is checked here. A genuine progress failure throws out of this scope.
    pollHost(h);
    if (cancelled.load()) {
      setStatus(c, instance, retainedStatus(c, instance, "Analyse cancelled."));
      return;
    }

    const std::string text = perf::serializeAnalysis(analysis);
    job.addPayload(kAnalysisFile, text.data(), text.size());

    store::Snapshot snapshot;
    snapshot.settings = in.settings;
    snapshot.edits = in.edits;
    snapshot.maskConnected = maskConnected;
    snapshot.outputs = outputsFor(analysis, maskConnected);

    store::PublishCallbacks callbacks;
    callbacks.reader = hostInputReader(h);
    callbacks.settings = [&c, instance]() { return snapshotInputs(readControls(c, instance)).settings; };
    callbacks.edits = [&c, instance]() { return snapshotInputs(readControls(c, instance)).edits; };
    callbacks.maskConnected = [&c, instance]() { return clipConnected(c, instance, kMaskClip); };
    // Every store cancellation check polls the host (including the final checks before the durable
    // rename and before the manifest switch): a host abort or progress ReplyNo caches the cancellation
    // and returns normally, and the cached flag is the answer; a genuine progress failure throws and
    // propagates by name instead.
    callbacks.cancelled = [&h, &cancelled]() {
      pollHost(h);
      return cancelled.load();
    };
    callbacks.switchManifest = [&c, instance, &switchResult](const std::string& manifest) {
      return switchManifest(c, instance, manifest, switchResult);
    };
    setStatus(c, instance, "Verifying analysed frames…");
    job.publish(snapshot, callbacks);
    if (switchResult.hostError.empty() && switchResult.rollbackError.empty()) {
      std::string ready = "Result ready.";
      if (analysis.sampled) {
        const auto count = std::count_if(analysis.samples.rows.begin(), analysis.samples.rows.end(),
            [](const auto& row) { return row.op == perf::SampleOpKind::Between; });
        ready += " " + std::to_string(count) + " RIFE frames.";
      }
      setStatus(c, instance, ready);
    } else {
      std::string warning = switchResult.hostError;
      if (!switchResult.rollbackError.empty()) {
        if (!warning.empty()) warning += "; ";
        warning += switchResult.rollbackError;
      }
      setStatus(c, instance, "Result ready. Manifest switch warning: " + warning + ".");
    }
  } catch (const store::StoreError& e) {
    if (e.code() == store::Code::Cancelled) {
      setStatus(c, instance, retainedStatus(c, instance, "Analyse cancelled."));
    } else if (e.code() == store::Code::InputsChanged) {
      setStatus(c, instance, retainedStatus(c, instance, "Inputs or settings changed during Analyse; press again."));
    } else if (e.code() == store::Code::ManifestSwitchFailed && switchResult.state != SwitchState::PreviousKept) {
      // No confirmed outcome: neither the write nor the readback confirmed the previous manifest is
      // active. This covers every unconfirmed state, including an exception raised mid-switch, so the
      // store's "previous result is kept" claim is never made here. Report the unknown result instead.
      setStatus(c, instance,
                "Analyse failed: the manifest switch result is unknown; neither the previous nor the new "
                "result is confirmed. Check the saved manifest before relying on a result.");
    } else {
      setStatus(c, instance, retainedStatus(c, instance, std::string("Analyse failed: ") + e.what()));
    }
  } catch (const std::exception& e) {
    if (cancelled.load()) {
      setStatus(c, instance, retainedStatus(c, instance, "Analyse cancelled."));
    } else {
      setStatus(c, instance, retainedStatus(c, instance, std::string("Analyse failed: ") + e.what()));
    }
  }
}

perf::Picture evaluate(const ofx::OfxCommon& c, void* instance, std::int64_t frame, int role) {
    const double time = static_cast<double>(frame);
    Host h;
    h.common = &c;
    h.instance = instance;
    std::atomic<bool> cancelled{false};
    std::atomic<float> fraction{0.0f};
    h.cancelled = &cancelled;
    h.fraction = &fraction;
    h.source = loadClip(h, kSourceClip);
    h.target = loadClip(h, kTargetClip);
    h.mask = loadClip(h, kMaskClip);

    if (role != 2) {
      perf::Picture raw;
      readPicture(h, role == 0 ? perf::Role::Source : perf::Role::Target, frame, raw);
      return raw;
    }
    OfxParamHandle manifestParam = requireParam(c, instance, "manifest");
    std::string text;
    if (ofx::getParamStringAtTime(c, manifestParam, static_cast<OfxTime>(time), text) != kOfxStatOK) fail("saved result unreadable");
    if (text.empty()) {
      // Genuinely absent result (no Analyse has published): the current Source picture passes through unchanged.
      HostReader passthrough(h);
      perf::Picture source;
      std::string error;
      if (!passthrough.read(perf::Role::Source, frame, source, error)) fail(error);
      return source;
    }

    store::Manifest m;
    try {
      m = store::parseManifest(text);
    } catch (const store::StoreError& e) {
      const store::Reason reason = e.code() == store::Code::NewerVersion ? store::Reason::NewerPlugin : store::Reason::DamagedRecord;
      fail(store::renderFailureText(store::Kind::MotionAlign, frame, reason));
    }
    if (m.kind != store::Kind::MotionAlign) {
      fail(store::renderFailureText(store::Kind::MotionAlign, frame, store::Reason::DamagedRecord));
    }

    VerifiedRow reader;
    const bool maskNow = h.mask.connected;
    const store::InputReader inputs = reader.collect(h);
    const store::RenderResult rr = store::verifyForRender(m, frame, kViewName, maskNow, inputs);

    // verifyForRender refuses any frame with no saved row for this kind, so rr.record is always present here.
    perf::Picture picture;
    if (rr.files.empty()) fail(store::renderFailureText(store::Kind::MotionAlign, frame, store::Reason::DamagedRecord));
    const std::vector<std::uint8_t>& bytes = rr.files[0];
    const auto& analysis = parsedRowAnalysis(m, bytes, frame);
    RecordedSlots slots(*rr.record, rr.files);
    perf::RenderSources sources;
    sources.reader = &reader;
    sources.identity = &reader;
    sources.slots = &slots;
    sources.cancelled = [&cancelled]() { return cancelled.load(); };
    perf::Failure failure;
    const perf::Status st = perf::render(analysis, frame, sources, picture, failure);
    if (st != perf::Status::Ok) fail(failure.message);
    return picture;
}

OfxStatus renderAction(const void* handle, OfxPropertySetHandle inArgs) {
  const ofx::OfxCommon& c = gCommon;
  void* instance = const_cast<void*>(handle);
  const ofx::Suites& s = c.suites();
  if (s.imageEffect == nullptr || s.property == nullptr || s.parameter == nullptr) return kOfxStatFailed;
  try {
    double time = 0.0;
    if (!propDouble(s, inArgs, kOfxPropTime, 0, &time) || !std::isfinite(time)) fail("render time unavailable");
    const std::int64_t frame = std::llround(time);
    if (std::fabs(time - static_cast<double>(frame)) > 1e-6) fail("render time is not an integer frame");

    double scale[2] = {1.0, 1.0};
    if (!propDouble(s, inArgs, kOfxImageEffectPropRenderScale, 0, &scale[0]) ||
        !propDouble(s, inArgs, kOfxImageEffectPropRenderScale, 1, &scale[1]) ||
        scale[0] != 1.0 || scale[1] != 1.0) {
      fail("render scale must be full (1:1)");
    }

    // Acquire the destination in the current render context, before any temporal
    // input requests. Keep its handle alive through verification and reconstruction.
    if (ofx::hostAborted(c, instance)) return kOfxStatFailed;
    OfxImageClipHandle out = nullptr;
    if (ofx::getClipHandle(c, instance, kOutputClip, &out) != kOfxStatOK || out == nullptr)
      fail("output clip unavailable");
    OfxPropertySetHandle image = nullptr;
    const OfxStatus fetched = s.imageEffect->clipGetImage(out, time, nullptr, &image);
    if (fetched != kOfxStatOK || image == nullptr) {
      if (fetched == kOfxStatErrMemory) return kOfxStatErrMemory;
      fail("output image unavailable at frame " + std::to_string(frame) +
           " (OFX status " + std::to_string(fetched) + ")");
    }
    ImageHold output(s, image);
    const auto finish = [&](const perf::Picture& picture) {
      if (ofx::hostAborted(c, instance)) return kOfxStatFailed;
      writeOutput(s, image, picture);
      ofx::clearError(c, instance);
      return kOfxStatOK;
    };

    return finish(evaluate(c, instance, frame, 2));
  } catch (const std::exception& e) {
    if (!ofx::hostAborted(c, instance))
      ofx::reportError(c, instance, "com.shiftloom.MotionAlign.render", e.what());
    return kOfxStatFailed;
  }
}

// ---------------------------------------------------------------------------
// Frames needed (kOfxImageEffectActionGetFramesNeeded)
// ---------------------------------------------------------------------------

struct ClipSpan {
  bool connected = false;
  std::int64_t first = 0;
  std::int64_t last = -1;
};

// Connection and frame range of a clip, from its properties only (no pixels and no region of definition).
ClipSpan clipSpan(const ofx::OfxCommon& c, void* instance, const char* name) {
  const ofx::Suites& s = c.suites();
  OfxImageClipHandle handle = nullptr;
  if (ofx::getClipHandle(c, instance, name, &handle) != kOfxStatOK || handle == nullptr) {
    fail(std::string("clip unavailable: ") + name);
  }
  OfxPropertySetHandle props = nullptr;
  if (s.imageEffect->clipGetPropertySet(handle, &props) != kOfxStatOK || props == nullptr) {
    fail(std::string("clip properties unavailable: ") + name);
  }
  int connected = 0;
  if (!propInt(s, props, kOfxImageClipPropConnected, 0, &connected)) fail(std::string("connection unreadable: ") + name);
  ClipSpan out;
  out.connected = connected != 0;
  if (!out.connected) return out;
  readBounds(c, instance, props, name, out.first, out.last);
  return out;
}

// A frame the render would read must lie inside a connected clip's range.
void requireFrame(const ClipSpan& span, const char* name, std::int64_t frame) {
  if (!span.connected) fail(std::string("clip is not connected: ") + name);
  if (frame < span.first || frame > span.last) {
    fail("frame " + std::to_string(frame) + " is outside the " + std::string(name) + " clip range");
  }
}

// Writes the needed frames of one input as inclusive [first, last] pairs of OfxImageClipPropFrameRange_<clip>, with
// consecutive frames merged. Indices are contiguous from zero, so each write is an existing index or the next one.
void writeFramesNeeded(const ofx::OfxCommon& c, OfxPropertySetHandle outArgs, const char* clipName,
                       std::vector<std::int64_t> frames) {
  std::sort(frames.begin(), frames.end());
  frames.erase(std::unique(frames.begin(), frames.end()), frames.end());
  const std::string property = std::string("OfxImageClipPropFrameRange_") + clipName;
  const OfxPropertySuiteV1* props = c.suites().property;
  int index = 0;
  for (std::size_t i = 0; i < frames.size();) {
    std::size_t j = i;
    while (j + 1 < frames.size() && frames[j + 1] == frames[j] + 1) ++j;
    if (props->propSetDouble(outArgs, property.c_str(), index, static_cast<double>(frames[i])) != kOfxStatOK ||
        props->propSetDouble(outArgs, property.c_str(), index + 1, static_cast<double>(frames[j])) != kOfxStatOK) {
      fail("frames-needed range could not be written for " + std::string(clipName));
    }
    index += 2;
    i = j + 1;
  }
}

// Frames needed for the frame at kOfxPropTime. Reads the active hidden manifest at that time, exactly as render does,
// and declares the saved dependencies of the single view: every Source donor (both fractional proofs and Hold
// dependencies are already in the saved record), the full current Target, and the Match mask when connected. An
// unrequested frame declares its Source picture only (render passes it through). No pixels, parameters or workers here.
OfxStatus framesNeededAction(const void* handle, OfxPropertySetHandle inArgs, OfxPropertySetHandle outArgs) {
  const ofx::OfxCommon& c = gCommon;
  void* instance = const_cast<void*>(handle);
  const ofx::Suites& s = c.suites();
  if (s.imageEffect == nullptr || s.property == nullptr || s.parameter == nullptr) return kOfxStatFailed;
  try {
    double time = 0.0;
    if (!propDouble(s, inArgs, kOfxPropTime, 0, &time) || !std::isfinite(time)) fail("frames-needed time unavailable");
    const std::int64_t frame = std::llround(time);
    if (std::fabs(time - static_cast<double>(frame)) > 1e-6) fail("render time is not an integer frame");

    OfxParamHandle manifestParam = requireParam(c, instance, "manifest");
    std::string text;
    if (ofx::getParamStringAtTime(c, manifestParam, static_cast<OfxTime>(time), text) != kOfxStatOK) {
      fail("saved result unreadable");
    }
    if (text.empty()) {
      // Nuke probes at zero even when the clip starts at one. The OFX
      // default is the current input time. Render still validates actual reads.
      return kOfxStatReplyDefault;
    }

    store::Manifest m;
    try {
      m = store::parseManifest(text);
    } catch (const store::StoreError& e) {
      const store::Reason reason = e.code() == store::Code::NewerVersion ? store::Reason::NewerPlugin : store::Reason::DamagedRecord;
      fail(store::renderFailureText(store::Kind::MotionAlign, frame, reason));
    }
    if (m.kind != store::Kind::MotionAlign) {
      fail(store::renderFailureText(store::Kind::MotionAlign, frame, store::Reason::DamagedRecord));
    }

    std::vector<std::int64_t> sourceFrames;
    std::vector<std::int64_t> targetFrames;
    std::vector<std::int64_t> maskFrames;
    const ClipSpan source = clipSpan(c, instance, kSourceClip);
    const ClipSpan target = clipSpan(c, instance, kTargetClip);
    const ClipSpan mask = clipSpan(c, instance, kMaskClip);
    const store::OutputRecord* record = m.find(frame, kViewName);
    if (!record) return kOfxStatReplyDefault;
    targetFrames.push_back(frame);
    for (const store::InputKey& key : record->required) {
      if (key.view != kViewName) fail("saved dependency is outside the single view");
      switch (key.role) {
        case store::Role::Source: sourceFrames.push_back(key.frame); break;
        case store::Role::Target: targetFrames.push_back(key.frame); break;
        case store::Role::Mask:
          // The Match mask is a dependency only while it is connected.
          if (mask.connected) maskFrames.push_back(key.frame);
          break;
      }
    }

    bool temporal = false;
    for (const std::int64_t f : sourceFrames) {
      requireFrame(source, kSourceClip, f);
      if (f != frame) temporal = true;
    }
    for (const std::int64_t f : targetFrames) requireFrame(target, kTargetClip, f);
    for (const std::int64_t f : maskFrames) requireFrame(mask, kMaskClip, f);
    if (temporal && !hostTemporalAccess(c)) {
      fail("the host does not provide temporal clip access, which this Motion Align result needs for its donor frames");
    }

    writeFramesNeeded(c, outArgs, kSourceClip, sourceFrames);
    if (!targetFrames.empty()) writeFramesNeeded(c, outArgs, kTargetClip, targetFrames);
    if (!maskFrames.empty()) writeFramesNeeded(c, outArgs, kMaskClip, maskFrames);
    return kOfxStatOK;
  } catch (const std::exception& e) {
    if (!ofx::hostAborted(c, instance))
      ofx::reportError(c, instance, "com.shiftloom.MotionAlign.framesNeeded", e.what());
    return kOfxStatFailed;
  }
}

// ---------------------------------------------------------------------------
// Region of definition and time domain
// ---------------------------------------------------------------------------

// The declared RoD follows the picture render would produce at this time: the Source clip's RoD before any
// publication (render passes the Source picture through), and the Target clip's RoD once the hidden active manifest
// exists (render writes the full Target frame, which writeOutput requires). A damaged or newer manifest is a named
// error, exactly as in render.
OfxStatus regionOfDefinitionAction(const void* handle, OfxPropertySetHandle inArgs, OfxPropertySetHandle outArgs) {
  const ofx::OfxCommon& c = gCommon;
  void* instance = const_cast<void*>(handle);
  const ofx::Suites& s = c.suites();
  if (s.imageEffect == nullptr || s.property == nullptr || s.parameter == nullptr) return kOfxStatFailed;
  try {
    double time = 0.0;
    if (!propDouble(s, inArgs, kOfxPropTime, 0, &time) || !std::isfinite(time)) fail("region-of-definition time unavailable");
    const std::int64_t frame = std::llround(time);
    if (std::fabs(time - static_cast<double>(frame)) > 1e-6) fail("region-of-definition time is not an integer frame");

    OfxParamHandle manifestParam = requireParam(c, instance, "manifest");
    std::string text;
    if (ofx::getParamStringAtTime(c, manifestParam, static_cast<OfxTime>(time), text) != kOfxStatOK) {
      fail("saved result unreadable");
    }

    const char* clipName = kSourceClip;
    if (!text.empty()) {
      store::Manifest m;
      try {
        m = store::parseManifest(text);
      } catch (const store::StoreError& e) {
        const store::Reason reason = e.code() == store::Code::NewerVersion ? store::Reason::NewerPlugin : store::Reason::DamagedRecord;
        fail(store::renderFailureText(store::Kind::MotionAlign, frame, reason));
      }
      if (m.kind != store::Kind::MotionAlign) {
        fail(store::renderFailureText(store::Kind::MotionAlign, frame, store::Reason::DamagedRecord));
      }
      // Geometry queries are not output requests. A missing solved row
      // is refused only when render actually needs its pixels.
      clipName = kTargetClip;
    }

    OfxImageClipHandle clip = nullptr;
    if (ofx::getClipHandle(c, instance, clipName, &clip) != kOfxStatOK || clip == nullptr) {
      fail(std::string("clip unavailable: ") + clipName);
    }
    OfxRectD rod{};
    if (s.imageEffect->clipGetRegionOfDefinition(clip, static_cast<OfxTime>(time), &rod) != kOfxStatOK) {
      fail(std::string("region of definition unavailable: ") + clipName);
    }
    const OfxPropertySuiteV1* props = s.property;
    if (props->propSetDouble(outArgs, kOfxImageEffectPropRegionOfDefinition, 0, rod.x1) != kOfxStatOK ||
        props->propSetDouble(outArgs, kOfxImageEffectPropRegionOfDefinition, 1, rod.y1) != kOfxStatOK ||
        props->propSetDouble(outArgs, kOfxImageEffectPropRegionOfDefinition, 2, rod.x2) != kOfxStatOK ||
        props->propSetDouble(outArgs, kOfxImageEffectPropRegionOfDefinition, 3, rod.y2) != kOfxStatOK) {
      fail("region of definition could not be written");
    }
    return kOfxStatOK;
  } catch (const std::exception& e) {
    if (!ofx::hostAborted(c, instance))
      ofx::reportError(c, instance, "com.shiftloom.MotionAlign.regionOfDefinition", e.what());
    return kOfxStatFailed;
  }
}

// GetTimeDomain carries no host time, but the manifest is explicitly non-animating (Animates disabled on the
// descriptor), so the saved value reads legally at any time. The domain follows the publication state instead of
// the old union: an empty manifest is the Source passthrough and the domain is the Source range; a valid active
// Motion Align manifest is the saved Target renders and the domain is the Target range. Unreadable, malformed or
// wrong-kind manifests and a disconnected selected input are refused, exactly as render refuses them.
OfxStatus timeDomainAction(const void* handle, OfxPropertySetHandle outArgs) {
  const ofx::OfxCommon& c = gCommon;
  void* instance = const_cast<void*>(handle);
  const ofx::Suites& s = c.suites();
  if (s.imageEffect == nullptr || s.property == nullptr || s.parameter == nullptr) return kOfxStatFailed;
  try {
    OfxParamHandle manifestParam = requireParam(c, instance, "manifest");
    std::string text;
    if (ofx::getParamStringAtTime(c, manifestParam, 0.0, text) != kOfxStatOK) {
      fail("saved result unreadable");
    }
    const char* clipName;
    if (text.empty()) {
      clipName = kSourceClip;
    } else {
      store::Manifest m;
      try {
        m = store::parseManifest(text);
      } catch (const store::StoreError& e) {
        // No frame exists in this action, so the frame-numbered renderFailureText is not used; the reason is kept.
        fail(e.code() == store::Code::NewerVersion
                 ? "saved result was made by a newer plug-in; press Analyse again"
                 : "saved result is damaged; press Analyse again");
      }
      if (m.kind != store::Kind::MotionAlign) {
        fail("saved result is not a Motion Align record; press Analyse again");
      }
      clipName = kTargetClip;
    }
    const ClipSpan span = clipSpan(c, instance, clipName);
    if (!span.connected) {
      fail(std::string("connect ") + clipName + ": the time domain needs its selected input clip connected");
    }
    const OfxPropertySuiteV1* props = s.property;
    if (props->propSetDouble(outArgs, kOfxImageEffectPropFrameRange, 0, static_cast<double>(span.first)) != kOfxStatOK ||
        props->propSetDouble(outArgs, kOfxImageEffectPropFrameRange, 1, static_cast<double>(span.last)) != kOfxStatOK) {
      fail("time domain could not be written");
    }
    return kOfxStatOK;
  } catch (const std::exception& e) {
    if (!ofx::hostAborted(c, instance))
      ofx::reportError(c, instance, "com.shiftloom.MotionAlign.timeDomain", e.what());
    return kOfxStatFailed;
  }
}

// ---------------------------------------------------------------------------
// Descriptor and instance callbacks
// ---------------------------------------------------------------------------

OfxStatus describeEffect(const ofx::OfxCommon& c, void* effect) {
  OfxPropertySetHandle props = nullptr;
  if (ofx::effectPropertySet(c, effect, &props) != kOfxStatOK || props == nullptr) return kOfxStatFailed;
  ofx::setPropString(c, props, kOfxPropLabel, kPluginLabel);
  ofx::setPropString(c, props, kOfxPropShortLabel, kPluginLabel);
  ofx::setPropString(c, props, kOfxPropLongLabel, kPluginLabel);
  ofx::setPropString(c, props, kOfxImageEffectPluginPropGrouping, "Shiftloom");
  ofx::setPropString(c, props, kOfxImageEffectPropSupportedContexts, kOfxImageEffectContextGeneral);
  ofx::setPropString(c, props, kOfxImageEffectPropSupportedPixelDepths, kOfxBitDepthFloat);
  ofx::setPropInt(c, props, kOfxImageEffectPropSupportsTiles, 0);
  ofx::setPropString(c, props, kOfxImageEffectPluginRenderThreadSafety, kOfxImageEffectRenderInstanceSafe);
  // The plug-in reads donor frames at other times, so the host must call GetFramesNeeded for each render.
  if (ofx::setPropInt(c, props, kOfxImageEffectPropTemporalClipAccess, 1) != kOfxStatOK) return kOfxStatFailed;

  return kOfxStatOK;
}

OfxStatus describeInContext(const ofx::OfxCommon& c, void* effect, const char* context) {
  if (context == nullptr || std::strcmp(context, kOfxImageEffectContextGeneral) != 0) return kOfxStatErrUnsupported;
  struct ClipDef {
    const char* name;
    const char* label;
    bool optional;
    const char* components;
  };
  const ClipDef defs[] = {
      {kSourceClip, "Source", false, kOfxImageComponentRGBA},
      {kTargetClip, "Target", false, kOfxImageComponentRGBA},
      {kMaskClip, "Match mask", true, kOfxImageComponentAlpha},
  };
  for (const ClipDef& d : defs) {
    OfxPropertySetHandle clip = nullptr;
    if (ofx::defineClip(c, effect, d.name, &clip) != kOfxStatOK || clip == nullptr) return kOfxStatFailed;
    ofx::setPropString(c, clip, kOfxPropLabel, d.label);
    ofx::setPropString(c, clip, kOfxImageEffectPropSupportedComponents, d.components);
    ofx::setPropInt(c, clip, kOfxImageClipPropOptional, d.optional ? 1 : 0);
    // Analyse reads every frame of Source, Target and the Match mask, so each input needs temporal access. Render's
    // declared dependencies stay current-frame Target and mask (GetFramesNeeded).
    if (ofx::setPropInt(c, clip, kOfxImageEffectPropTemporalClipAccess, 1) != kOfxStatOK) return kOfxStatFailed;
  }
  OfxPropertySetHandle output = nullptr;
  if (ofx::defineClip(c, effect, kOutputClip, &output) != kOfxStatOK || output == nullptr) return kOfxStatFailed;
  ofx::setPropString(c, output, kOfxImageEffectPropSupportedComponents, kOfxImageComponentRGBA);
  // Nuke constructs the instance controls from its context descriptor.
  OfxParamSetHandle params = nullptr;
  if (ofx::effectParamSet(c, effect, &params) != kOfxStatOK || params == nullptr) return kOfxStatFailed;

  definePreview(c, params);
  auto defineNamed = [&](const char* type, const char* name, const char* label) {
    OfxPropertySetHandle p = nullptr;
    if (ofx::defineParam(c, params, type, name, &p) != kOfxStatOK || p == nullptr) fail(std::string("param define: ") + name);
    ofx::setPropString(c, p, kOfxPropLabel, label);
    // Draft controls only affect a future Analyse. Only a published manifest
    // changes the render. Input range expressions are defined separately.
    if (std::strcmp(name, "manifest") != 0 && std::strcmp(type, kOfxParamTypePage) != 0)
      ofx::setPropInt(c, p, kOfxParamPropEvaluateOnChange, 0);
    return p;
  };
  auto boolDefault = [&](OfxPropertySetHandle p) { ofx::setPropInt(c, p, kOfxParamPropDefault, 0); };

  ofx::defineBounds(c, params, false);
  ofx::defineBounds(c, params, true);

  // Analyse: user push button. Status: display-only label. Detect cuts and Keep whole Source frames: default off.
  defineNamed(kOfxParamTypePushButton, "analyse", "Analyse");
  OfxPropertySetHandle status = defineNamed(kOfxParamTypeString, "status", "Status");
  ofx::setPropString(c, status, kOfxParamPropDefault, kNoResult);
  ofx::setParamMultilineOnSet(c, status, true);
  ofx::setPropInt(c, status, kOfxParamPropEnabled, 0);
  ofx::setPropInt(c, status, kOfxParamPropEvaluateOnChange, 0);
  ofx::setParamPersistantOnSet(c, status, false);

  boolDefault(defineNamed(kOfxParamTypeBoolean, "detectCuts", "Detect cuts"));
  boolDefault(defineNamed(kOfxParamTypeBoolean, "wholeFrames", "Keep whole Source frames"));
  boolDefault(defineNamed(kOfxParamTypeBoolean, "followPerformance", "Follow Performance"));

  OfxPropertySetHandle priority = defineNamed(kOfxParamTypeChoice, "priority", "Priority");
  ofx::setPropInt(c, priority, kOfxParamPropDefault, 0);
  if (c.suites().property->propSetString(priority, kOfxParamPropChoiceOption, 0, "Face") != kOfxStatOK ||
      c.suites().property->propSetString(priority, kOfxParamPropChoiceOption, 1, "Lips") != kOfxStatOK) {
    return kOfxStatFailed;
  }
  ofx::setPropInt(c, priority, kOfxParamPropEnabled, 0);

  OfxPropertySetHandle sampling = defineNamed(kOfxParamTypeChoice, "sampling", "Retime method");
  ofx::setPropInt(c, sampling, kOfxParamPropDefault, 0);
  if (c.suites().property->propSetString(sampling, kOfxParamPropChoiceOption, 0, "Automatic") != kOfxStatOK ||
      c.suites().property->propSetString(sampling, kOfxParamPropChoiceOption, 1, "RIFE CPU") != kOfxStatOK ||
      c.suites().property->propSetString(sampling, kOfxParamPropChoiceOption, 2, "RIFE CUDA") != kOfxStatOK ||
      c.suites().property->propSetString(sampling, kOfxParamPropChoiceOption, 3, "Whole Frames") != kOfxStatOK) {
    return kOfxStatFailed;
  }

  OfxPropertySetHandle pairs = defineNamed(kOfxParamTypeString, "pairs", "Pairs (target:source)");
  ofx::setPropString(c, pairs, kOfxParamPropDefault, "");
  ofx::setParamMultilineOnSet(c, pairs, true);

  OfxPropertySetHandle holdEnabled = defineNamed(kOfxParamTypeBoolean, "holdEnabled", "Hold after frame");
  boolDefault(holdEnabled);
  ofx::setPropInt(c, holdEnabled, kOfxParamPropEnabled, 0);
  OfxPropertySetHandle holdFrame = defineNamed(kOfxParamTypeInteger, "holdFrame", "Hold frame (inclusive)");
  ofx::setPropInt(c, holdFrame, kOfxParamPropDefault, 0);
  ofx::setPropInt(c, holdFrame, kOfxParamPropEnabled, 0);

  OfxPropertySetHandle results = defineNamed(kOfxParamTypeString, "resultsFolder", "Results folder");
  ofx::setPropString(c, results, kOfxParamPropDefault, store::defaultResultsRoot().c_str());
  ofx::setPropInt(c, results, kOfxParamPropEvaluateOnChange, 0);

  // Hidden persistent manifest: the active snapshot (S-2a). Written only by Analyse, through a grouped param edit.
  OfxPropertySetHandle manifest = defineNamed(kOfxParamTypeString, "manifest", "Manifest");
  ofx::setPropString(c, manifest, kOfxParamPropDefault, "");
  ofx::setParamSecretOnSet(c, manifest, true);
  ofx::setParamPersistantOnSet(c, manifest, true);
  ofx::setParamCanUndoOnSet(c, manifest, true);
  // The manifest is explicitly non-animating saved state (T20 F4): disabling Animates on the descriptor is what
  // makes the time-free read in GetTimeDomain legal. Checked, so the property is actually disabled.
  if (ofx::setParamAnimatesOnSet(c, manifest, false) != kOfxStatOK) return kOfxStatFailed;

  OfxPropertySetHandle page = defineNamed(kOfxParamTypePage, "motionAlignPage", "Motion Align");
  int index = 0;
  for (const char* name : {"analyse", "status", "detectCuts", "sampling", "wholeFrames", "followPerformance",
                           "priority", "pairs", "holdEnabled", "holdFrame", "resultsFolder"}) {
    if (c.suites().property->propSetString(page, kOfxParamPropPageChild, index++, name) != kOfxStatOK)
      return kOfxStatFailed;
  }
  return kOfxStatOK;
}

OfxStatus createInstance(const ofx::OfxCommon&, void*, OfxPropertySetHandle, OfxPropertySetHandle) {
  // Parameter reads are not legal here; the defaults disable the Follow-only controls and show the status.
  return kOfxStatOK;
}

OfxStatus destroyInstance(const ofx::OfxCommon&, void*) { return kOfxStatOK; }

OfxStatus instanceChanged(const ofx::OfxCommon& c, void* instance, OfxPropertySetHandle inArgs, OfxPropertySetHandle) {
  ofx::ChangeInfo info;
  if (ofx::classifyChange(c, inArgs, info) != kOfxStatOK) return kOfxStatFailed;
  if (!info.isParameter) return kOfxStatOK;
  try {
    if (info.name == "shiftloomPreview") return previewAction([&](Preview& request) {
      auto pic = evaluate(c, instance, request.frame, request.role);
      request.sample(pic.width, pic.height, [&](int x, int y) {
        return pic.rgba.data() + (std::size_t(y) * pic.width + x) * 4;
      });
    });
    if (info.name == "analyse") {
      JobGuard guard;
      if (!guard.acquired) return kOfxStatFailed;
      runAnalyse(c, instance);
      return kOfxStatOK;
    }
    if (info.name == "followPerformance" || info.name == "sampling") {
      bool follow = false;
      if (ofx::getParamBool(c, requireParam(c, instance, "followPerformance"), &follow) != kOfxStatOK) return kOfxStatFailed;
      updateVisibility(c, instance, follow);
    }
    refreshStatus(c, instance);
    return kOfxStatOK;
  } catch (const std::exception& e) {
    setStatus(c, instance, std::string("Settings invalid: ") + e.what());
    return kOfxStatOK;
  }
}

const ofx::EffectCallbacks kCallbacks = {
    describeEffect,
    describeInContext,
    createInstance,
    destroyInstance,
    instanceChanged,
};

void setHostThunk(OfxHost* host) { gCommon.setHost(host); }

OfxStatus mainEntryThunk(const char* action, const void* handle, OfxPropertySetHandle inArgs, OfxPropertySetHandle outArgs) {
  try {
    if (action == nullptr) return kOfxStatReplyDefault;
    if (std::strcmp(action, kOfxImageEffectActionRender) == 0) return renderAction(handle, inArgs);
    if (std::strcmp(action, kOfxImageEffectActionGetFramesNeeded) == 0) {
      return framesNeededAction(handle, inArgs, outArgs);
    }
    if (std::strcmp(action, kOfxImageEffectActionGetRegionOfDefinition) == 0) {
      return regionOfDefinitionAction(handle, inArgs, outArgs);
    }
    if (std::strcmp(action, kOfxImageEffectActionGetTimeDomain) == 0) {
      return timeDomainAction(handle, outArgs);
    }
    return ofx::dispatchAction(gCommon, kCallbacks, action, handle, inArgs, outArgs);
  } catch (...) {
    return kOfxStatFailed;
  }
}

OfxPlugin gPlugin = {
    kOfxImageEffectPluginApi,
    1,
    kPluginId,
    1,
    0,
    setHostThunk,
    mainEntryThunk,
};

}  // namespace

extern "C" {

OfxExport int OfxGetNumberOfPlugins(void) { return 1; }

OfxExport OfxPlugin* OfxGetPlugin(int nth) { return nth == 0 ? &gPlugin : nullptr; }

}  // extern "C"
