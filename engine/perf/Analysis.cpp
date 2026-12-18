#include "engine/perf/Analysis.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <type_traits>

namespace shiftloom::ma::perf {
namespace {

const char* const kFormat = "shiftloom.motion_alignment.performance v1";
const char* const kFormat2 = "shiftloom.motion_alignment.performance v2";
const char* const kFormat3 = "shiftloom.motion_alignment.performance v3";
constexpr std::size_t kMaxItems = 1u << 20;
constexpr double kMaxReal = 1e7;                  // v2 canvas, placement and report values
constexpr std::uint64_t kMaxCanvasPixels = 1u << 28;
constexpr std::uint32_t kMaxCanvasSide = 65536;
constexpr std::size_t kMaxPeopleRows = 3;

// One field list serves both directions: every value is a space-terminated unsigned token, strings are length-prefixed.
struct Archive {
  bool bounded = false;
  // No record, frame-count or container size limit (user rule: no size limits). Reads are still checked against the
  // text actually present (string lengths, list items) and kMaxItems, so a corrupt count cannot over-allocate.
  void charge(std::uint64_t, std::size_t) {}
  void room(std::size_t) const {}
  bool writing = true;
  std::string text;
  std::size_t at = 0;

  void word(std::uint64_t& v) {
    if (writing) {
      const auto digits = std::to_string(v);
      room(digits.size()+1);
      text += digits;
      text += ' ';
      return;
    }
    v = 0;
    std::size_t digits = 0;
    while (at < text.size() && text[at] >= '0' && text[at] <= '9') {
      const std::uint64_t d = static_cast<std::uint64_t>(text[at++] - '0');
      if (v > (~std::uint64_t(0) - d) / 10) refuse("number out of range");
      v = v * 10 + d;
      ++digits;
    }
    if (digits == 0 || at >= text.size() || text[at] != ' ') refuse("truncated record");
    ++at;
  }
};

template <class T>
std::enable_if_t<std::is_integral<T>::value || std::is_enum<T>::value> io(Archive& a, T& v) {
  std::uint64_t w = static_cast<std::uint64_t>(v);
  a.word(w);
  if (!a.writing) {
    v = static_cast<T>(w);
    if (static_cast<std::uint64_t>(v) != w) refuse("value out of range");
  }
}
void io(Archive& a, float& v) {
  std::uint32_t bits = 0;
  std::memcpy(&bits, &v, 4);
  io(a, bits);
  std::memcpy(&v, &bits, 4);
}
void io(Archive& a, double& v) {
  std::uint64_t bits = 0;
  std::memcpy(&bits, &v, 8);
  io(a, bits);
  std::memcpy(&v, &bits, 8);
}
void io(Archive& a, std::string& s) {
  std::uint64_t n = s.size();
  a.word(n);
  if (a.writing) {
    a.room(n);
    a.text += s;
  } else {
    if (n > a.text.size() - a.at) refuse("truncated record");
    a.charge(n,1);
    s.assign(a.text, a.at, static_cast<std::size_t>(n));
    a.at += static_cast<std::size_t>(n);
  }
}
template <class T, std::size_t N>
void io(Archive& a, std::array<T, N>& v) {
  for (T& x : v) io(a, x);
}
template <class T, std::size_t N>
void io(Archive& a, T (&v)[N]) {
  for (T& x : v) io(a, x);
}
template <class T>
void io(Archive& a, std::optional<T>& v) {
  bool present = v.has_value();
  io(a, present);
  if (!present) {
    v.reset();
    return;
  }
  if (!v) v.emplace();
  io(a, *v);
}
template <class T>
void io(Archive& a, std::vector<T>& v) {
  std::uint64_t n = v.size();
  a.word(n);
  a.charge(n,sizeof(T));
  if (!a.writing) {
    if (n > kMaxItems || n > a.text.size()) refuse("list too long");
    v.clear();
    v.resize(static_cast<std::size_t>(n));
  }
  for (auto& x : v) io(a, x);
}
template <class... T>
void all(Archive& a, T&... v) {
  (io(a, v), ...);
}

void io(Archive& a, Rate& v) { all(a, v.num, v.den); }
void io(Archive& a, Anchor& v) { all(a, v.target, v.source); }
void io(Archive& a, PerformanceOptions& v) { all(a, v.priority, v.anchors, v.holdAfter, v.sampling); }
void io(Archive& a, Settings& v) { all(a, v.followPerformance, v.detectCuts, v.wholeFrames, v.matchMask, v.performance); }
void io(Archive& a, Recipe& v) {
  all(a, v.targetFrame, v.method, v.donorIndex, v.weight, v.fieldDigest, v.flagged, v.guided, v.held, v.tier);
}
void io(Archive& a, Shot& v) { all(a, v.targetBegin, v.targetEnd, v.sourceBegin, v.sourceEnd); }
void io(Archive& a, Channel& v) { all(a, v.fwdWinner, v.fwdRunner, v.revWinner, v.revRunner, v.gapFwd, v.gapRev); }
void io(Archive& a, Decision& v) {
  all(a, v.graph, v.shot, v.phase, v.donor, v.native, v.frame, v.patch, v.landmark, v.offsets, v.support, v.flags, v.patchChannel,
      v.landmarkChannel, v.status, v.anchor, v.conflict, v.cadence, v.clamped, v.hold);
}
void io(Archive& a, RifeIdentity& v) {
  all(a, v.protocol, v.adapter, v.backend, v.device, v.deviceName, v.python, v.torch, v.sourceTreeSha256, v.flownetSha256,
      v.runtimeLockSha256, v.manifestSha256, v.workerSha256);
}
void io(Archive& a, DonorProof& v) { all(a, v.index, v.graph, v.native, v.pixelSha256, v.width, v.height, v.originX, v.originY); }
void io(Archive& a, Slot& v) {
  all(a, v.key, v.payloadSha256, v.bytes, v.width, v.height, v.originX, v.originY, v.alpha, v.lo, v.hi, v.fractionBits, v.proof);
}
void io(Archive& a, SampledRow& v) { all(a, v.phaseBits, v.reason, v.protect, v.constrained, v.op, v.index); }
void io(Archive& a, SamplesData& v) { all(a, v.backend, v.ready, v.veto, v.donors, v.rows, v.slots); }
// The v1 field list, unchanged and in its original order.
void ioV1(Archive& a, Analysis& v) {
  all(a, v.settings, v.targetStart, v.targetFps, v.sourceRate, v.targetWidth, v.targetHeight, v.sourceWidth, v.sourceHeight,
      v.originX, v.originY, v.donorFrames, v.donorNative, v.recipes, v.shots, v.decisions, v.sampled, v.samples);
}

// ---- record v2: every count is checked against its plan bound and the remaining text BEFORE it allocates.
void ioReal(Archive& a, double& v) {
  io(a, v);
  if (!a.writing && (!std::isfinite(v) || std::fabs(v) > kMaxReal)) refuse("a record value is out of range");
}
template <class T>
void ioN(Archive& a, std::vector<T>& v, std::size_t most) {
  std::uint64_t n = v.size();
  a.word(n);
  if (!a.writing) {
    if (n > most || n > kMaxItems || n > (a.text.size() - a.at) / 2) refuse("list too long");
    a.charge(n, sizeof(T));
    v.clear();
    v.resize(static_cast<std::size_t>(n));
  }
  for (auto& x : v) io(a, x);
}
void ioReals(Archive& a, std::vector<double>& v, std::size_t most) {
  std::uint64_t n = v.size();
  a.word(n);
  if (!a.writing) {
    if (n > most || n > (a.text.size() - a.at) / 2) refuse("list too long");
    a.charge(n, sizeof(double));
    v.assign(static_cast<std::size_t>(n), 0.0);
  }
  for (double& x : v) ioReal(a, x);
}
void io(Archive& a, Affine2& v) { ioReal(a, v.a), ioReal(a, v.b), ioReal(a, v.c), ioReal(a, v.d), ioReal(a, v.tx), ioReal(a, v.ty); }
void io(Archive& a, ClipPoly& v) {
  std::uint64_t n = v.n;
  if (a.writing && n > 8) refuse("a clip has more than 8 corners");
  a.word(n);
  if (!a.writing) {
    if (n > 8) refuse("a clip has more than 8 corners");
    v = ClipPoly();
    v.n = static_cast<std::uint8_t>(n);
  }
  for (std::size_t i = 0; i < v.n; ++i) ioReal(a, v.x[i]);
  for (std::size_t i = 0; i < v.n; ++i) ioReal(a, v.y[i]);
}
void io(Archive& a, Placement& v) { all(a, v.m, v.clip); }
// A placement list holds exactly `expect` entries (or none, when `orNone`).
void ioPlacements(Archive& a, std::vector<Placement>& v, std::size_t expect, bool orNone) {
  std::uint64_t n = v.size();
  a.word(n);
  if (!a.writing) {
    if (!(n == expect || (orNone && n == 0)) || n > kMaxItems || n > (a.text.size() - a.at) / 2) refuse("bad canvas placement count");
    a.charge(n, sizeof(Placement));
    v.clear();
    v.resize(static_cast<std::size_t>(n));
  }
  for (Placement& p : v) io(a, p);
}
void io(Archive& a, SupportBox& v) { all(a, v.x0, v.y0, v.x1, v.y1); }
void io(Archive& a, RowChange& v) { io(a, v.row), ioReal(a, v.prior), ioReal(a, v.value), ioReal(a, v.margin); }
void io(Archive& a, PeopleRowAreas& v) {
  io(a, v.row);
  ioReals(a, v.detected, 8);
  ioReals(a, v.kept, 4);
}
void io(Archive& a, MaskBinding& v) { all(a, v.present, v.layerId, v.stage); }
void io(Archive& a, MaskRow& v) { all(a, v.present, v.planeSha256); }
void io(Archive& a, RefineReport& v, std::size_t rows) {
  all(a, v.shot, v.kT, v.kS, v.reducedFromBudget, v.gapsAccepted, v.measuredRepeats, v.keptPrior, v.absentRows,
      v.peopleTargetFrames, v.peopleSourceFrames, v.peopleMaxDetected, v.peopleFallbackRows, v.maskAbsentRows,
      v.confidenceAbsent, v.reportRow, v.supportBoxes, v.maskBoxes, v.fingerprints);
  for (double& x : v.termMean) ioReal(a, x);
  ioReal(a, v.motionShare);
  ioN(a, v.changes, rows);
  ioN(a, v.peopleRows, kMaxPeopleRows);
}

void ioCanvas(Archive& a, AnalysisCanvas& c, std::size_t rows, std::size_t donors) {
  io(a, c.width), io(a, c.height), io(a, c.par), io(a, c.tick), io(a, c.origin);
  if (!a.writing) {
    if (c.origin > kCanvasOriginAe) refuse("unknown canvas origin");
    if (c.width < 1 || c.height < 1 || c.width > kMaxCanvasSide || c.height > kMaxCanvasSide ||
        static_cast<std::uint64_t>(c.width) * c.height > kMaxCanvasPixels)
      refuse("bad canvas size");
    if (c.par.num <= 0 || c.par.den <= 0 || c.tick.num <= 0 || c.tick.den <= 0) refuse("bad canvas rate");
  }
  ioPlacements(a, c.target, rows, false);
  ioPlacements(a, c.source, rows, false);
  ioPlacements(a, c.mask, rows, true);
  ioPlacements(a, c.sourceNominal, donors, false);
}

// v2: the v1 fields, then the analysis-mode settings, canvas, mask identity, timing key and reports.
void ioV2(Archive& a, Analysis& v) {
  ioV1(a, v);
  io(a, v.settings.analysis), io(a, v.settings.maskChannel), io(a, v.settings.analysisExplicit);
  if (!a.writing) {
    if (v.settings.analysis > AnalysisMode::CustomMask) refuse("unknown analysis mode");
    if (v.settings.maskChannel > MaskChannel::Luma) refuse("unknown mask channel");
  }
  const std::size_t rows = v.recipes.size(), donors = v.donorFrames.size();
  ioCanvas(a, v.canvas, rows, donors);
  io(a, v.maskBinding);
  std::uint64_t n = v.maskRows.size();
  a.word(n);
  if (!a.writing) {
    if (!(n == 0 || n == rows) || n > (a.text.size() - a.at) / 2) refuse("bad mask row count");
    a.charge(n, sizeof(MaskRow));
    v.maskRows.clear();
    v.maskRows.resize(static_cast<std::size_t>(n));
  }
  for (MaskRow& r : v.maskRows) io(a, r);
  io(a, v.timingRevision), io(a, v.timingKeySha256), io(a, v.poseModelSha256);
  n = v.refineReports.size();
  a.word(n);
  if (!a.writing) {
    if (n > v.shots.size() || n > (a.text.size() - a.at) / 2) refuse("too many refine reports");
    a.charge(n, sizeof(RefineReport));
    v.refineReports.clear();
    v.refineReports.resize(static_cast<std::size_t>(n));
  }
  for (RefineReport& r : v.refineReports) io(a, r, rows);
}
// v3: exactly the v2 fields, then the line-up setting, the row counts and one key flag and key time per row.
void ioV3(Archive& a, Analysis& v) {
  ioV2(a, v);
  io(a, v.settings.lineUp), io(a, v.kept), io(a, v.filled);
  for (Recipe& r : v.recipes) io(a, r.keyed);
  for (Recipe& r : v.recipes) ioReal(a, r.keyTime);
}
void io(Archive& a, Analysis& v) {
  if (v.recordVersion == 3) ioV3(a, v);
  else if (v.recordVersion == 2) ioV2(a, v);
  else ioV1(a, v);
}

// The shipped digest function writes lowercase hex; a ready identity carries only these.
bool isHex64(const std::string& s) {
  if (s.size() != 64) return false;
  for (const char c : s)
    if ((c < '0' || c > '9') && (c < 'a' || c > 'f')) return false;
  return true;
}

bool isHexOrEmpty(const std::string& s) { return s.empty() || isHex64(s); }

// The shots partition the Target rows and the donor table, in order.
void checkPartition(const Analysis& a) {
  std::uint32_t row = 0, column = 0;
  for (const Shot& s : a.shots) {
    if (s.targetBegin != row || s.targetEnd < s.targetBegin || s.sourceBegin != column || s.sourceEnd < s.sourceBegin)
      refuse("the shots do not partition the rows");
    row = s.targetEnd;
    column = s.sourceEnd;
  }
  if (row != a.recipes.size() || column != a.donorFrames.size()) refuse("the shots do not cover the rows");
}

// Record v2 only (plan R4 C1, C8, C9): the mode, canvas, mask identity, key and reports are consistent with the rest.
void validateV2(const Analysis& a) {
  const Settings& s = a.settings;
  const std::size_t n = a.recipes.size(), m = a.donorFrames.size();
  if (s.analysis > AnalysisMode::CustomMask || s.maskChannel > MaskChannel::Luma) refuse("unknown analysis setting");
  const bool follows = s.analysis == AnalysisMode::Face || s.analysis == AnalysisMode::Lips;
  // From record version 3 Face and Lips run the two-pass method: explicit, with the flag off. Version 2 had the flag on.
  if (a.recordVersion >= 3 ? (s.followPerformance || (follows && !s.analysisExplicit)) : follows != s.followPerformance)
    refuse("the analysis mode does not match the Follow setting");
  if (follows && s.performance.priority != (s.analysis == AnalysisMode::Face ? Priority::Face : Priority::Lips))
    refuse("the analysis mode does not match the Follow priority");
  if (s.analysis == AnalysisMode::CustomMask && !s.matchMask) refuse("Custom Mask needs its mask");
  if (!s.analysisExplicit && s.analysis != deriveAnalysis(s, s.matchMask)) refuse("a derived analysis mode is inconsistent");
  const AnalysisCanvas& c = a.canvas;
  if (c.origin > kCanvasOriginAe || c.width < 1 || c.height < 1 || c.width > kMaxCanvasSide || c.height > kMaxCanvasSide ||
      static_cast<std::uint64_t>(c.width) * c.height > kMaxCanvasPixels || c.par.num <= 0 || c.par.den <= 0 ||
      c.tick.num <= 0 || c.tick.den <= 0)
    refuse("bad canvas");
  if (c.target.size() != n || c.source.size() != n || !(c.mask.empty() || c.mask.size() == n) || c.sourceNominal.size() != m)
    refuse("the canvas does not match the rows");
  if (!a.maskRows.empty() && a.maskRows.size() != n) refuse("the mask rows do not match the rows");
  if (s.analysis == AnalysisMode::CustomMask && a.maskRows.size() != n) refuse("Custom Mask needs one mask row per row");
  for (const MaskRow& r : a.maskRows)
    if (r.present ? !isHex64(r.planeSha256) : !r.planeSha256.empty()) refuse("a mask row digest is invalid");
  if (!isHexOrEmpty(a.timingKeySha256) || !isHexOrEmpty(a.poseModelSha256) || a.timingRevision > (1u << 16))
    refuse("bad timing key or pose digest");
  if (a.refineReports.size() > a.shots.size()) refuse("too many refine reports");
  for (const RefineReport& r : a.refineReports) {
    if (r.shot >= a.shots.size() || r.kT > kMaxItems || r.kS > kMaxItems) refuse("a refine report is out of range");
    for (const std::uint32_t row : r.reportRow)
      if (row >= n) refuse("a refine report row is out of range");
    for (const RowChange& ch : r.changes)
      if (ch.row >= n) refuse("a refine report row is out of range");
    for (const PeopleRowAreas& p : r.peopleRows)
      if (p.row >= n) refuse("a refine report row is out of range");
  }
}

// Record v3 only: the two-pass result is a plain whole-frame curve with at least one key and keys that never go
// back (a row held at a cut may repeat its neighbour key).
void validateV3(const Analysis& a) {
  const std::size_t n = a.recipes.size(), m = a.donorFrames.size();
  if (a.settings.followPerformance || a.sampled || a.settings.performance.sampling != Sampling::Whole) refuse("a v3 record is not a Fast whole-frame record");
  bool any = false;
  double last = 0;
  for (std::size_t i = 0; i < n; ++i) {
    const Recipe& r = a.recipes[i];
    if (r.method != 0) refuse("a v3 recipe is not direct");
    if (!std::isfinite(r.keyTime) || r.keyTime < 0.0 || r.keyTime > static_cast<double>(m - 1)) refuse("a key time is out of range");
    if (!r.keyed) continue;
    if (any && r.keyTime < last) refuse("the key times go back");
    any = true;
    last = r.keyTime;
  }
  if (!any) refuse("a v3 record has no key");
}

void validate(const Analysis& a) {
  const std::size_t n = a.recipes.size(), m = a.donorFrames.size();
  const bool v2 = a.recordVersion >= 2;
  if (n == 0 || m == 0) refuse("empty analysis");
  if (!a.targetWidth || !a.targetHeight || !a.sourceWidth || !a.sourceHeight) refuse("bad format");
  for (std::size_t i = 1; i < m; ++i)
    if (a.donorFrames[i] <= a.donorFrames[i - 1]) refuse("the donor table is not ascending");
  for (std::size_t i = 0; i < n; ++i) {
    const Recipe& r = a.recipes[i];
    if (r.targetFrame != a.targetStart + static_cast<std::int64_t>(i)) refuse("recipes are out of order");
    if (r.method > 2 || r.donorIndex[0] >= m || r.donorIndex[1] >= m) refuse("recipe donor out of range");
  }
  if (v2) validateV2(a);
  if (a.recordVersion == 3) validateV3(a);
  if (!a.settings.followPerformance && !a.sampled) {
    // v1: an unsampled Fast record has no shots; a v2 one may carry them (evaluated restore and per-shot reports).
    if (!a.decisions.empty() || a.sampled || (!v2 && !a.shots.empty())) refuse("unexpected performance data");
    if (!a.shots.empty()) checkPartition(a);
    return;
  }
  if (a.donorNative.size() != m || a.decisions.size() != (a.settings.followPerformance ? n : 0)) refuse("incomplete performance data");
  for (std::size_t i = 1; i < m; ++i)
    if (a.donorNative[i] <= a.donorNative[i - 1]) refuse("the donor natives are not ascending");
  checkPartition(a);
  for (std::size_t i = 0; i < n; ++i) {
    const Recipe& r = a.recipes[i];
    if (!a.settings.followPerformance) {
      if (r.method != 0 || a.settings.performance.holdAfter) refuse("invalid fast sampling recipe");
      continue;
    }
    const Decision& d = a.decisions[i];
    if (r.method != 0) refuse("a performance recipe is not direct");
    if (d.donor >= m || d.shot >= a.shots.size() || r.donorIndex[0] != d.donor) refuse("decision out of range");
    if (d.hold && (!a.settings.performance.holdAfter || d.graph <= *a.settings.performance.holdAfter)) refuse("bad hold row");
  }
  // The hold decisions are exactly the rows after the active end, and the active end is the hold_after frame.
  std::size_t activeEnd = n;
  for (std::size_t i = 0; i < n; ++i)
    if (a.settings.followPerformance && a.decisions[i].hold) { activeEnd = i; break; }
  if (a.settings.performance.holdAfter) {
    const std::int64_t r = *a.settings.performance.holdAfter - a.targetStart;
    if (r < 0 || static_cast<std::size_t>(r) + 1 != activeEnd) refuse("the hold rows do not start after the active end");
  } else if (activeEnd != n) refuse("hold rows exist without a hold_after frame");
  if (a.settings.performance.sampling > Sampling::Bim) refuse("the sampling method is unknown");
  const bool fractional = a.settings.performance.sampling != Sampling::Whole;
  if (a.sampled != fractional) refuse("the sample map does not match the settings");
  if (!a.sampled) return;
  if (a.samples.rows.size() != n || a.samples.veto.size() != m) refuse("the sample map is incomplete");
  if (a.samples.backend != sampleBackend(a.settings.performance.sampling))
    refuse("the sample map backend does not match the selected engine");
  std::size_t shot = 0;  // the shot holding the current row; the shots partition the rows in order
  bool holdStarted = false;
  for (std::size_t i = 0; i < n; ++i) {
    const SampledRow& s = a.samples.rows[i];
    const std::size_t limit = s.op == SampleOpKind::Direct ? m : s.op == SampleOpKind::Between ? a.samples.slots.size() : n;
    if (s.op > SampleOpKind::Hold || s.index >= limit) refuse("sample row out of range");
    // MeasuredRepeat and GapScored exist only in v2 records.
    if (s.reason > (v2 ? SampleReason::GapScored : SampleReason::Held) ||
        s.protect > (v2 ? Protect::MeasuredRepeat : Protect::NotNeighbour))
      refuse("a sample row carries an unknown enum");
    if ((s.op == SampleOpKind::Hold) != (a.settings.followPerformance && a.decisions[i].hold)) refuse("a hold row does not match its decision");
    // A hold aliases the actual active end and copies its phase exactly, and once a row is held, every row to
    // the last one stays held.
    if (s.op == SampleOpKind::Hold) {
      if (s.index + 1 != activeEnd || s.phaseBits != a.samples.rows[activeEnd - 1].phaseBits)
        refuse("the hold rows do not alias the active end");
      holdStarted = true;
    } else {
      if (holdStarted) refuse("the hold rows do not run to the last row");
      if (s.op == SampleOpKind::Between) {
        // The referenced pair lies inside this row's own shot and its second donor is not cut away, exactly as
        // the staging refuses it (the Shots veto and the sampling adjacency).
        while (shot + 1 < a.shots.size() && i >= a.shots[shot].targetEnd) ++shot;
        const Shot& span = a.shots[shot];
        const Slot& slot = a.samples.slots[s.index];
        if (slot.lo < span.sourceBegin || slot.hi >= span.sourceEnd)
          refuse("a Between row names donors outside its own shot");
        if (a.samples.veto[slot.hi]) refuse("a Between row names a Source pair the analysis vetoed");
      }
    }
  }
  for (const Slot& s : a.samples.slots) {
    if (s.lo >= m || s.hi >= m || s.width == 0 || s.height == 0 ||
        s.bytes != static_cast<std::uint64_t>(s.width) * s.height * 16 || s.proof[0].index != s.lo || s.proof[1].index != s.hi)
      refuse("bad sample slot");
    if (s.hi != s.lo + 1 || a.donorNative[s.hi] - a.donorNative[s.lo] != 1) refuse("the slot names non-adjacent donors");
    if (s.proof[0].graph != a.donorFrames[s.lo] || s.proof[1].graph != a.donorFrames[s.hi] ||
        s.proof[0].native != a.donorNative[s.lo] || s.proof[1].native != a.donorNative[s.hi])
      refuse("the slot proofs do not match the donor table");
    bool oneShot = false;
    for (const Shot& span : a.shots)
      if (s.lo >= span.sourceBegin && s.hi < span.sourceEnd) oneShot = true;
    if (!oneShot) refuse("the slot names donors across a cut");
    double fraction = 0.0;
    std::memcpy(&fraction, &s.fractionBits, sizeof fraction);
    if (!std::isfinite(fraction) || fraction <= 0.0 || fraction >= 1.0) refuse("the slot has no interior fraction");
    if (s.alpha > Alpha::Premultiplied) refuse("the slot names an unknown alpha");
  }
  std::int64_t previous = -1;
  for (const DonorProof& d : a.samples.donors) {
    if (d.index >= m || d.graph != a.donorFrames[d.index] || d.native != a.donorNative[d.index] ||
        static_cast<std::int64_t>(d.index) <= previous)
      refuse("the donor proofs do not match the donor table");
    previous = d.index;
  }
  // Slots exist only with a complete, verified worker identity behind them.
  if (!a.samples.slots.empty()) {
    if (!a.samples.ready) refuse("the sample map names no worker");
    const RifeIdentity& r = *a.samples.ready;
    if (a.samples.backend == RifeBackend::Ffmpeg) {
      if (r.backend != "ffmpeg" || r.protocol != "rawvideo-yuv444p" || r.adapter != "minterpolate-v1")
        refuse("invalid FFmpeg sample identity");
      return;
    }
    if (r.protocol != kRifeProtocol || r.adapter != kRifeAdapter)
      refuse("the sample map names an unverified worker protocol");
    if (r.device.empty() || r.deviceName.empty() || r.python.empty() || r.torch.empty() ||
        r.backend != (a.settings.performance.sampling == Sampling::RifeCpu ? "cpu" : "cuda") ||
        !isHex64(r.sourceTreeSha256) || !isHex64(r.flownetSha256) || !isHex64(r.runtimeLockSha256) ||
        !isHex64(r.manifestSha256) || !isHex64(r.workerSha256))
      refuse("the sample map carries an incomplete worker identity");
  }
}

void checkWhole(const Analysis& a) {
  const auto n=a.recipes.size(), m=a.donorFrames.size();
  const auto& opt=a.settings.performance;
  if (!a.settings.followPerformance || a.sampled || opt.sampling!=Sampling::Whole ||
      !opt.anchors.empty() || opt.priority>Priority::Lips || n==0 || m==0 ||
      a.decisions.size()!=n || a.donorNative.size()!=m || a.shots.empty() || a.shots.size()>n ||
      !a.samples.rows.empty() || !a.samples.slots.empty() || !a.samples.donors.empty() || !a.samples.veto.empty())
    refuse("invalid Whole Follow record");
  const auto frame=[](std::int64_t f) {return f>=INT32_MIN && f<=INT32_MAX;};
  if (!frame(a.targetStart) || !frame(a.targetStart+static_cast<std::int64_t>(n)-1) ||
      !frame(a.donorFrames.front()) || (opt.holdAfter && !frame(*opt.holdAfter))) refuse("Follow frame overflow");
  for (std::size_t j=0;j<m;++j)
    if (!frame(a.donorFrames[j]) || a.donorFrames[j]!=a.donorFrames.front()+static_cast<std::int64_t>(j) ||
        a.donorNative[j]!=static_cast<std::int64_t>(j)) refuse("invalid evaluated Source position");
  for (const auto& shot:a.shots)
    if (shot.targetBegin>=shot.targetEnd || shot.targetEnd>n || shot.sourceBegin>=shot.sourceEnd ||
        shot.sourceEnd>m) refuse("invalid Follow shot bounds");
  if (opt.holdAfter) {
    const auto offset = *opt.holdAfter - a.targetStart;
    const auto& last = a.shots.back();
    if (offset < 0 || static_cast<std::uint64_t>(offset) < last.targetBegin ||
        static_cast<std::uint64_t>(offset) >= last.targetEnd)
      refuse("Follow hold outside final Target shot");
  }
  for (std::size_t i=0;i<n;++i) {
    const auto& d=a.decisions[i];
    const auto& r=a.recipes[i];
    if (!frame(r.targetFrame) || d.graph!=r.targetFrame || d.donor>=m || d.shot>=a.shots.size() ||
        d.native!=a.donorNative[d.donor] || d.frame!=a.donorFrames[d.donor] || d.status>RowStatus::Unresolved ||
        !std::isfinite(d.phase) || d.hold!=r.held || d.hold!=(opt.holdAfter && d.graph>*opt.holdAfter) ||
        r.donorIndex[1]!=d.donor || d.anchor || d.status==RowStatus::Manual)
      refuse("invalid Follow decision");
    if (d.hold && (i==0 || d.donor!=a.decisions[i-1].donor || d.shot!=a.decisions[i-1].shot ||
                   d.phase!=a.decisions[i-1].phase || d.status!=a.decisions[i-1].status))
      refuse("inconsistent Follow hold");
    const auto& shot=a.shots[d.shot];
    if (i<shot.targetBegin || i>=shot.targetEnd ||
        d.donor<shot.sourceBegin || d.donor>=shot.sourceEnd) refuse("Follow decision outside shot");
    for (auto channel:{d.patchChannel,d.landmarkChannel}) {
      for (auto j:{channel.fwdWinner,channel.fwdRunner}) if (j && *j>=m) refuse("invalid Forward rank");
      for (auto j:{channel.revWinner,channel.revRunner}) if (j && *j>=n) refuse("invalid Reverse rank");
    }
  }
  validate(a);
}
}  // namespace

AnalysisMode deriveAnalysis(const Settings& settings, bool maskConnected) {
  if (settings.analysisExplicit) return settings.analysis;
  if (settings.followPerformance) return settings.performance.priority == Priority::Lips ? AnalysisMode::Lips : AnalysisMode::Face;
  return maskConnected ? AnalysisMode::CustomMask : AnalysisMode::General;
}

namespace {
std::string headerOf(const Analysis& analysis) {
  if (analysis.recordVersion < 1 || analysis.recordVersion > 3) refuse("unknown analysis record version");
  return std::string(analysis.recordVersion == 3 ? kFormat3 : analysis.recordVersion == 2 ? kFormat2 : kFormat) + "\n";
}
}  // namespace

std::string serializeAnalysis(const Analysis& analysis) {
  Archive a;
  a.text = headerOf(analysis);
  Analysis copy = analysis;
  io(a, copy);
  return a.text;
}

std::string serializeWholeAnalysis(const Analysis& analysis) {
  checkWhole(analysis);
  Archive a;
  a.bounded=true;
  a.text=headerOf(analysis);
  Analysis copy=analysis;
  io(a,copy);
  return std::move(a.text);
}

enum class Parse : std::uint8_t { Any, Whole, FastOnly };

static bool parseRecord(const std::string& text, Analysis& out, std::string& error, bool bounded, Parse kind = Parse::Any) {
  try {
    const std::string head1 = std::string(kFormat) + "\n", head2 = std::string(kFormat2) + "\n", head3 = std::string(kFormat3) + "\n";
    const bool v3 = text.compare(0, head3.size(), head3) == 0;
    const bool v2 = v3 || text.compare(0, head2.size(), head2) == 0;  // v2 or v3: the canvas layout
    if (!v2 && text.compare(0, head1.size(), head1) != 0) refuse("unsupported analysis format");
    if (kind == Parse::FastOnly && !v2) refuse("unsupported analysis format");
    Archive a;
    a.bounded=bounded;
    a.writing = false;
    a.text = text;
    a.at = v3 ? head3.size() : v2 ? head2.size() : head1.size();
    Analysis parsed;
    parsed.recordVersion = v3 ? 3 : v2 ? 2 : 1;
    io(a, parsed);
    if (a.at != text.size()) refuse("trailing data");
    if (!v2) {
      // v1 carries no mode: derive it from the legacy fields, as a loaded legacy instance does.
      parsed.settings.analysis = deriveAnalysis(parsed.settings, parsed.settings.matchMask);
      parsed.settings.maskChannel = MaskChannel::Alpha;
      parsed.settings.analysisExplicit = false;
      parsed.timingRevision = 0;
    }
    if (kind == Parse::FastOnly && parsed.settings.followPerformance) refuse("a Follow record is not an evaluated-fast record");
    if (kind == Parse::Whole) checkWhole(parsed); else validate(parsed);
    out = std::move(parsed);
    return true;
  } catch (const std::exception& e) {
    error = std::string("Motion Align analysis record: ") + e.what();
    return false;
  }
}

bool parseAnalysis(const std::string& text, Analysis& out, std::string& error) {
  return parseRecord(text,out,error,false);
}
bool parseWholeAnalysis(const std::string& text, Analysis& out, std::string& error) {
  return parseRecord(text,out,error,true,Parse::Whole);
}
bool parseSampledAnalysis(const std::string& text, Analysis& out, std::string& error) {
  return parseRecord(text,out,error,true);
}
bool parseFastAnalysis(const std::string& text, Analysis& out, std::string& error) {
  return parseRecord(text,out,error,true,Parse::FastOnly);
}

namespace {
std::string boxText(const SupportBox& b) {
  return std::to_string(b.x0) + " " + std::to_string(b.y0) + " " + std::to_string(b.x1) + " " + std::to_string(b.y1);
}
std::string fingerprintText(const std::array<std::uint8_t, kFingerprintCells>& f) {
  std::string out;
  for (std::size_t i = 0; i < f.size(); ++i) out += (i ? "," : "") + std::to_string(static_cast<unsigned>(f[i]));
  return out;
}
std::string realText(double v) {
  char buf[32];
  std::snprintf(buf, sizeof buf, "%.4g", v);
  return buf;
}
}  // namespace

std::vector<std::string> formatRefineReports(const Analysis& analysis) {
  std::vector<std::string> lines;
  for (const RefineReport& r : analysis.refineReports) {
    std::string t = "shot " + std::to_string(r.shot + 1) + ": kT " + std::to_string(r.kT) + " kS " + std::to_string(r.kS) +
                    (r.reducedFromBudget ? " reduced" : "") + " gaps " + std::to_string(r.gapsAccepted) + " repeats " +
                    std::to_string(r.measuredRepeats) + " keptPrior " + std::to_string(r.keptPrior) + " absent " +
                    std::to_string(r.absentRows) + " maskAbsent " + std::to_string(r.maskAbsentRows);
    for (std::size_t k = 0; k < kReportRows; ++k) {
      t += " | row " + std::to_string(r.reportRow[k]) + " target [" + boxText(r.supportBoxes[k][0]) + "] donor [" +
           boxText(r.supportBoxes[k][1]) + "] mask [" + boxText(r.maskBoxes[k]) + "] fpT " + fingerprintText(r.fingerprints[k][0]) +
           " fpS " + fingerprintText(r.fingerprints[k][1]);
    }
    t += " | changes";
    for (const RowChange& c : r.changes)
      t += " " + std::to_string(c.row) + ":" + realText(c.prior) + ">" + realText(c.value) + "(m" + realText(c.margin) + ")";
    if (r.changes.empty()) t += " none";
    for (const PeopleRowAreas& p : r.peopleRows) {
      t += " | people row " + std::to_string(p.row) + " detected";
      for (const double v : p.detected) t += " " + realText(v);
      t += " kept";
      for (const double v : p.kept) t += " " + realText(v);
    }
    t += " | motionShare " + realText(r.motionShare);
    lines.push_back(std::move(t));
  }
  return lines;
}
}  // namespace shiftloom::ma::perf
