// Private header for the Motion Alignment Nuke 17.1 adapter (plan R6 sec. 8.1/T13). Shared by
// MotionAlignNuke.cpp (host frame acquisition, capture, fresh revalidation) and Plugin.cpp (the Op).
#pragma once

#include <DDImage/ChannelSet.h>
#include <DDImage/Execute.h>
#include <DDImage/Iop.h>
#include <DDImage/Op.h>
#include <DDImage/Row.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "engine/ContentIdentity.h"
#include "engine/Decision.h"
#include "engine/FastSolve.h"
#include "engine/Proxy.h"

namespace shiftloom::ma::nuke {

// Raised for every acquisition failure that is not a cancellation (cancellation throws ma::Cancelled).
struct HostAcquireError : std::runtime_error {
  using std::runtime_error::runtime_error;
};

// Per-frame time context owned by the caller (host Root/knob state); copied verbatim into FrameMeta.
struct FrameTiming {
  std::int64_t rangeFirst = 0;  // inclusive
  std::int64_t rangeLast = 0;   // inclusive
  Rational time;                // seconds
  Rational timeOrigin;          // seconds
  Rational fps;                 // frames/second
};

// Optional analysis output of one acquisition: the same native traversal that feeds MA1E identity also builds the private
// 640x360 top-down Y8 "Q" plane (never fed back to the renderer). `frameBuffer` is caller-owned scratch reused across frames.
struct QCapture {
  std::uint8_t* q8 = nullptr;                    // kProxyWidth*kProxyHeight bytes
  AnalysisColor color = AnalysisColor::LinearRec709;
  std::vector<float>* frameBuffer = nullptr;     // w*h*4 floats while a frame is being converted
};

struct HostFrameRequest {
  bool isTarget = true;    // role: Target (reference only) or generated Source
  int opInput = 0;         // flattened op input index: Target 0, Source donor A 1, donor B 2
  std::int64_t frame = 0;  // integral host frame
  int view = 1;            // host view index
  FrameTiming timing;
  std::function<void(const FrameMeta&)> admit;  // validated metadata, before scratch or picture allocation
  QCapture q;              // optional; q8 == nullptr disables
};

// MA1L pieces readable from the returned op (host pointers are never stored).
struct HostLocalIdentity {
  bool haveHash = false;
  std::uint64_t hash = 0;
  int opInput = 0;
  std::int64_t frame = 0;
  int view = 0;
  std::string viewName;
};

struct AcquiredFrame {
  FrameMeta meta;
  Digest digest{};  // portable MA1E frame identity
  HostLocalIdentity local;
};

// Consumer of canonical native rows: one call per bbox ∩ format row, rows bottom-to-top, `count` interleaved
// little-endian RGBA32F pixels from host column x (A lane +0 when alpha is absent). Valid only during the call.
using NativeRowSink = std::function<void(std::int64_t y, std::int64_t x, const std::uint8_t* rgbaLE, std::size_t count)>;

struct HostRange {
  std::int64_t first = 0;
  std::int64_t last = -1;  // inclusive; last < first = empty
  std::int64_t count() const { return last >= first ? last - first + 1 : 0; }
};

// Low-overhead phase counters (steady_clock, accumulated per row/frame, never per pixel). Index 0 = Target, 1 = Source.
struct HostRoleTimes {
  double generate = 0;   // Execute::generateOp
  double validate = 0;   // Op::validate on the returned op
  double request = 0;    // Iop::request + Interest construction
  double rowPull = 0;    // Row::get
  double pack = 0;       // lane copy into the native row (and sink)
  double identity = 0;   // FrameIdentity::addPixels/finish
  double qBuild = 0;     // buildAnalysisQ8
  std::uint64_t accelFrames = 0, scalarFrames = 0, mixedFrames = 0;  // identity backend observed per frame (no extra hashing)
  std::uint64_t frames = 0, bytes = 0;  // frames acquired; native RGBA32F bytes of those frames
};
struct HostTimers {
  HostRoleTimes role[2];
};

class HostFrameAcquirer {
public:
  // `owner` is the analysis op itself (never an upstream op); it must outlive this object. `cancelled` (optional)
  // is polled on every row in addition to owner->aborted() and the engine cancel flag.
  enum class Layout { MotionAlign, RepairSource, Follow };
  explicit HostFrameAcquirer(DD::Image::Op* owner, std::function<bool()> cancelled = {}, Layout layout = Layout::MotionAlign);
  HostFrameAcquirer(const HostFrameAcquirer&) = delete;
  HostFrameAcquirer& operator=(const HostFrameAcquirer&) = delete;

  // Exact (opInput, frame, view): streams canonical native rows into MA1E identity (and `sink`) and returns the
  // identity plus local MA1L pieces. Throws ma::Cancelled on abort, HostAcquireError on failure; nothing retained.
  AcquiredFrame acquire(const HostFrameRequest& req, const NativeRowSink& sink = NativeRowSink());

  // first/last frame reported by the Iop returned by generateOp for (opInput, frame, view); no pixel reads.
  HostRange rangeOf(int opInput, std::int64_t frame, int view);

  // Graph-only probe (no pixel reads) for the publication recheck: hash/haveHash, range and format extent of the Iop that
  // generateOp returns for (opInput, frame, view).
  struct Probe {
    bool haveHash = false;
    std::uint64_t hash = 0;
    HostRange range;
    Rational par;
    std::int64_t width = 0, height = 0;
  };
  Probe probe(int opInput, std::int64_t frame, int view);

  // Publication rereads stream through the same row reader as capture.
  // A representative Op is allowed only with matching graph and pixel identities.
  bool verifyFrame(const HostFrameRequest& req, const FrameMeta& captured,
                   const HostLocalIdentity& local, const Digest& digest);

  // ---- Match mask: optional third NODE input (graph input 2; split to zero op inputs, so op inputs stay Target 0 / donors 1,2) ----
  // The mask is reached ONLY through Execute::generateOpGraphForInput(owner, 2, ctx), never through flat generateOp(2) (flat 2 is donor B).
  static constexpr int kMaskNodeInput = 2;
  // True when node input 2 is connected (graph lookup only; no evaluation, no pixel read).
  bool maskConnected() const;
  struct MaskFrame {
    Digest alphaDigest{};
    bool haveHash = false;
    std::uint64_t hash = 0;
    bool hasAlpha = false;
    std::int64_t width = 0, height = 0;  // the mask Iop's own full format extent
  };
  // Graph-only probe (no pixel reads) of the mask at the requested native Target frame/view: validity, meaningful hash, alpha presence,
  // format. The returned op's own frame is NOT compared (Roto / TimeOffset are evaluated by the host graph); the view must match.
  MaskFrame probeMask(std::int64_t frame, int view);
  // Reads Chan_Alpha only (bbox ∩ format, zeros elsewhere, float coverage clamped to [0,1]) of the mask at the requested native Target
  // frame/view into `rasterScratch` (caller-owned, reused), area-resamples to the 640x360 top-down uint8 `plane` (kProxyWidth*kProxyHeight
  // bytes, written fully: all zeros when the mask carries no alpha). The mask format may differ from the Target's if the display aspect
  // (format x pixel aspect) is equal (makeGeometry rule; otherwise HostAcquireError). Throws ma::Cancelled / HostAcquireError.
  // A null plane requests digest verification only, with one row of scratch and no resampling.
  MaskFrame acquireMask(const FrameMeta& targetMeta, std::int64_t frame, int view, std::vector<float>& rasterScratch, std::uint64_t maxFloats, std::uint8_t* plane, bool fullMask = false);

  using Inspector = std::function<void(DD::Image::Iop&, int, std::int64_t, int)>;
  void inspectWith(Inspector fn) { inspect_ = std::move(fn); }
  void setTimers(HostTimers* t) { timers_ = t; }

private:
  AcquiredFrame read(const HostFrameRequest& req, const NativeRowSink& sink,
                     const FrameMeta* expected, bool& representative);
  DD::Image::Op* generate(int input, std::int64_t frame, int view);
  Inspector inspect_;
  const Layout layout_;
  DD::Image::Op* owner_;
  std::function<bool()> cancelled_;
  HostTimers* timers_ = nullptr;
  DD::Image::Execute exec_;
};

// Fills a canonical full-format buffer (bottom-to-top rows, +0 outside bbox, `buf.rgba` pre-sized, `buf.meta`
// holding the format) from acquire()'s row sink.
NativeRowSink makeBufferSink(NativeFrameBuffer& buf);

// Ordered per-role capture feeding the shared sequence digest.
struct HostRoleCapture {
  std::string role;  // "target" | "source"
  std::vector<std::int64_t> frames;
  std::vector<Digest> frameIdentity;
  std::vector<Rational> time;
  std::vector<HostLocalIdentity> local;
  std::vector<std::string> metaText;  // canonical meta rendering for exact comparison

  void add(const AcquiredFrame& f);
  Digest sequence() const { return sequenceDigest(role, frameIdentity); }
};

// ---- analysis colour binding (root colour management) ---------------------------------------------------------------------

struct AnalysisColorBinding {
  AnalysisColor color = AnalysisColor::LinearRec709;
  std::string identity;  // bound into both roles' analysisIdentity and the saved record
};
// Supported: root colorManagement "Nuke" with workingSpaceLUT "linear" (Nuke-linear, Rec.709 primaries) -> LinearRec709.
// Anything else (OCIO management, other working spaces, unreadable knobs) returns false with `why`; nothing is guessed.
bool readRootColorBinding(const DD::Image::Op* owner, AnalysisColorBinding& out, std::string& why);

// Directory of this loaded module (dladdr) for the explicit private-OpenCV binding; empty when unavailable.
std::string loadedModuleDirectory();
// initializeFastPolicy() with the loaded module's directory as the expected private library directory. Thread-safe.
bool ensureFastPolicy(std::string& why);

// ---- saved automatic record -------------------------------------------------------------------------------------------

struct ViewRecord {
  int view = 1;
  std::string viewName;
  std::int64_t targetFirst = 0, targetLast = -1, sourceFirst = 0, sourceLast = -1;
  std::int64_t targetFormat[2] = {0, 0}, sourceFormat[2] = {0, 0};  // width, height
  // Graph hashes captured by Analyze, one per frame (index = frame - first), for the connected Target and Source at this view.
  // Compared with the live input hashes on every use; records saved without them are refused (run Analyze again).
  std::vector<std::uint64_t> targetHash, sourceHash;
  // v3 only (empty in v2): MA1E pixel identity of every captured frame (same index as the hashes). Lets a render accept a changed
  // graph hash only when the live pixels/geometry reproduce the saved identity.
  std::vector<Digest> targetDigest, sourceDigest;
  // recipes + policy + shots (parsed/serialized with serializeFastRecipe). `result.timing` is carried by v4 and later records (one entry per
  // Target ordinal; `held` is rebuilt from the recipes on load); it is empty for v2/v3 records and when the timing stage did not run.
  FastSolveResult result;
  // v5 stores sparse manual pairs separately. The original timing and repair
  // decisions remain intact, including holds immediately after a pin.
  std::map<std::int64_t, FastRecipe> pins;
  std::string followRecord;
  bool sampled = false, ffmpeg = false, performance = false;
  struct SampleFile { std::string path, digest; };
  std::map<std::int64_t, SampleFile> samples;
  bool sourceFraming = false;  // Legacy records render into the Target format.
#ifdef SHIFTLOOM_NUKE_FOLLOW
  struct MovieIdentity {
    std::string pathHash;
    std::uint64_t bytes = 0;
    std::int64_t modified = 0;
    Rational rate{};
  } movies[2];
#endif
  std::size_t unresolved = 0, heldCount = 0;
  bool pin(std::int64_t target, std::int64_t source);
};

struct RecordState {
  std::string id;  // hex SHA-256 of the saved text (keys frame caches)
  AnalysisColor color = AnalysisColor::LinearRec709;
  std::string colorIdentity;
  Rational fps{0, 1};  // v3: frame rate the identities were captured with (v2: unset); canonicalizes the live identity
  std::map<int, ViewRecord> views;
  mutable std::atomic<bool> fallbackLogged{false};  // one stderr line per loaded record when the pixel-identity fallback first succeeds
};

// Human status of a loaded record, per view: counts, and (when the record carries timing data) reliable/direct versus approximate,
// filled (no evidence), held and unguided native Target-frame ranges. Pure function of the record; safe to call on any thread.
std::string describeRecord(const RecordState& st);

// Saved text <-> state. The text is base64 of a deterministic record (no raw newlines in the knob value).
std::string encodeRecord(AnalysisColor color, const std::string& colorIdentity, const Rational& fps, const std::vector<ViewRecord>& views);
// Parses, then checks fastPolicyMatches(saved policy) for every view (needs ensureFastPolicy). nullptr + `why` on any failure.
// Parsed states are cached by text identity so Op copies share one immutable state.
std::shared_ptr<const RecordState> loadRecord(const std::string& text, std::string& why);

// ---- native render ---------------------------------------------------------------------------------------------------

struct RenderJob {
  const RecordState* record = nullptr;
  const ViewRecord* view = nullptr;
  const FastRecipe* recipe = nullptr;
  std::int64_t outFrame = 0;
  int outView = 1;
  std::string nodeKey;  // identity of the node that renders (part of the frame-cache key)
  DD::Image::Iop* target = nullptr;      // op input 0 (flow regeneration only)
  DD::Image::Iop* donor[2] = {nullptr, nullptr};  // op inputs 1/2 at the recipe's donor frames
};
// Output channels follow the Source: the donors' R,G,B(,A). Refuses mixed donor channel sets.
// Renders host row y over [x, r) into `out` for the requested channels. Frame-local donors and verified fields are shared
// across rows/regions (keyed by record, frame, view) and loaded once.
void renderNativeRow(const RenderJob& job, int y, int x, int r, DD::Image::ChannelMask channels, DD::Image::Row& out,
                     const std::function<bool()>& cancelled);
// Request footprint for _request: validates every used input at its actual context, then requests the full donor/target areas the
// renderer will read. Throws HostAcquireError when a required input is missing or in error (no substitute pixels).
void requestRenderInputs(const RenderJob& job, int count);
bool canReadDirectRows(const RenderJob& job);
// Compares the recipe's captured graph hashes with the live inputs (Target, donor A, donor B when used). Throws
// HostAcquireError for a missing input/hash/binding or a changed hash of a record without pixel digests (v2). For a v3 record a
// changed hash whose saved digest exists is not an error: its bit is returned (1 Target, 2 donor A, 4 donor B) and the render
// must prove the live pixels equal the saved digest before using the recipe. No pixel reads here.
unsigned verifyLiveBindings(const RenderJob& job);
// Drop cached references only. In-flight renders keep their shared data.
std::size_t releaseRenderCaches();

// Exact fps rational from the host root rate (no rounding; throws HostAcquireError when not exactly representable).
Rational hostFpsRational(double fps);

// time = frame / fps (exact); time origin is 0 (assumption U-D, see MotionAlignNuke.cpp).
FrameTiming makeTiming(const HostRange& range, std::int64_t frame, const Rational& fps);

// Captures every frame of `range` once (opInput, view) into `out`; `step(done,total)` is called after each frame.
void captureRole(HostFrameAcquirer& acq, bool isTarget, int opInput, const HostRange& range, int view, const Rational& fps,
                 HostRoleCapture& out, const std::function<void(std::int64_t done, std::int64_t total)>& step);

// Exact comparison of two captures of the same role: sequence digest, per-frame digest, meta and MA1L hash.
bool sameCapture(const HostRoleCapture& a, const HostRoleCapture& b, std::string* why);

struct PixelReservation {
  std::uint64_t bytes = 0;
  PixelReservation() = default;
  PixelReservation(const PixelReservation&) = delete;
  ~PixelReservation();
  void reserve(std::uint64_t n);
};
FrameMeta repairInput(DD::Image::Iop&, std::int64_t, Rational, int, int,
                      std::vector<float>&, const std::function<bool()>&, bool verifySavedPixels = false);
}  // namespace shiftloom::ma::nuke
