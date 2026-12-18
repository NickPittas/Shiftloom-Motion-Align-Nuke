// Shared fast CPU solver (fast-host-r3 T2): the original practical frame-matching and flagged-only repair method as a
// host-neutral library. Input: both roles' 640x360 top-down Y8 "Q" planes in memory plus per-frame metadata. Output: one
// deterministic native render recipe per Target ordinal (direct / single warp / blend of two warps), the original match
// and repair provenance, and one 32-byte field digest per selected warp. No native pixels, no disk, no host (NDK) types.
//
// Source = generated donor frames, Target = original reference (Target controls output timing and geometry).
// Reference semantics: match_frames.py (descriptors, matching, anchors, sweeps, display) and repair.py / phase.py
// (shots, exposure fit, flagged-only DIS repair). Thresholds are the original ones and appear as named constants in
// FastSolve.cpp.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "engine/ContentIdentity.h"
#include "engine/MotionAlignment.h"
#include "engine/Proxy.h"

namespace shiftloom::ma {

// ---- computation policy (one private OpenCV instance, fixed lane count) -----------------------------------------

constexpr int kFastLanes = 3;

struct FastPolicyIdentity {
  std::string version;          // fixed policy version string
  std::string opencvVersion;    // run-time cv::getVersionString()
  std::string buildFingerprint; // hex SHA-256 of cv::getBuildInformation() (private build identity)
  std::string parallelFramework;  // e.g. "pthreads" (parsed from the build information)
  int lanes = 0;                // cv::getNumThreads() after initialization
  std::string disPreset;        // "MEDIUM"
  bool disSpatialPropagation = true;
  // Provenance only (install paths are not part of compatibility).
  std::string binding;          // "verified-private-shared" | "static" (Windows recipe)
  std::string bindingSource;    // "expected" (caller named the directory) | "derived" (taken from the bound library)
  std::string libraryDir;
  std::string coreLib, imgprocLib, videoLib;  // resolved real paths (Linux)
};

struct FastPolicyRequest {
  // Linux: directory of the private shared libopencv_{core,imgproc,video} the caller has established for this package.
  // Empty = derive it from the libraries this binary is actually bound to (recorded as "derived"). The check refuses
  // (and changes no OpenCV setting) unless core, imgproc and video are loaded from one directory, no other libopencv_*
  // object is mapped in the process, and the engine's own bound references resolve to those libraries.
  std::string expectedLibraryDir;
};

// Verifies the binding, then sets the lane count exactly once (std::call_once) and records the identity. Returns false
// with `error` filled when the binding cannot be positively established or the library does not report the required
// backend/lanes; in that case nothing in OpenCV was changed. Safe to call repeatedly; a second call with a different
// request returns the first outcome. Must run outside any parallel region.
bool initializeFastPolicy(const FastPolicyRequest& request, FastPolicyIdentity& identity, std::string& error);
bool fastPolicyInitialized();
const FastPolicyIdentity& fastPolicyIdentity();  // valid only after a successful initializeFastPolicy
// Compares a saved identity (reopen) with the current one: version, OpenCV version, build fingerprint, backend, lanes
// and DIS settings. `why` names the first difference.
bool fastPolicyMatches(const FastPolicyIdentity& saved, std::string& why);

// At most one top-level package compute region at a time (solve, selected-field regeneration, ...). Waits while polling
// `cancelled`; acquired() is false when cancelled before the slot was granted. Hold none while waiting on upstream rows.
class FastComputeRegion {
 public:
  explicit FastComputeRegion(const std::function<bool()>& cancelled);
  ~FastComputeRegion();
  FastComputeRegion(const FastComputeRegion&) = delete;
  FastComputeRegion& operator=(const FastComputeRegion&) = delete;
  bool acquired() const { return held_; }

 private:
  bool held_ = false;
};

// ---- input / output ----------------------------------------------------------------------------------------------

struct FastRoleInput {
  std::vector<FrameMeta> frames;       // one per frame, in ordinal order (native range/view/format carried, never normalized)
  const std::uint8_t* q = nullptr;     // frames.size() contiguous 640*360 top-down Y8 planes (caller-owned, not retained)
  std::string analysisIdentity;        // free-form conversion identity bound into the decision (color config, transform...)
};

struct FastSolveOptions {
  // Admission bound on the largest concurrent engine allocation (caller-owned Q planes excluded). Checked before any
  // engine allocation; default imposes no cap (arithmetic is still overflow-checked and bad_alloc is a clean failure).
  std::uint64_t maxResidentBytes = ~std::uint64_t(0);
  // true (default; AE, CLI): infer shot boundaries from content changes (descriptor threshold + shot threshold). false: no inferred
  // cuts; each role is one shot spanning all its frames (descriptor neighbourhoods and repair spans alike). Frame counts stay independent.
  bool detectCuts = true;
  std::function<bool()> cancelRequested;  // polled per tile / frame; also honors cancelFlag()
  // Cumulative work units over the whole solve: `done` is monotonic and `total` is fixed (== fastSolveWorkUnits(nTarget, nSource)).
  // `stage` is a static literal naming the running phase: "waiting" (compute slot), "shots", "descriptors", "correlation",
  // "matching", "exposure", "repair". May be invoked from solver lanes, serialized (never concurrently) and throttled; the callback
  // must only touch its own state (no host or UI calls).
  std::function<void(const char* stage, std::uint64_t done, std::uint64_t total)> progress;

  // ---- Best-effort timing with an optional Target-time guide (Nuke "Match mask", host v4). Opt-in; AE and CLI never set these. ----
  // false (default): the solve is exactly the legacy solve (same rows, tolerances, refusals, work totals).
  // true: the timing stage is ACTIVE for this solve iff (detectCuts == false) OR (targetMask != nullptr and at least one Target frame's
  // plane is guided, see fastTimingGuided). Active: after the normal match/exposure phases every Target ordinal gets a timing outcome
  // (FastSolveResult::timing) and its recipe is built from it: accepted/reciprocal-timed frames are clean Direct copies of their donor
  // (no DIS, no warp); only approximate / unsupported frames use the existing direct/warp/blend repair, scored with the existing penalties.
  // "No verified anchors" from the legacy matcher is not a refusal while active. Inactive (detectCuts on, no guided frame): legacy path,
  // bit-identical, timing stays empty. Shot pairing is unchanged (unequal shot counts still Refuse); nothing ever crosses a paired shot.
  bool bestEffortTiming = false;
  // Borrowed, caller-owned, NOT retained, only read when bestEffortTiming. nullptr = no guide. Otherwise exactly nTarget contiguous
  // planes of kFastTimingMaskBytes (= 640*360 = 230,400) bytes each, one per NATIVE Target ordinal (plane i belongs to Target ordinal i,
  // the same ordinals as FastRoleInput::frames), TOP-DOWN (row 0 = top, the same orientation as FastRoleInput::q), 8-bit alpha
  // (0 = no guide, 255 = full guide, i.e. clamped Target alpha x 255) at the SAME 640x360 geometry as the Q planes (area-reduced by the
  // caller). A plane in which every byte is equal (empty, black, constant, missing alpha) is UNGUIDED for that frame (weight 1, no
  // guide); any plane with two different byte values is GUIDED. The mask steers timing only: it never touches output RGB, alpha or a
  // warp field. Must stay valid for the whole fastSolve call.
  const std::uint8_t* targetMask = nullptr;
  // false (default): nothing changes. true: only with bestEffortTiming; the timing stage is ACTIVE regardless of detectCuts / guide, and EVERY
  // Target frame becomes a clean Direct copy of one whole Source frame: no DIS, no warp, no blend, even with detectCuts on. Frames without a
  // supported donor take a discrete donor from their plan (Approximate: gradient winner; Interpolated: nearest integer phase, the upper donor
  // only when its weight exceeds 0.5; OpenEnd: 1:1 play-on clamped to the paired Source shot; Unsupported: 1:1 from the shot's first frame).
  // The donor never moves behind the preceding frame's donor and never leaves the paired Source shot.
  bool wholeSourceFrames = false;
};

// 640*360: bytes of one targetMask plane.
constexpr std::size_t kFastTimingMaskBytes = static_cast<std::size_t>(kProxyWidth) * kProxyHeight;

// True when any of the nTarget planes of `targetMask` is guided (not every byte equal). nullptr / nTarget == 0 -> false. Read-only,
// allocation-free, no cancellation (one pass of at most nTarget*230,400 bytes; stops at the first guided plane).
bool fastTimingGuided(const std::uint8_t* targetMask, std::size_t nTarget);
// True when fastSolve would run the timing stage for these options: bestEffortTiming && (!detectCuts || wholeSourceFrames || fastTimingGuided(targetMask, nTarget)).
bool fastTimingStageActive(const FastSolveOptions& options, std::size_t nTarget);

// Exact number of progress units fastSolve reports for roles of nTarget / nSource frames (frames, correlation and appearance tiles,
// matching rows, recipe frames). Same arithmetic fastSolve uses; callers must not duplicate the tile size.
// timingStage (default false = AE/CLI/legacy totals unchanged): pass fastTimingStageActive(options, nTarget); the active timing stage adds
// exactly nTarget units (reported under stage "timing", before "repair").
std::uint64_t fastSolveWorkUnits(std::size_t nTarget, std::size_t nSource, bool timingStage = false);

enum class FastMethod : std::uint8_t { Direct = 0, SingleWarp = 1, DoubleWarp = 2 };
enum class FastMatchKind : std::uint8_t { None = 0, Reciprocal = 1, Bidirectional = 2 };

// One native render recipe (per Target ordinal). Rendering: Direct copies donor[0]; SingleWarp warps donor[0] with the
// field whose digest is fieldDigest[0]; DoubleWarp blends the two independently warped donors with weight `blendWeight`
// on donor[0] and 1-blendWeight on donor[1] (renderDecision u = 1 - blendWeight). Fields are DIS PRESET_MEDIUM
// calc(targetQ, donorQ) on the top-down Q planes (kFieldFloats floats, interleaved fx,fy in Q pixels).
struct FastRecipe {
  std::uint32_t targetIndex = 0;
  std::int64_t targetFrame = 0;
  FastMethod method = FastMethod::Direct;
  std::uint32_t donorIndex[2] = {0, 0};
  std::int64_t donorFrame[2] = {0, 0};
  double blendWeight = 1.0;   // original `alpha` = 1-u, weight of donor[0]
  Digest fieldDigest[2]{};    // zero for direct; second zero unless DoubleWarp
  // Provenance.
  bool flagged = false;
  FastMatchKind matchKind = FastMatchKind::None;
  std::uint32_t matchIndex = 0;      // accepted match (valid when matchKind != None)
  std::uint32_t displayDonor = 0;    // original display donor (match, else nearest accepted target's donor, earlier on ties)
  float matchScore = 0.0f;           // combined score of (target, matchIndex) when matched
  float matchMargin = 0.0f;          // row max - second largest (original margin)
  std::uint32_t targetShot = 0, sourceShot = 0;
  double selectedScore = 0.0;        // proxy score of the selected option (flagged only), already penalized
  std::uint32_t candidateCount = 0;  // candidates scored (flagged only)
};

struct FastCounters {
  std::uint64_t targetFrames = 0, sourceFrames = 0;
  std::uint64_t descriptorBuilds = 0;      // one per frame
  std::uint64_t descriptorRowsPerFrame = 6;
  std::uint64_t pairs = 0;                 // N_t * N_s
  std::uint64_t tiles = 0;                 // 32x32 score tiles
  std::uint64_t appearanceTiles = 0;
  std::uint64_t seeds = 0, anchors = 0, bidirectional = 0;
  std::uint64_t targetCuts17 = 0, sourceCuts17 = 0, targetCuts20 = 0, sourceCuts20 = 0;
  std::uint64_t flagged = 0, flaggedUnresolved = 0, flaggedCrossShot = 0;
  std::uint64_t exposureFits = 0;          // one per Source frame
  std::uint64_t disEvaluations = 0;        // DIS calc() calls (all flagged candidates)
  std::uint64_t optionsScored = 0;
  std::uint64_t methodDirect = 0, methodSingleWarp = 0, methodDoubleWarp = 0;
  std::uint64_t admittedPeakBytes = 0;     // largest concurrent engine allocation admitted before allocation
  // Timing stage (all zero when the stage did not run). Frame counts partition nTarget by FastTimingTier; timingGuided counts guided frames.
  std::uint64_t timingGuided = 0;
  std::uint64_t timingAccepted = 0, timingTimed = 0, timingApproximate = 0, timingInterpolated = 0, timingOpenEnd = 0, timingUnsupported = 0;
  std::uint64_t timingShots = 0;           // paired shots scored
  std::uint64_t timingTileSteps = 0;       // 20x20 tile steps executed (576 per paired shot)
};

struct FastTimes {  // seconds, monotonic (steady clock)
  double descriptors = 0, correlation = 0, matching = 0;             // t0 -> t1 parts
  double exposure = 0, repair = 0;                                    // t1 -> t2 parts
  double t0ToT1 = 0;  // descriptor construction start -> match, chain, sweeps, repair flags complete
  double t0ToT2 = 0;  // descriptor construction start -> phase fitting, flagged repair, recipes and field digests complete
  double timing = 0;  // timing stage only (0 when not run); included in t0ToT2, outside repair
};

// ---- timing outcome (transient, NOT part of the recipe text; see FastSolveResult::timing) ----------------------------------------
//
// One per Target ordinal when the timing stage ran. Tier meaning (host letter mapping is the host's choice):
//   Accepted     reliable: the legacy matcher's accepted (reciprocal/bidirectional) match, used as a hard anchor in an UNGUIDED shot.
//   Timed        reliable: both cues (gradient and luma, 20x20 tiles at 640x360, mask-weighted) chose the same positive-score Source frame
//                and each reverse-ranks it to this Target frame; on the longest nondecreasing chain. Clean Direct, no DIS.
//   Approximate  both cues' forward winners within one ordinal and both reverse winners within one Target ordinal of this frame (and not
//                Timed); on the chain. Ordering donor = gradient winner; flagged, repaired from {gradient winner, luma winner}.
//   Interpolated no usable evidence (or off the chain) BETWEEN two supported frames: donor position linearly interpolated, repaired from
//                floor/ceil donors (blend when they differ). Flagged.
//   OpenEnd      no usable evidence before the first / after the last supported frame of the shot: candidates "hold the neighbouring
//                supported donor" and "play on 1:1 from it, clamped to the paired Source shot"; the better-scoring one is used. Flagged.
//   Unsupported  the whole paired shot has no supported frame: 1:1 from the paired Source shot's first frame (clamped), flagged.
enum class FastTimingTier : std::uint8_t { NotRun = 0, Accepted = 1, Timed = 2, Approximate = 3, Interpolated = 4, OpenEnd = 5, Unsupported = 6 };

struct FastTiming {
  double fractionalPhase = -1.0;  // Unrounded interpolation between adjacent donors, when safe.
  FastTimingTier tier = FastTimingTier::NotRun;
  bool guided = false;  // this Target frame's mask plane was guided (a guide actually steered its timing search)
  // Derived convenience: tier is not Accepted/Timed, the frame is not the first of its paired Target shot, and its effective Source phase
  // equals the preceding Target ordinal's. Phase = donorIndex[0] for direct/single warp; for a blend donorIndex[0] + (donorIndex[1] -
  // donorIndex[0]) * (1 - blendWeight) on the persisted double (a blend whose weighted phase advances is NOT held). The host can recompute
  // exactly this from the recipe.
  bool held = false;
};

struct FastSolveResult {
  enum class Status : std::uint8_t { Ok = 0, Cancelled, Failed, InvalidInput, Refused };
  Status status = Status::Failed;
  std::string message;
  std::vector<FastRecipe> recipes;           // one per Target ordinal (only on Ok)
  // One per Target ordinal (only on Ok, only when the timing stage ran; empty otherwise, also after parseFastRecipe: not serialized).
  std::vector<FastTiming> timing;
  std::vector<std::uint8_t> sourceVeto;  // Live solver only. A set bit forbids sampling across the preceding cut.
  std::vector<double> sourceExposure;        // fitted fractional Target position per Source frame (only on Ok)
  std::vector<ShotSpan> targetShots, sourceShots;  // statistic > 20
  FastCounters counters;
  FastTimes times;
  FastPolicyIdentity policy;
  std::string targetAnalysisIdentity, sourceAnalysisIdentity;
};

// Runs the full solve. Never throws. Any non-Ok status leaves `recipes` empty (no partial publication); the caller keeps
// its prior complete result. Refused: unequal shot counts, no verified anchors, inconsistent sequence, unusable fits.
// InvalidInput: bad arguments or fast policy not initialized.
FastSolveResult fastSolve(const FastRoleInput& target, const FastRoleInput& source, const FastSolveOptions& options);

// The Target and Source shot spans fastSolve measures (mean change between neighbouring 640x360 planes above 20), without
// solving. Ok; Cancelled; Refused with "Shot-count mismatch: ..." in `message` when the counts differ; Failed. Needs no
// initialized policy. Both roles need at least one plane.
FastSolveResult::Status fastShotSpans(const std::uint8_t* targetQ, int targetFrames, const std::uint8_t* sourceQ, int sourceFrames,
                                      const std::function<bool()>& cancelRequested, std::vector<ShotSpan>& targetShots,
                                      std::vector<ShotSpan>& sourceShots, std::string& message);

// ---- host render seam: top-down fast fields -> renderDecision's bottom-up host sampling --------------------------------
//
// Fast fields are DIS PRESET_MEDIUM calc(targetQ, donorQ) on TOP-DOWN 640x360 Q planes: kFieldFloats floats, interleaved
// (fx, fy) in Q pixels, row r = image row r (row 0 = top), fy positive = down. renderDecision / sampleDonorRegion sample with
// a BOTTOM-UP proxy convention (row 0 = bottom, fy positive = up). The seam is therefore exactly: host row = 359 - top-down
// row, fy -> -fy, fx unchanged. x/y geometry, half-open regions, interpolation, direct bit copies and the premultiplied
// RGBA weighting stay in renderDecision unchanged (the converted field is passed as RenderDecisionInput::donors[k].field,
// which takes precedence over any DIS route, so Target/donor Q planes are not needed at render time).
//
// SHA-256 of the kFieldFloats little-endian float32 values of a TOP-DOWN field (the recipe's fieldDigest).
Digest fastFieldDigest(const float* topDownField);
// In-place, allocation-free conversion of a top-down field to the host (bottom-up) convention. Call only after the digest of
// the original top-down bytes has been verified.
void fastFieldToHost(float* field);
// Regenerates one selected field with the fixed fast policy (DIS MEDIUM, empty initial flow) from the TOP-DOWN Q planes the
// recipe was solved on (640*360 bytes each, caller-owned), verifies fastFieldDigest against `expected` on the original
// top-down bytes, then converts in place. `hostField` is a caller-owned kFieldFloats buffer, written only on success.
// Takes the package compute region itself (the caller must not hold one) and polls `cancelled`. false + `error` on policy
// not initialized, cancellation, DIS failure or digest mismatch (the recipe is then stale: require Analyze).
// Ownership (T3): one verified host field is 1,843,200 bytes; the caller keys it by (recipe identity, Target frame/view,
// donor ordinal), shares it across rows/regions of the active frame, and frees it on frame eviction, edit or invalidation.
// The recipe text from serializeFastRecipe/parseFastRecipe supplies method, donorIndex/donorFrame, blendWeight
// (renderDecision u = 1 - blendWeight, donors[0] = recipe donor 0) and fieldDigest[k].
bool regenerateFastHostField(const std::uint8_t* targetQ, const std::uint8_t* donorQ, const Digest& expected, float* hostField,
                             const std::function<bool()>& cancelled, std::string& error);

// ---- versioned recipe serialization (reopen) ----------------------------------------------------------------------

constexpr const char* kFastRecipeFormat = "shiftloom.motion_alignment.fast_recipe v1";

// Deterministic text: format line, policy, counts, shots, one line per Target ordinal. Round-trips every field a host
// needs to render (method, donors, frames, weight, digests) plus provenance.
std::string serializeFastRecipe(const FastSolveResult& result);
// Strict parse; returns false with `error` on any malformed/unsupported input (result untouched in that case).
bool parseFastRecipe(const std::string& text, FastSolveResult& result, std::string& error);

}  // namespace shiftloom::ma
