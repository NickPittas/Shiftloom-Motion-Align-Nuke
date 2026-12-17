// The People mode pose session and per-row timing cost (plan R4 C6 as amended by corrections D1 and D7; T10b).
// Two independent pieces:
//   * PoseSession / PoseDetections / detectPeople: the pinned pose worker and the cached detections. A worker failure,
//     bad reply or timeout throws (Status::Failed); it is never an absence.
//   * PeopleCost: the per-row People cost terms (D, V, M, row-level fallback, term dropping, observability counts).
//     It makes NO per-shot decision: "no person in shot N" and the General-used warning text belong to the caller, which
//     reads shotPeople() and RefineReport after the shots exist.
// Everything here is ANALYSIS only (never an output pixel).
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "engine/perf/Common.h"
#include "engine/perf/Dispatch.h"
#include "engine/perf/Mode.h"
#include "engine/perf/Shots.h"
#include "engine/perf/Worker.h"

namespace shiftloom::ma::perf {

constexpr std::size_t kPoseLandmarks = 33;
constexpr std::size_t kMaxPoses = 8;
constexpr std::size_t kKeptPeople = 4;

struct PoseLandmark {
  float x = 0, y = 0;                    // normalized coordinates of the detected picture
  std::optional<float> visibility, presence;
};
struct Pose {
  std::array<PoseLandmark, kPoseLandmarks> landmarks;
};

// A pose worker exit that could not be confirmed; derives from WorkerExitUnconfirmed (catch the base to cover Face too).
struct PoseWorkerExitUnconfirmed final : WorkerExitUnconfirmed {
  PoseWorkerExitUnconfirmed() : WorkerExitUnconfirmed("could not confirm exit of the pose worker") {}
};

// The pinned pose worker; one session per analysis. Worker failure, a bad reply or a timeout throws Failed (never an
// absence); cancel stops the worker; success settles it with finish().
class PoseSession {
 public:
  virtual ~PoseSession() = default;
  // `rgb` is the picture as RGB8 top-down (`width * height * 3`). Role is Target or Source. Reply is validated like Face's checkReply.
  virtual std::vector<Pose> detect(Role role, std::int64_t frame, std::uint32_t width, std::uint32_t height,
                                   const std::uint8_t* rgb, std::uint64_t seq) = 0;
  virtual void finish() = 0;
  virtual void stop() = 0;
};

// Verifies the Face receipt and the pose model (9,398,198 bytes, SHA-256 4eaa5eb7...c4ad) and starts the worker; else
// "People needs the pose model. Run setup."
std::unique_ptr<PoseSession> openPoseSession(const PoseProvision& provision, const CancelFn& cancelled);

// The pinned pose model digest (lowercase hex) stored in a People record.
const char* poseModelSha256();

// Hosts fill this next to appFaceProvision.
PoseProvision appPoseProvision(const std::string& dataDir, const std::string& toolsDir, const std::string& scratchDir);

// ---- cached detections -------------------------------------------------------------------------------------------

struct CachedLandmark {
  float x = 0, y = 0;      // normalized coordinates of the detected picture
  float confidence = 1;    // visibility, else presence, else 1
  float reserved = 0;
};
struct CachedPose {
  std::array<CachedLandmark, kPoseLandmarks> lm;
};
struct FramePoses {
  std::vector<CachedPose> poses;
  std::uint32_t confidenceAbsent = 0;  // landmarks with neither visibility nor presence
  bool detected = false;               // false: this frame was never detected (never means "no person")
};
constexpr std::uint64_t kPoseFrameBytesMax = kMaxPoses * kPoseLandmarks * sizeof(CachedLandmark);

// Detections of one analysis: Target per row (canvas picture), Source per donor-table entry (unclipped Source layer-native
// picture, D1). The worst case (8 x 33 x 16 B per frame-role) is checked against `budgetBytes` before anything is held:
// "Not enough memory for People detection. Shorten the range or free memory."
class PoseDetections {
 public:
  PoseDetections(std::size_t targetFrames, std::size_t sourceFrames, std::uint64_t budgetBytes);
  void put(Role role, std::size_t index, const std::vector<Pose>& poses);
  const FramePoses& at(Role role, std::size_t index) const;
  std::size_t size(Role role) const { return role == Role::Target ? target_.size() : source_.size(); }

 private:
  std::vector<FramePoses> target_, source_;
};

// One picture to detect: `rgb` is filled by the provider (RGB8, top-down, width * height * 3).
struct PoseFrame {
  std::int64_t frame = 0;
  std::uint32_t width = 0, height = 0;
};
using PicturePoseProvider = std::function<PoseFrame(std::size_t index, std::vector<std::uint8_t>& rgb)>;

// Detects `indices` of one role in order. Cancel is checked before every frame (the worker is stopped first); progress is
// reported as Stage::Reading from `from` to `to` after every frame. `seq` is incremented once per request.
void detectPeople(PoseSession& session, Role role, const std::vector<std::size_t>& indices,
                  const PicturePoseProvider& picture, PoseDetections& out, const CancelFn& cancelled,
                  const ProgressFn& progress, float from, float to, std::uint64_t& seq);

// ---- the People cost ---------------------------------------------------------------------------------------------

// Term order everywhere: E, D, V, M with weights 0.4, 0.25, 0.15, 0.2.
enum PeopleTerm : std::size_t { kTermE = 0, kTermD = 1, kTermV = 2, kTermM = 3 };

// Everything PeopleCost reads (all references must outlive it). Planes are the retained Q planes of refineTiming:
// Target and its coverage per Target row on the canvas, Source and its coverage per donor in Source layer-native space.
struct PeopleInput {
  const Inputs& inputs;                           // shots, donor native table (inputs.coverage.native), sourceVeto
  const AnalysisCanvas& canvas;                   // source[t] placement per Target row (empty = identity)
  const std::vector<std::uint8_t>& targetQ;
  const std::vector<std::uint8_t>& targetCoverage;
  const std::vector<std::uint8_t>& sourceQ;
  const std::vector<std::uint8_t>& sourceCoverage;
  std::uint32_t sourceWidth, sourceHeight;        // Source layer-native size
  const std::vector<std::int64_t>& targetNative;  // native ordinal per Target row (equal neighbours = same native frame)
  double targetNativeRate, sourceNativeRate;      // native frames per second
};

struct PeopleCandidate {
  std::uint32_t lo = 0, hi = 0;  // donor-table entries; hi == lo unless between
  double fraction = 0;
  bool between = false;
};

struct PeopleCandidateTerms {
  double value[4]{};             // E, D, V, M (E filled by finishRow)
  bool has[4]{};                 // the term exists for this candidate (before the row intersection)
  double cost = 0;
};

// The plan of one row between planRow() and finishRow().
struct PeopleRowPlan {
  bool applies = false;          // false: General cost for ALL candidates of the row (counted)
  bool inSet[4]{};               // term set shared by every candidate of the row (E decided by finishRow)
  std::vector<PeopleCandidateTerms> candidates;  // same order as the candidates passed to planRow
};

struct PeopleShotCounts {
  std::uint32_t targetFrames = 0;  // Target rows with at least one kept person
  std::uint32_t sourceFrames = 0;  // donors with at least one kept person (unclipped native space)
  std::uint32_t maxDetected = 0;
};

class PeopleCost {
 public:
  // Extracts the kept people of every Target row and donor of every shot, the per-shot scales and the adjacency tables.
  // Every Target row of a shot and every unvetoed donor of a shot must have been detected (else Failed: never an absence).
  // Cancel is checked per frame.
  PeopleCost(const PeopleInput& input, const PoseDetections& detections, const CancelFn& cancelled);
  ~PeopleCost();

  PeopleShotCounts shotPeople(std::size_t shotIndex) const;

  // 0/255 plane of kQ = kProxyWidth x kProxyHeight bytes: the union of the kept Target boxes of `row`, each expanded by
  // 0.5 x its own height. Use as the row's E weight only when planRow(row, ...) returned applies == true.
  void roiQ(std::size_t row, std::uint8_t* out) const;

  // Step 1, before E: D/V/M of every candidate and the row-level fallback. applies == false when the Target row has no
  // person or any candidate (both endpoints for a fraction) has no valid pair; the row is then counted.
  PeopleRowPlan planRow(std::size_t row, const std::vector<PeopleCandidate>& candidates);

  // Step 2, after E was computed for every candidate with the ROI weight: `e[i]`, `eEvidence[i]` (the denominator test of
  // the General cost). E joins the row's term set only when every candidate has evidence. Fills `cost` (one per candidate)
  // and returns true. Returns false when every term is dropped: the row is counted and the caller recomputes General cost
  // (no ROI weight) for all candidates.
  bool finishRow(std::size_t row, PeopleRowPlan& plan, const std::vector<double>& e,
                 const std::vector<std::uint8_t>& eEvidence, std::vector<double>& cost);

  // The caller's final choice for a People row (candidate index in the planRow order); feeds the report means.
  void chosen(std::size_t row, std::size_t candidate);

  // peopleTargetFrames, peopleSourceFrames, peopleMaxDetected, peopleFallbackRows, confidenceAbsent, termMean, motionShare
  // and the printed People rows of one shot.
  void fillReport(std::size_t shotIndex, RefineReport& report) const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace shiftloom::ma::perf
