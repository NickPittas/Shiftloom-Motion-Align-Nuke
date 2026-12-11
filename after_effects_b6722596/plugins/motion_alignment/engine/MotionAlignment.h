// Host-neutral correspondence and donor selection (plan R6 sec. 5.1 steps 1-2 / T09 first unit).
//
// Source = generated donor frames, Target = reference motion/geometry. The
// caller supplies, per role, bounded access to per-frame Y8 proxy planes
// (Q = 640x360 initial, F = 960x540 fine; both built by T08 engine/Proxy.h from
// native frames) plus the frame identities. The analysis compares every
// Target x Source pair (no cadence prefilter, no early drop), runs the
// reciprocal-anchor / maximal-support chain, independent backward and forward
// interval searches, the 960x540 +/-3 fine rank check, the fractional
// exposure fit, cut statistics / shot correspondence, and the bounded
// same-shot donor ordering. It never keeps an N_t x N_s matrix in memory: pair
// scores are produced in 16x16 tiles, reduced into O(N_t)/O(N_s) summaries and
// spooled to a caller-provided directory for the interval searches.
//
// Numerical choices come from the engine contract r1 sec. 1-6; the places
// where that text is ambiguous are listed at the end of this header.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <limits>
#include <string>
#include <vector>

#include "engine/ContentIdentity.h"
#include "engine/Proxy.h"

namespace shiftloom::ma {

enum class ProxyGrid : std::uint8_t { Q = 0, F = 1 };

constexpr std::size_t proxyGridPixels(ProxyGrid g) {
  return g == ProxyGrid::Q ? static_cast<std::size_t>(kProxyWidth) * kProxyHeight
                           : static_cast<std::size_t>(kFineWidth) * kFineHeight;
}

// One role's frames. `frames[i].frame` is the integer host frame identity of
// index i (unequal starts/durations are carried, never normalized). The
// analysis uses index order only; no cadence or fps relationship between the
// two roles is assumed.
struct ProxySequence {
  std::string role;                    // "target" / "source" (diagnostic)
  std::vector<FrameMeta> frames;       // size = frame count (>= 1)
  std::vector<Digest> contentDigests;  // optional (empty or one per frame): provenance only
  std::vector<std::uint8_t> nonFinite;  // optional (empty or one per frame): T08 non-finite proxy flag
  // Copies the Y8 plane of frame `index` on `grid` (proxyGridPixels bytes,
  // rows in T08 order) into `y8`. May throw; any exception fails the analysis.
  std::function<void(std::size_t index, ProxyGrid grid, std::uint8_t* y8)> readY8;
};

struct AnalysisOptions {
  // REQUIRED, existing directory. One uniquely named score spool file
  // (8*N_t*N_s bytes) is exclusively created in it (create-new, no-follow; an
  // existing file is never opened, truncated or deleted) and bound to that
  // creation for the whole call; it is gone on every exit.
  std::filesystem::path spoolDirectory;
  // Admission bound on the spool (checked arithmetic is always applied; the
  // default imposes no size cap).
  std::uint64_t maxSpoolBytes = std::numeric_limits<std::uint64_t>::max();
  // Admission bound on the declared resident engine bound (sum of the resident
  // AdmissionItems). Checked before any engine allocation; no cap by default.
  std::uint64_t maxResidentBytes = std::numeric_limits<std::uint64_t>::max();
  std::function<bool()> cancelRequested;  // polled per tile/row; also honors cancelFlag()
  // Optional progress notification (stage name, units done, units total).
  std::function<void(const char* stage, std::uint64_t done, std::uint64_t total)> progress;
};

struct ShotSpan {
  std::uint32_t begin = 0;  // inclusive index
  std::uint32_t end = 0;    // exclusive index
};

enum class MatchStatus : std::uint8_t {
  Matched = 0,          // anchor/bidirectional donor that is fine-rank 1
  Unresolved,           // no credible match (never a measured match)
  FineCheckRejected,    // matched donor failed the +/-3 fine rank check; choice cleared
  ShotMismatch,         // shot count/order/evidence mismatch; no cross-boundary reconstruction
  NonFiniteInput        // Target proxy was non-finite
};

enum class MatchEvidence : std::uint8_t { None = 0, ReciprocalAnchor, BidirectionalInterval };

enum class ShotCorrespondenceKind : std::uint8_t {
  PositionalEqualCount = 0,  // equal shot counts, no contradicting anchor evidence
  AnchorEvidence,            // unequal counts, unique ordered anchor-donor shot
  Mismatch                   // count/order/evidence mismatch
};

enum class DonorOrigin : std::uint8_t { NearestExposure = 0, PriorMatch, NearestExposureFallback };

struct DonorCandidate {
  std::uint32_t sourceIndex = 0;
  std::int64_t sourceFrame = 0;      // integer host identity
  double confidence = 0.0;           // combined all-pairs score (forward+check)*.5 of (Target, donor)
  double exposure = 0.0;             // Source frame's fitted fractional Target position
  bool exposureValid = false;
  DonorOrigin origin = DonorOrigin::NearestExposure;
  std::uint32_t exposureOrder = 0;   // 0-based position in the stable |exposure - i| order of the Source shot
  bool sameShot = true;              // inside the corresponded Source shot
  bool exposureGatePassed = false;   // lo-.025 <= exposure <= hi-1+.025 (Target shot [lo,hi))
  bool isPriorMatch = false;         // equals the Target's fine-checked match
  std::uint32_t targetShot = 0;      // Target shot index (cut > 20)
  std::uint32_t sourceShot = 0;      // Source shot index
};

struct TargetDecision {
  std::uint32_t targetIndex = 0;
  std::int64_t targetFrame = 0;
  MatchStatus status = MatchStatus::Unresolved;
  MatchEvidence evidence = MatchEvidence::None;
  // ACCEPTED anchor/interval match: hasMatch is true only when status == Matched
  // (fine rank 1). It is cleared, with evidence = None, on fine-check rejection,
  // ShotMismatch and NonFiniteInput; the cleared donor survives only in the
  // rejected* diagnostic fields below.
  bool hasMatch = false;
  std::uint32_t matchSourceIndex = 0;
  std::int64_t matchSourceFrame = 0;
  double matchScore = 0.0;
  // Diagnostic only, never a match: the anchor/interval donor of a frame whose match was not accepted.
  bool hasRejectedMatch = false;
  MatchEvidence rejectedEvidence = MatchEvidence::None;
  std::uint32_t rejectedSourceIndex = 0;
  std::int64_t rejectedSourceFrame = 0;
  double rejectedScore = 0.0;
  double matchMargin = 0.0;          // row max - second largest; meaningful when marginValid
  bool marginValid = false;
  // Fine +/-3 check (only for frames that had an anchor/interval match).
  bool fineChecked = false;
  std::uint32_t fineRank = 0;        // 1 = donor is the fine-error minimum (stable, earlier index on ties)
  double fineError = 0.0;            // mean |band diff| of the matched donor
  std::uint32_t fineBestIndex = 0;   // rank-1 Source frame inside the +/-3 window
  double fineBestError = 0.0;
  // Safe unresolved donor (never a measured match): fine-error minimum inside
  // the [previous known donor, next known donor] bracket and corresponded shot.
  bool hasSafeDonor = false;
  std::uint32_t safeDonorIndex = 0;
  std::int64_t safeDonorFrame = 0;
  double safeDonorFineError = 0.0;
  bool orderContradiction = false;   // accepted donor broke strict increase; match dropped
  // Cut / shot provenance.
  std::uint32_t targetShot = 0;
  bool hasSourceShot = false;
  std::uint32_t sourceShot = 0;      // corresponded Source shot
  // Donor list semantics: <=3 nearest-exposure finite donors of the corresponded Source shot, each
  // passing the inclusive exposure gate [lo-.025, hi-1+.025] of this Target shot, then the Target's
  // accepted same-shot prior match iff it passes the SAME gate and is not already listed. Only when
  // that list is empty does `donors` hold the single nearest-exposure frame as an UNVERIFIED safe
  // fallback (fallbackDonor = true, origin NearestExposureFallback, exposureGatePassed = false): it
  // never establishes a match and must not by itself enable the direct method. A direct candidate
  // needs genuine measured evidence: status == Matched and a donor with isPriorMatch.
  bool fallbackDonor = false;
  // Distinct from an empty gated list: true only when the fallback's fitted exposure lies within
  // .025 of a MEASURED cut (cut > 20) bounding this Target shot (edge = first incoming frame c - .5).
  // Clip terminals and non-finite barriers are not cuts. Never blended across the cut or promoted to direct.
  bool mixed = false;
  // Ordered same-shot donors (<= 3 nearest exposure + prior match), then fallback.
  std::vector<DonorCandidate> donors;
};

struct ShotCorrespondence {
  std::uint32_t targetShot = 0;
  bool hasSourceShot = false;
  std::uint32_t sourceShot = 0;
  ShotCorrespondenceKind kind = ShotCorrespondenceKind::Mismatch;
};

struct ExposureFit {
  bool valid = false;           // false iff N_t < 2, the Source frame is non-finite, or no finite Target interval exists
  double position = 0.0;        // fractional Target position i + alpha
  std::uint32_t interval = 0;   // chosen Target interval i (i, i+1)
  double alpha = 0.0;
  double score = 0.0;           // capped residual of the chosen candidate
  std::uint32_t candidates = 0; // distinct intervals evaluated
};

struct AnalysisCounters {
  std::uint64_t targetFrames = 0, sourceFrames = 0;
  std::uint64_t pairsExpected = 0;            // N_t * N_s
  std::uint64_t pairsCompared = 0;            // must equal pairsExpected on Ok
  std::uint64_t pairsExcludedNonFinite = 0;   // forced to the -2 sentinel
  std::uint64_t tileCount = 0;
  std::uint64_t descriptorBuilds = 0;         // Q descriptor builds (recomputed per Target tile for Source)
  std::uint64_t qPlaneReads = 0, fPlaneReads = 0;
  std::uint64_t appearanceDistances = 0;
  std::uint64_t exposureBandBuilds = 0, exposureCandidateEvals = 0;
  std::uint64_t spoolBytesWritten = 0, spoolBytesRead = 0, spoolFileBytes = 0;
  std::uint64_t seeds = 0, chainAnchors = 0;
  std::uint64_t intervals = 0, degenerateIntervals = 0, intervalRowsForward = 0, intervalRowsBackward = 0;
  std::uint64_t bidirectionalAccepted = 0;
  std::uint64_t fineBandBuilds = 0, fineComparisons = 0, fineChecked = 0, fineRejected = 0;
  std::uint64_t safeDonorBandBuilds = 0, safeDonorComparisons = 0;
  std::uint64_t orderContradictions = 0;
  std::uint64_t targetCuts17 = 0, sourceCuts17 = 0, targetCuts20 = 0, sourceCuts20 = 0;
  // RESERVED upper bound actually requested from the admission ledger (peak of the
  // simultaneously reserved Holds; enforced <= declaredBoundBytes before each allocation).
  std::uint64_t peakEngineBytes = 0;
  // MEASURED live high water of engine-owned container storage (std::vector capacity()*sizeof,
  // sampled at each allocation/release). Excludes OpenCV internals, allocator slack,
  // std::map/shared_ptr node overhead, stack and the returned admission list.
  std::uint64_t peakObservedLiveBytes = 0;
  std::uint64_t declaredBoundBytes = 0;       // == CorrespondenceResult::residentBoundBytes
};

struct AdmissionItem {
  const char* name = "";
  std::uint64_t bytes = 0;  // resident bound (spool item: disk bytes)
};

struct CorrespondenceResult {
  enum class Status : std::uint8_t { Ok = 0, Cancelled, Failed, InvalidInput };
  Status status = Status::Failed;
  std::string message;                       // failure / invalid-input detail (empty on Ok)
  std::vector<TargetDecision> decisions;     // one per Target index
  std::vector<ExposureFit> sourceExposure;   // one per Source index
  std::vector<ShotSpan> targetShots, sourceShots;  // cut > 20 statistic
  std::vector<ShotCorrespondence> shotCorrespondence;  // one per Target shot
  std::vector<double> targetChange, sourceChange;      // inter-frame NORM_L1/size (index 0 = 0); NaN = unknown (adjacent to a non-finite frame)
  std::vector<AdmissionItem> admission;
  std::uint64_t residentBoundBytes = 0;      // sum of resident admission items
  AnalysisCounters counters;
};

// Runs the full per-Target correspondence decision. Never throws (std or non-std
// exceptions from the reader/progress/cancel callbacks included): invalid
// input, I/O failure, reader failure, accounting breach or cancellation yields a non-Ok status and
// no decisions (the previous complete record, if any, remains the caller's).
CorrespondenceResult analyzeCorrespondence(const ProxySequence& target, const ProxySequence& source,
                                           const AnalysisOptions& options);

// Interpretation notes (engine contract r1 text is ambiguous or silent):
//  1. Interval sweeps are monotone: the ascending sweep sets lo=j+1 and the
//     descending sweep sets hi=j after an accepted row (the contract's
//     "forward descending/backward ascending" wording would violate its own
//     strictly-increasing post-condition).
//  2. (R6 Q1) An interval with no Target interior row or no Source interior column makes no choice.
//     A non-empty window of one valid column has runner-up = -1; otherwise the runner-up is the
//     second-largest combined score. Invalid (non-finite) frames are omitted before ranking.
//  3. (R6 Q2) The reverse winner is the argmax over ALL valid interior Target rows between the two
//     anchors (earliest on ties), identical in both sweeps; it is not restricted to a cut>17 span.
//  4. Fine check uses the contract's single [1::3,1::3] sample (57,600 floats);
//     plan 6.1's "two-sample" fine-band row is an upper bound on that.
//  5. "Prior donor" = the frame's own fine-checked match; there is none for
//     unmatched/rejected frames.
//  6. `mixed` = empty gated list AND the nearest-exposure fallback sits within .025 of a measured cut
//     bounding the Target shot (see TargetDecision); an empty gated list alone is only `fallbackDonor`.
//  8. (R6 Q3) Unequal shot counts: a Target shot is supported only by one unambiguous Source shot
//     (finite, fine-rank-1 matches). Only pairs present in every maximum-cardinality strictly
//     increasing one-to-one chain are accepted; everything else is Mismatch (no cut is crossed).
//  9. Adjacent distances involving a non-finite frame are unknown (NaN): they are neither a >17 nor
//     a >20 cut, but both sides of the frame are hard span barriers; non-finite frames are omitted
//     from ranking, exposure fitting and donor ordering. Their initial pairs are still counted.
//  7. Descriptor clipping is applied after all three raw fields are formed.
}  // namespace shiftloom::ma
