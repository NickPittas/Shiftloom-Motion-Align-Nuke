// Shared generated-only reconstruction, option scoring and residual API (plan R6 sec. 4-4.4, 5.1, 6.2-6.4; T09 unit 2).
//
// Used by the CLI analysis (T09/T11), the offline/normal renderer (T12/T17) and the Nuke adapter (T13).
// Everything here is host neutral. Target *pixels* never enter the donor sampler: `renderDecision` receives the
// Target format metadata for geometry and a Target Y8 proxy plane that is used only for DIS flow regeneration.
//
// Geometry (sec. 4.2), for absolute Target host pixel (x,y), Target format O_T=(tx,ty) size (Tw,Th),
// Source format O_S=(sx,sy) size (Sw,Sh):
//   g  = (x-tx+.5, y-ty+.5);  q = (g.x*640/Tw-.5, g.y*360/Th-.5);  (fx,fy) = bilinear(field, q)  [clamped at the proxy edge]
//   g' = (g.x+fx*Tw/640, g.y+fy*360/Th);  d = (sx+g'.x*Sw/Tw-.5, sy+g'.y*Sh/Th-.5)
//   sample native Source at d: cv::remap INTER_LINEAR, BORDER_REFLECT_101 on the full Source format, +0 outside bbox.
// Partial regions evaluate the same formulas from absolute (x,y); direct output uses fx=fy=0.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

#include "engine/ContentIdentity.h"
#include "engine/MotionAlignment.h"
#include "engine/Proxy.h"

namespace shiftloom::ma {

// ---- errors / counters --------------------------------------------------------------------------

// Unsupported geometry (display aspect mismatch, non-positive extents, overflow). Thrown before any DIS call.
struct GeometryError : std::runtime_error {
  using std::runtime_error::runtime_error;
};

struct ReconstructionCounters {
  // Measured engine-owned allocation (declared buffers only; OpenCV-internal scratch C_cv is not included).
  std::uint64_t currentBytes = 0, peakBytes = 0;
  std::uint64_t disCalls = 0, fieldsInjected = 0, fieldBytes = 0;
  std::uint64_t rendersDirect = 0, rendersSingleWarp = 0, rendersDoubleWarp = 0;
  std::uint64_t rowRemaps = 0, nativeFramesLoaded = 0, nativeBytesLoaded = 0;
  std::uint64_t optionsBuilt = 0, optionsInvalid = 0, rejectedPairs = 0;
  std::uint64_t lumaPlanesBuilt = 0, qPlaneReads = 0, fPlaneReads = 0;
  // Candidate phase counters are in-process only. Peaks count live bytes in each disjoint phase.
  std::uint64_t renderAdmittedMaxBytes = 0, renderPeakBytes = 0;
  std::uint64_t fineAdmittedBytes = 0, finePeakBytes = 0;
  std::uint64_t renderSpoolBytes = 0;  // cumulative bytes written to completed option spools
};

// ---- native frames and geometry ----------------------------------------------------------------------

constexpr int kFieldChannels = 2;
constexpr std::size_t kFieldFloats = static_cast<std::size_t>(kProxyWidth) * kProxyHeight * kFieldChannels;

// Full-format native RGBA32F (16*w*h bytes), rows bottom-to-top, outside bbox = +0, all channels at full range
// (HDR, negative, A=0 with nonzero RGB preserved).
struct NativeFrameBuffer {
  FrameMeta meta;
  std::vector<float> rgba;
};

// Reads bbox ∩ format from a native frame file, zero elsewhere. Little-endian floats.
void loadNativeFrame(const std::filesystem::path& file, const FrameMeta& meta, NativeFrameBuffer& out);

// In-place form (U2): `out.rgba` is ALREADY sized to exactly w*h*4 floats (admitted by the caller). The file is opened first on one
// owned synchronous OS handle (OsFile); its type and size come from that handle (no separate path preflight), and exactly 16*w*h bytes
// are read from it, in spans of at most 8 MiB, straight into `out.rgba`. When `expectedRawSha` is given, the SHA-256 is taken over
// those raw destination bytes BEFORE canonicalisation and compared ("stored hash mismatch for native frame ..."); then everything
// outside bbox ∩ format becomes +0 and the A lane becomes +0 for RGB frames, in place. Nothing is resized, swapped or retained, and
// the loader passes no engine- or callback-owned buffer between file and destination. Whether the OS or C runtime allocates inside
// open/read/close is not asserted here (measured separately).
// Diagnostics: first use (expectedRawSha) and the path absent at open -> "cannot open file for hashing: <path>" (rc 4); an identified
// nonregular object, or an absent path without a hash -> "native frame is not a regular file: <path>" (rc 1); wrong length with a hash
// -> "stored hash mismatch for native frame" (rc 3), without a hash -> "native frame has wrong length" (rc 1); a short or failed read
// after sizing, or a failed close -> "truncated native frame" / "cannot open native frame" (rc 4).
void loadNativeFrameInPlace(const std::filesystem::path& file, const FrameMeta& meta, NativeFrameBuffer& out,
                            const Digest* expectedRawSha);

// One owned, non-inheritable synchronous OS handle (POSIX fd / Win32 HANDLE). U2 openRead/openWrite retain their ordinary
// sharing and create/truncate semantics. The render spool uses separate private-read and exclusive-create entry points.
// Exact transfers advance by each positive count in spans of at most 8 MiB. Zero progress is a short read or failed write.
// Linux EINTR is retried after observing cancellation, and close() is never retried. The OS error is saved before unwinding.
// On Windows the last-error value is cleared before GetFileType is queried, so a stale value cannot misclassify a handle.
enum class OsOpen { Ok, Absent, NotRegular, Failed };
enum class OsXfer { Ok, Short, Failed };
class OsFile {
 public:
  OsFile() = default;
  ~OsFile();
  OsFile(const OsFile&) = delete;
  OsFile& operator=(const OsFile&) = delete;
  OsOpen openRead(const std::filesystem::path& file);
  OsOpen openWrite(const std::filesystem::path& file);
  // The attempt owns the file throughout the read. Windows also denies write/delete sharing.
  OsOpen openReadPrivate(const std::filesystem::path& file);
  // Exclusive creation refuses an existing path without opening or truncating it.
  OsOpen openWriteNew(const std::filesystem::path& file);
  // Type and size of the OPEN handle (fstat / GetFileType + attributes + GetFileSizeEx). false = the query itself failed.
  bool queryRegular(bool& regular, std::uint64_t& size);
  OsXfer readExact(void* dst, std::uint64_t bytes);
  // Exact positioned range on a single-owner synchronous handle. Independent of any previous read cursor.
  OsXfer readExactAt(std::uint64_t offset, void* dst, std::uint64_t bytes);
  OsXfer writeExact(const void* src, std::uint64_t bytes);
  // One checked close; the handle is consumed whether or not it succeeds. false = close failed.
  bool close();
  int osError() const { return err_; }

 private:
  OsOpen openRead(const std::filesystem::path& file, bool privateRead);
  OsOpen openWrite(const std::filesystem::path& file, bool exclusive);
  std::intptr_t h_ = -1;
  int err_ = 0;
};

struct SamplingGeometry {
  std::int64_t tx = 0, ty = 0, tw = 0, th = 0;  // Target/output full format
  std::int64_t sx = 0, sy = 0, sw = 0, sh = 0;  // Source full format
};
// Checked exact display-aspect equality ((w*PARx)/(h*PARy) reduced equal). Throws GeometryError.
SamplingGeometry makeGeometry(const FrameMeta& target, const FrameMeta& source);

struct Region {
  std::int64_t l = 0, b = 0, r = 0, t = 0;  // absolute Target host pixels, half-open, inside the Target format
};

// ---- fields ---------------------------------------------------------------------------------------------

// Controlled injection through the same interface the renderer uses: fills `field` (kFieldFloats, interleaved
// fx,fy in 640x360 proxy pixels, Target -> donor). Null injector = actual DIS PRESET_MEDIUM.
using FieldInjector = std::function<void(std::size_t targetIndex, std::size_t sourceIndex, float* field)>;

struct FieldEvidence {
  std::uint32_t sourceIndex = 0;
  Digest digest{};          // SHA-256 of the kFieldFloats little-endian float32 values
  std::uint64_t bytes = 0;  // kFieldFloats * 4
  bool injected = false;
};

// DIS PRESET_MEDIUM calc(TargetY8, DonorY8) on contiguous 640x360 Y8 (cv::setNumThreads(1) applies).
// Rejects a non-finite result (std::runtime_error). Callers reject non-finite proxies before this call.
// Wrapper only (no product caller: renderDecision and the candidate engine use the internal single-owner cv::Mat form).
// Contract: never uses `field` as an initial flow; writes `field` only after the result is validated (360x640 CV_32FC2,
// contiguous, all finite); throws std::runtime_error on missing input, unexpected output or a non-finite flow. It holds ONE
// transient library output of 8Q in addition to the caller's `field`, so the CALLER ADMITS 16Q for this call.
void computeDisField(const std::uint8_t* targetQ8, const std::uint8_t* donorQ8, float* field);
Digest fieldDigest(const float* field);

// Sec. 4.4 route to a Q Y8 plane from a native frame: native luma f32 plane, area resample to 640x360, quantize.
// `nonFinite` reports a non-finite RGB/Yf (such a pair must be rejected before DIS).
// NOTE: T08's import builds Q by resampling RGBA first; use the same route that produced persisted proxies.
void buildQ8FromNative(const NativeFrameBuffer& frame, std::uint8_t* q8, bool& nonFinite);

// ---- sampler / renderer ----------------------------------------------------------------------------------

enum class OptionKind : std::uint8_t { Direct = 0, SingleWarp = 1, DoubleWarp = 2 };
constexpr double optionPenalty(OptionKind k) { return k == OptionKind::Direct ? 1.0 : (k == OptionKind::SingleWarp ? 1.01 : 1.02); }

// Sec. 6.2 fixed engine scratch per active render (excluding C_cv and host H).
std::uint64_t renderScratchBound(OptionKind kind, const SamplingGeometry& g);

struct RenderDecisionInput {
  OptionKind kind = OptionKind::Direct;
  float u = 0.0f;                    // DoubleWarp: out = (1-u)*donor[0] + u*donor[1]
  Region region;                     // output region; the buffer holds exactly (r-l)*(t-b) RGBAf pixels
  std::size_t targetIndex = 0;
  const FrameMeta* targetMeta = nullptr;       // geometry only
  const std::uint8_t* targetQ8 = nullptr;      // flow regeneration only (SingleWarp/DoubleWarp, DIS route)
  struct Donor {
    std::uint32_t sourceIndex = 0;
    const NativeFrameBuffer* frame = nullptr;  // native donor (retained for sampling)
    const std::uint8_t* q8 = nullptr;          // donor Y8 Q plane (DIS route)
    const float* field = nullptr;              // precomputed field (takes precedence over injector/DIS)
  } donors[2];
  const FieldInjector* injector = nullptr;
  bool wantOutputDigest = true;  // SHA-256 of the output bytes (costly for large regions)
};

struct RenderDecisionResult {
  unsigned fieldCount = 0;
  // Per-donor field identity/bytes (sec. 6.4). For a caller-supplied `field` pointer the digest is left zero
  // (the caller already owns that field's evidence); injected and DIS fields are digested here.
  FieldEvidence fields[2];
  Digest outputDigest{};  // zero unless wantOutputDigest
  // Output channel set = the donors' common set ("RGB" or "RGBA"; mixed donors are refused before any blend). For "RGB" the
  // packed A lane of the output is +0 and outputDigest = SHA-256("ma-output-rgb-noalpha-1\0" + RGB lanes, LE); for "RGBA" it is
  // SHA-256 of all four lanes as stored (unchanged). Callers persisting digests must record the channel set.
  std::string channels = "RGBA";
};

// Production entry point for direct / single-warp / double-warp output. `out` has room for the region.
// Throws GeometryError, Cancelled or std::runtime_error; on any throw `out` must be treated as invalid.
RenderDecisionResult renderDecision(const RenderDecisionInput& in, float* out, ReconstructionCounters& counters);

// Lower-level sampler (no Target pixels, no flow computation): field == nullptr = direct.
void sampleDonorRegion(const SamplingGeometry& g, const NativeFrameBuffer& donor, const float* field,
                       const Region& region, float* out, ReconstructionCounters& counters);

// ---- candidate options and residuals (sec. 5.1) -------------------------------------------------------------

// State of one temporal edge of a frame (previous->option or option->next), pass 2 (plan R6 5.1 step 5).
//   Unmeasured            pass 1 candidate, nothing measured
//   ShotBoundary          genuinely no within-shot neighbour on that side (first/last frame of a shot, or singleton)
//   Measured              frozen winner neighbour present and verified; the edge mean is finite
//   NeighbourWithoutWinner the within-shot neighbour has no provisional winner (never a shot boundary; FAIL for calibration)
//   Invalid               the measurement is non-finite (invalid output or non-finite residual)
enum class EdgeState : std::uint8_t { Unmeasured = 0, ShotBoundary, Measured, NeighbourWithoutWinner, Invalid };

// One shared reducer for every consumer (calibration, final selection, table). Two Measured edges ->
// (double(prev)+double(next))/2; one Measured edge + one ShotBoundary -> that edge unchanged; both ShotBoundary
// (genuine singleton) -> NotApplicable with no numeric value; anything else (Unmeasured, NeighbourWithoutWinner,
// Invalid, non-finite value) -> Invalid. Never divides by the number of surviving edges.
struct TemporalReduction {
  enum class Status : std::uint8_t { Invalid = 0, Valid, NotApplicable } status = Status::Invalid;
  double m = 0.0;  // meaningful only when status == Valid
};
TemporalReduction reduceTemporal(EdgeState prevState, double prev, EdgeState nextState, double next);

struct CandidateOption {
  OptionKind kind = OptionKind::Direct;
  std::uint32_t order = 0;                 // strict option order within the Target frame (ties: lowest order wins)
  unsigned donorCount = 1;
  std::uint32_t donor[2] = {0, 0};
  float u = 0.0f;
  bool safeFallback = false;               // unresolved safe donor / current-Source fallback (never a measured match)
  bool acceptedDirectRecheck = false;      // the Matched fine-checked donor taken directly (mandatory later recheck)
  bool valid = false;                      // false: non-finite output
  double ladderBase = 0.0;                 // motion-weighted feature error (F, [::2,::2])
  double ladderScore = 0.0;                // ladderBase * penalty (1.0/1.01/1.02)
  bool spatialValid = false;
  double spatial = 0.0;                    // weighted mean |r - .65*G4(r)|, [1::2,1::2], r = output - target (F)
  bool temporalNotApplicable = false;      // genuine one-frame shot (both edges ShotBoundary)
  bool temporalPrevValid = false, temporalNextValid = false;  // == (state == Measured)
  EdgeState temporalPrevState = EdgeState::Unmeasured, temporalNextState = EdgeState::Unmeasured;
  double temporalPrev = 0.0;               // previous provisional winner -> option (edge mean, float64)
  double temporalNext = 0.0;               // option -> next provisional winner (edge mean, float64)
  TemporalReduction::Status temporalMStatus = TemporalReduction::Status::Invalid;
  double temporalM = 0.0;                  // combined M_option (reduceTemporal); valid only when temporalMStatus == Valid
  unsigned fieldCount = 0;
  FieldEvidence fields[2];
  Digest lumaDigest{};                     // SHA-256 of the option's F luma plane (float32)
};

struct RejectedPair {
  std::uint32_t sourceIndex = 0;
  enum class Reason : std::uint8_t { Geometry, NonFiniteProxy, OutOfRange } reason = Reason::Geometry;
  bool warpOnly = false;  // NonFiniteProxy rejects the DIS options only (direct stays available)
};

// Persisted/in-process pass-1 completion for one Target frame. `winnerLumaDigest` is the SHA-256 of the winner F
// luma plane bytes (float32 little-endian) when hasWinner.
struct Pass1FrameEvidence {
  bool completed = false;
  bool hasWinner = false;
  Digest winnerLumaDigest{};
};

struct FrameCandidateResult {
  enum class Status : std::uint8_t { Ok = 0, Cancelled, Failed };
  Status status = Status::Failed;
  std::string message;
  std::uint32_t targetIndex = 0;
  std::int64_t targetFrame = 0;
  bool noOptions = false;
  bool oneFrameShot = false;
  int provisionalWinner = -1;  // index into `options` (min ladderScore, earliest order); -1 none
  std::vector<CandidateOption> options;
  std::vector<RejectedPair> rejected;
  ReconstructionCounters counters;  // cumulative for the engine at return
  // Pass 1 only, and only for an Ok frame (never for a cancelled or failed one): this frame's completion evidence, for the caller to
  // persist. The engine keeps no per-frame evidence of its own.
  Pass1FrameEvidence pass1;
};

struct CandidateEngineOptions {
  // Required existing directory exclusively owned by this attempt. Its path identifies the attempt/generation, and each
  // exclusively created file identifies a frame index and option order within it. The caller admits disk and
  // owns the directory. Spools depend on coherent storage and must remain immutable after the writer closes.
  // The engine cleans up the files it creates, including partial writes.
  std::filesystem::path renderSpoolDirectory;
  // Sealed pass-1 evidence of Target frame `index`, read on demand (never copied into the engine). REQUIRED for temporalFrame:
  // a missing callback fails the frame with "temporal: pass-1 evidence source missing". Returns false (or completed == false) when
  // the frame has no completed pass 1; the engine then fails the frame, never degrading to a boundary. Called for the centre
  // frame and for each within-shot neighbour, with no retained pointer or reference.
  std::function<bool(std::size_t index, Pass1FrameEvidence& out)> getPass1Evidence;
  FieldInjector injector;  // empty = DIS
  // Native donor frame (full format). Required.
  std::function<void(std::size_t sourceIndex, NativeFrameBuffer& out)> loadSourceNative;
  // Frozen provisional-winner F luma (540x960 float32, canonical Y8 codes as float) storage owned by the caller (e.g. a spool);
  // neighbor histories never accumulate in engine RAM. get returns false when frame j has no winner.
  std::function<void(std::size_t index, const float* lumaF)> putWinnerLuma;
  std::function<bool(std::size_t index, float* lumaF)> getWinnerLuma;
  std::function<bool()> cancelRequested;
  std::function<void(const char* stage, std::uint64_t done, std::uint64_t total)> progress;
};

class CandidateEngine {
public:
  // `corr` must be an Ok CorrespondenceResult (098f5e54) for exactly these two sequences.
  CandidateEngine(const ProxySequence& target, const ProxySequence& source, const CorrespondenceResult& corr,
                  CandidateEngineOptions options);
  ~CandidateEngine();
  CandidateEngine(const CandidateEngine&) = delete;
  CandidateEngine& operator=(const CandidateEngine&) = delete;

  // Pass 1 (frame i): ordered options, ladder scores, F spatial residuals, provisional winner; the winner's F luma
  // is passed to putWinnerLuma only after the whole frame succeeded.
  FrameCandidateResult provisionalFrame(std::size_t i);
  // Pass 2 (frame i): re-renders the same options deterministically and measures temporal residuals with only the
  // option replacing the center of the frozen provisional triplet; same-shot edges only; no cross-cut reads.
  // Run after pass 1 has completed for the shot's frames. Fails (never Ok) when pass 1 is incomplete for frame i or a
  // within-shot neighbour, when a required winner plane is missing/stale/corrupt (its SHA-256 must equal the pass-1
  // evidence), or when the neighbour is a non-winner (that edge becomes NeighbourWithoutWinner, never ShotBoundary).
  FrameCandidateResult temporalFrame(std::size_t i);

  const ReconstructionCounters& counters() const;

private:
  struct Impl;
  Impl* impl_;
};

// Frame loops with progress/cancellation; each frame result is delivered to `sink` and not retained. Stops at the
// first non-Ok frame and returns its status/message (earlier delivered frames stay valid).
FrameCandidateResult::Status runProvisionalPass(CandidateEngine& engine, std::size_t frames,
                                                const std::function<void(const FrameCandidateResult&)>& sink,
                                                std::string* message);
FrameCandidateResult::Status runTemporalPass(CandidateEngine& engine, std::size_t frames,
                                             const std::function<void(const FrameCandidateResult&)>& sink,
                                             std::string* message);

// ---- finalization (T12; declared here so the renderer and CLI share one interface) -----------------------------
// Persisted per-frame render decision as consumed by renderDecision (threshold-dependent selection belongs to T12).
struct FinalDecision {
  std::uint32_t targetIndex = 0;
  OptionKind kind = OptionKind::Direct;
  std::uint32_t donor[2] = {0, 0};
  float u = 0.0f;
  FieldEvidence fields[2];
  Digest outputDigest{};
};
// Not defined by T09: implemented by T12 once B3 calibration exists.
struct FinalizeSequenceInput;
struct FinalizeSequenceResult;
bool finalizeSequence(const FinalizeSequenceInput& in, FinalizeSequenceResult& out, std::string* error);

// ---- MA1 candidate / residual persistence (T09 unit 3; engine/Persistence.cpp) -----------------------------------
// Versioned ASCII, locale-independent (std::to_chars/from_chars round-trip), line oriented, space separated tokens.
// Sections: @E exact comparable projection (MA1E), @P continuous observations (MA1P), @L host-local provenance
// (MA1L; never an absolute path), then "@END <sha256 of every preceding byte>".
constexpr const char* kCandidateAlgorithmVersion = "ma-t09-candidates-2";
constexpr const char* kCandidateRecordMagic = "MA1C 2";
constexpr const char* kResidualRecordMagic = "MA1R 2";
// Metric identity bound into the config id and every record/table: corrected float(Y8) luma on both sides, ladder
// [0::2,0::2] and spatial/temporal [1::2,1::2] on the TOP-DOWN lattice, temporal M = (prev+next)/2 of two edge means
// (float64) or the sole edge at a genuine shot boundary. Older records (ma-t09-candidates-1) are refused explicitly.
constexpr const char* kMetricVersion = "ma-metric-2";

// Canonical analysis/reconstruction configuration text and its SHA-256 (the record's `config` identity).
std::string candidateConfigText();
Digest candidateConfigId();

struct RoleIdentity {
  std::string role;                       // "target" | "source"
  std::int64_t firstFrame = 0;
  Digest sequence{};                      // portable MA1E sequence digest from the manifest content report
  std::vector<std::int64_t> frameNumbers; // integer host frame identities, by index
  std::vector<Digest> frameIdentity;      // per-frame portable MA1E identity
  std::vector<Rational> time;             // per-frame exact time
};

struct CandidateFrameRecord {
  bool noOptions = false, oneFrameShot = false;
  bool pass1Complete = false;             // pass 1 finished this frame (persisted; required by residuals)
  int provisionalWinner = -1;
  std::vector<CandidateOption> options;
  std::vector<RejectedPair> rejected;
  bool hasWinnerFile = false;
  std::string winnerRel;                  // relative to the candidate directory (never absolute)
  Digest winnerSha{};
  std::uint64_t winnerBytes = 0;
};

struct CandidateRecord {
  std::string algorithm, tool, toolVersion, opencv;
  Digest configId{};
  RoleIdentity roles[2];                  // [0] target, [1] source
  CorrespondenceResult corr;              // decisions, shots, correspondence, exposures, analysis counters
  ReconstructionCounters recon;           // pass-1 candidate counters
  std::vector<CandidateFrameRecord> frames;
  std::string manifestSha, generation, token;  // MA1L
  Digest recordSha{};                     // trailer; verified on parse
};

// Streams a candidate record into `stageDir` part files; finish() assembles the final file (hash trailer last).
class CandidateRecordWriter {
public:
  explicit CandidateRecordWriter(const std::filesystem::path& stageDir);
  ~CandidateRecordWriter();
  CandidateRecordWriter(const CandidateRecordWriter&) = delete;
  CandidateRecordWriter& operator=(const CandidateRecordWriter&) = delete;
  void writeHead(const RoleIdentity (&roles)[2], const CorrespondenceResult& corr, const std::string& manifestSha,
                 const std::string& generation, const std::string& token);
  void addFrame(std::size_t index, const CandidateFrameRecord& frame);
  // Writes `outFile` (to be renamed by the caller); returns the trailer digest. Part files are removed.
  Digest finish(const ReconstructionCounters& recon, const std::filesystem::path& outFile);

private:
  struct Impl;
  Impl* impl_;
};

// Throws std::runtime_error naming the offending line on any structural or hash failure.
CandidateRecord parseCandidateRecord(const std::string& text);

// Private per-option residual record (MA1R) and the calibration CSV, written by `residuals`.
struct ResidualOptionRow {
  std::uint32_t order = 0;
  bool spatialValid = false;
  double spatial = 0.0;
  EdgeState prevState = EdgeState::Unmeasured, nextState = EdgeState::Unmeasured;
  double prev = 0.0, next = 0.0;        // float64 edge means (meaningful when the state is Measured)
  TemporalReduction::Status mStatus = TemporalReduction::Status::Invalid;
  double m = 0.0;                       // combined M_option (meaningful when mStatus == Valid)
  bool winner = false;
};
// Builds the persisted row's temporal block from a measured option (shared by every consumer).
void fillTemporalRow(const CandidateOption& measured, ResidualOptionRow& row);
class ResidualRecordWriter {
public:
  ResidualRecordWriter(const std::filesystem::path& outFile, const CandidateRecord& cand);
  ~ResidualRecordWriter();
  ResidualRecordWriter(const ResidualRecordWriter&) = delete;
  ResidualRecordWriter& operator=(const ResidualRecordWriter&) = delete;
  void addFrame(std::size_t index, const std::vector<ResidualOptionRow>& rows);
  Digest finish();  // writes the trailer; returns the record digest
private:
  struct Impl;
  Impl* impl_;
};
// CSV: leading `#` metadata lines, one header row, one row per frame with a provisional winner, trailing
// `# end,...` line. NA is the literal missing value. See the CLI handoff for the exact column contract.
// Final temporal_status of every written provisional-winner row, counted once per row.
struct TemporalStatusCounts {
  std::uint64_t both = 0, prevOnly = 0, nextOnly = 0, notApplicable = 0;
  std::uint64_t sum() const { return both + prevOnly + nextOnly + notApplicable; }
};
class ProvisionalTableWriter {
public:
  ProvisionalTableWriter(const std::filesystem::path& outFile, const CandidateRecord& cand);
  ~ProvisionalTableWriter();
  ProvisionalTableWriter(const ProvisionalTableWriter&) = delete;
  ProvisionalTableWriter& operator=(const ProvisionalTableWriter&) = delete;
  // Throws when the winner's required temporal measurement is not Valid/NotApplicable (no calibration-ready table).
  void addWinner(std::size_t index, std::int64_t targetFrame, std::uint32_t shotIndex, std::uint32_t shotLength,
                 const CandidateOption& option, const ResidualOptionRow& row, bool fallbackDonor, bool priorMatchDonor);
  // Writes the trailer; returns the SHA-256 of every byte of the table.
  Digest finish(const Digest& residualRecordSha);
  std::uint64_t rows() const;
  TemporalStatusCounts statusCounts() const;
private:
  struct Impl;
  Impl* impl_;
};

// ---- aggregate-only B3 calibration (engine/Calibration.cpp; plan R6 5.2, 8.5) -----------------------------------
// Input: exactly a schema-2 provisional-winner table with metric ma-metric-2. Output: aggregates only.
constexpr const char* kCalibrationBundleSchema = "shiftloom.motion_alignment.calibration_bundle";
constexpr const char* kCalibrationAlgorithm = "ma-b3-robust-1";

struct RobustStat {
  std::uint64_t count = 0;
  double median = 0.0, mad = 0.0, threshold = 0.0;  // threshold = median + 3*1.4826*MAD (float64, no epsilon)
};
struct CalibrationEnvironment {
  Digest sha{};                                 // SHA-256 of the exact environment.json bytes
  std::map<std::string, std::string> bindings;  // top-level string fields of environment.json (optional bindings)
};
struct CalibrationBundle {
  RobustStat spatial, temporal;                  // S over every winner row; M over temporally applicable rows only
  std::uint64_t targetFrames = 0, sourceFrames = 0, winnerRows = 0;
  TemporalStatusCounts statusCounts;
  Digest tableSha{}, tableFileSha{}, residualRecordSha{}, candidateRecordSha{}, configSha{}, targetSequenceSha{}, sourceSequenceSha{},
      environmentSha{};
};
enum class CalibrationStatus : std::uint8_t { Ok = 0, InvalidInput, Blocked };
// Validates and reduces the table text. InvalidInput/Blocked leave `message` and write no bundle; throws Cancelled only.
CalibrationStatus calibrateProvisionalTable(const std::string& tableText, const CalibrationEnvironment& env, CalibrationBundle& out,
                                            std::string& message);
// Deterministic serialization (fixed field order, no paths, no timestamps, shortest round-trip floats).
std::string calibrationBundleJson(const CalibrationBundle& bundle);

}  // namespace shiftloom::ma
