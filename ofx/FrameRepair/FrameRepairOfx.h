// Shiftloom Frame Repair OFX bundle (R3.1 T18): shared declarations.
//
// Scope: standard OpenFX single-view projects only. The bundle reads the host's sole image stream
// (the Source clip) and never asks the host for a named view. Every store key and digest uses the
// stable identifier kViewId. Multi-view or named-view projects are outside this contract.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

#include "OfxCommon.h"
#include "framerepair/FrameRepair.h"
#include "store/ResultStore.h"

namespace shiftloom::ofxfr {

inline constexpr const char* kPluginIdentifier = "com.shiftloom.FrameRepair";
inline constexpr const char* kPluginLabel = "ShiftloomFrameRepair";
// Single-view domain identifier used for every store key and digest. A host project with several views
// is not supported by this bundle; it reads only the one image stream it is given.
inline constexpr const char* kViewId = "ofx-single-view";
inline constexpr const char* kSourceClip = "Source";
inline constexpr const char* kOutputClip = "Output";
inline constexpr const char* kErrorMessageId = "com.shiftloom.FrameRepair.error";

// Parameter identifiers.
inline constexpr const char* kParamAnalyse = "analyse";
inline constexpr const char* kParamFrames = "frames";
inline constexpr const char* kParamEngine = "engine";
inline constexpr const char* kParamGenerate = "generate";
inline constexpr const char* kParamStatus = "status";
inline constexpr const char* kParamResultsFolder = "resultsFolder";
inline constexpr const char* kParamManifest = "manifest";

// Throws std::runtime_error with the host status when a checked host call fails.
inline void check(OfxStatus status, const char* what) {
  if (status != kOfxStatOK) {
    throw std::runtime_error(std::string(what) + " failed (host status " + std::to_string(status) + ")");
  }
}

// Locates the bundle's worker script packaged next to this binary (report assumption: the packaged
// layout is <bundle>/Contents/Resources/tools/rife_worker.py). Empty when the bundle cannot be located.
std::string workerScriptPath();

// Writes `picture` (top-first, placed at `domain`) into the Output clip for the render window at `time`.
// Pixels outside the window stay untouched. Tiled renders are supported: the Output domain may cover
// any subregion; the window must lie within both the Output bounds and the full picture.
void writeOutput(void* instance, double time, const OfxRectI& window, const fr::Image& picture,
                 const fr::Placement& domain);

// The Source clip of one action. Opened fresh by every action; each image handle lives only for the
// read that produced it. Constructing it refuses an unusable native range, frame rate or handle.
class SourceClip {
 public:
  SourceClip(const ofx::OfxCommon& common, void* effect);
  SourceClip(const SourceClip&) = delete;
  SourceClip& operator=(const SourceClip&) = delete;

  std::int64_t first() const { return first_; }
  std::size_t count() const { return count_; }
  const store::Rational& fps() const { return fps_; }
  // True when the native range and frame rate of `other` equal this clip's.
  bool sameTimeline(const SourceClip& other) const;

  // Reads the whole region of definition of one native frame. Refuses (fr::Error Input) a frame outside
  // the range, a partial read, a non-float depth, unsupported components or non-square pixels.
  // The returned Frame is top-first, straight or premultiplied as the host reports it.
  fr::Frame read(std::int64_t frameNumber) const;

  // Identity metadata for a frame read by read(): single view, full format, full bbox.
  store::FrameMeta meta(std::int64_t frameNumber, const fr::Frame& frame) const;

  // Bottom-to-top little-endian RGBA32F rows, the identity layout of ma::FrameIdentity.
  static std::vector<std::uint8_t> identityPixels(const fr::Frame& frame);

 private:
  const ofx::OfxCommon& common_;
  void* effect_;
  OfxImageClipHandle clip_ = nullptr;
  std::int64_t first_ = 0;
  std::size_t count_ = 0;
  store::Rational fps_;
};

// Input reader for the store (publication and render verification). Reads a fresh Source frame on every
// call; any key other than a Source frame of kViewId is refused.
store::InputReader makeInputReader(const SourceClip& clip);

// Adapter the Frame Repair core reads through.
class SourceAdapter final : public fr::Source {
 public:
  explicit SourceAdapter(const SourceClip& clip) : clip_(clip) {}
  std::size_t count() override;
  fr::Frame read(std::size_t ordinal) override;
  fr::Digest digest(std::size_t ordinal, const fr::Frame& frame) override;

 private:
  const SourceClip& clip_;
};

}  // namespace shiftloom::ofxfr
