// Frame Repair core public API (R3.1 F-1..F-3), host-agnostic.
//
// Analyse reports every exact repeated frame. Generate repairs exactly the
// requested frames of one frozen request set; it never adds a frame the host
// did not request. Render never calls an engine: it uses restoreAlpha() on a
// saved picture.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "framerepair/Frame.h"
#include "framerepair/Memory.h"
#include "framerepair/Rife.h"

namespace shiftloom::fr {

// ---------------------------------------------------------------- analyse

enum class Engine : std::uint8_t { Ffmpeg, RifeCpu, RifeCuda, GimmCuda, BimCuda };
struct AnalyseOptions {
  Engine engine = Engine::Ffmpeg;
  std::uint32_t analysisWidth = 480;  // 0 keeps the stored size
};

struct DetectedRun {
  std::size_t anchor, start, end, next, retained;
  float confidence;
  std::uint8_t review;
  bool fits, admitted;
};

struct Analysis {
  std::vector<DetectedRun> runs;
  std::vector<std::size_t> automatic;
  std::size_t count = 0;
  std::vector<std::size_t> cuts;        // ordinals that start a new shot
  std::vector<std::size_t> duplicates;  // later ordinal of every exact adjacent pair
};

// Throws Error (empty range, geometry/placement change, read failure, cancel).
Analysis analyse(Source& source, Job& job, const AnalyseOptions& options = {});
Analysis analyse(Source& source, Job& job, const AnalyseOptions& options, RepairMemory& memory);

// ---------------------------------------------------------------- requests

// Inclusive range of host displayed frame numbers.
struct FrameSpan {
  std::int64_t first = 0;
  std::int64_t last = 0;
};

struct Requests {
  std::vector<std::size_t> ordinals;  // sorted, unique, inside the usable range
  std::vector<FrameSpan> outOfRange;  // displayed numbers outside it: not repairable
  std::string normalised;             // "1-3,7": the Frames edit identity (S-2)
};

// `firstNumber` is the displayed number of ordinal 0. AE passes every applied
// Source-layer marker start already mapped to its source frame (firstNumber 0).
Requests normaliseRequests(const std::vector<std::int64_t>& frameNumbers, std::int64_t firstNumber,
                           std::size_t count);
// Nuke Frames list: integers and a-b ranges separated by commas or whitespace.
// Throws Error(Input) "Frames list: cannot read '<token>'".
Requests parseFrames(std::string_view text, std::int64_t firstNumber, std::size_t count,
                     std::size_t expansionLimit = static_cast<std::size_t>(-1));

// ---------------------------------------------------------------- generate


const char* engineLabel(Engine engine);  // "FFmpeg", "RIFE CPU", "RIFE CUDA", "GIMM-VFI", "BiM-VFI"

// One result to stage. `image` is the engine's straight linear RGB with alpha
// 1; the requested frame's own alpha is restored at render (restoreAlpha).
struct SolvedFrame {
  std::size_t ordinal = 0;
  std::size_t donorA = 0;  // actual anchors chosen by the shared solver
  std::size_t donorB = 0;
  Engine engine = Engine::Ffmpeg;
  float blend = 1.0f;
  float phase = 0.0f;  // clamped (ordinal - donorA) / (donorB - donorA)
  Image image;
  Placement placement;  // the requested frame's placement
  Digest targetDigest{};
  Digest donorADigest{};
  Digest donorBDigest{};
};

// T12's staging side. stage() throws to refuse (ends the job). discard() is
// called once when generate() fails or is cancelled, and when nothing was
// generated: drop everything staged by this job.
class Sink {
public:
  virtual ~Sink() = default;
  virtual void stage(const SolvedFrame& frame, Job& job) = 0;
  virtual void discard() noexcept = 0;
};

struct GenerateOptions {
  Engine engine = Engine::Ffmpeg;
  std::int64_t firstNumber = 0;  // displayed number of ordinal 0, for messages
  std::uint32_t analysisWidth = 480;
  bool protectCuts = true;
  RifeConfig rife;  // used by the RIFE engines only
};

// A requested group that stays passthrough.
struct NotRepairable {
  std::size_t first = 0;  // inclusive ordinals
  std::size_t last = 0;
  std::string reason;
};

struct Summary {
  Engine engine = Engine::Ffmpeg;
  std::vector<std::size_t> repaired;      // staged ordinals
  std::vector<NotRepairable> blocked;     // requested, passthrough
  std::vector<FrameSpan> outOfRange;      // requested, outside the range
  std::vector<std::size_t> cuts;          // the cuts this Generate measured
  // False: publish nothing, keep the previous result and pending-edit line.
  bool publish = false;
  // "12 frames repaired (FFmpeg)", "... Not repairable: 1, 240" or "Nothing generated".
  std::string status;
};

// Repairs `requests` (one frozen copy). Throws Error on failure or cancel after
// calling sink.discard(); nothing is retried and no other engine is tried.
Summary generate(Source& source, const Requests& requests, const GenerateOptions& options, Sink& sink, Job& job, RepairMemory& memory);

// ---------------------------------------------------------------- composite

// The render picture of a repaired frame: `original` RGB moved toward the saved
// solved picture by `blend`, original alpha bit-for-bit, original alpha state.
// A solved picture of another size is resampled onto the original's grid.
Image restoreAlpha(const Frame& original, const Image& solved, float blend);

}  // namespace shiftloom::fr
