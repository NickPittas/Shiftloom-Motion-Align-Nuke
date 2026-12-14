#include "engine/perf/Analysis.h"

#include <cmath>
#include <cstring>
#include <type_traits>

namespace shiftloom::ma::perf {
namespace {

const char* const kFormat = "shiftloom.motion_alignment.performance v1";
constexpr std::size_t kMaxItems = 1u << 20;

// One field list serves both directions: every value is a space-terminated unsigned token, strings are length-prefixed.
struct Archive {
  bool bounded = false;
  std::size_t remaining = 16u << 20;
  void charge(std::uint64_t n, std::size_t bytes) {
    if (!bounded) return;
    if (n > 4096 || n > remaining / bytes) refuse("Follow container limit exceeded");
    remaining -= n * bytes;
  }
  void room(std::size_t n) const {
    if (bounded && n > (8u << 20) - text.size()) refuse("Follow record exceeds 8 MiB");
  }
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
void io(Archive& a, Analysis& v) {
  all(a, v.settings, v.targetStart, v.targetFps, v.sourceRate, v.targetWidth, v.targetHeight, v.sourceWidth, v.sourceHeight,
      v.originX, v.originY, v.donorFrames, v.donorNative, v.recipes, v.shots, v.decisions, v.sampled, v.samples);
}

// The shipped digest function writes lowercase hex; a ready identity carries only these.
bool isHex64(const std::string& s) {
  if (s.size() != 64) return false;
  for (const char c : s)
    if ((c < '0' || c > '9') && (c < 'a' || c > 'f')) return false;
  return true;
}

void validate(const Analysis& a) {
  const std::size_t n = a.recipes.size(), m = a.donorFrames.size();
  if (n == 0 || m == 0) refuse("empty analysis");
  if (!a.targetWidth || !a.targetHeight || !a.sourceWidth || !a.sourceHeight) refuse("bad format");
  for (std::size_t i = 1; i < m; ++i)
    if (a.donorFrames[i] <= a.donorFrames[i - 1]) refuse("the donor table is not ascending");
  for (std::size_t i = 0; i < n; ++i) {
    const Recipe& r = a.recipes[i];
    if (r.targetFrame != a.targetStart + static_cast<std::int64_t>(i)) refuse("recipes are out of order");
    if (r.method > 2 || r.donorIndex[0] >= m || r.donorIndex[1] >= m) refuse("recipe donor out of range");
  }
  if (!a.settings.followPerformance && !a.sampled) {
    if (!a.decisions.empty() || !a.shots.empty() || a.sampled) refuse("unexpected performance data");
    return;
  }
  if (a.donorNative.size() != m || a.decisions.size() != (a.settings.followPerformance ? n : 0)) refuse("incomplete performance data");
  for (std::size_t i = 1; i < m; ++i)
    if (a.donorNative[i] <= a.donorNative[i - 1]) refuse("the donor natives are not ascending");
  std::uint32_t row = 0, column = 0;
  for (const Shot& s : a.shots) {
    if (s.targetBegin != row || s.targetEnd < s.targetBegin || s.sourceBegin != column || s.sourceEnd < s.sourceBegin)
      refuse("the shots do not partition the rows");
    row = s.targetEnd;
    column = s.sourceEnd;
  }
  if (row != n || column != m) refuse("the shots do not cover the rows");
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
  if (a.settings.performance.sampling > Sampling::RifeCuda) refuse("the sampling method is unknown");
  const bool fractional = a.settings.performance.sampling != Sampling::Whole;
  if (a.sampled != fractional) refuse("the sample map does not match the settings");
  if (!a.sampled) return;
  if (a.samples.rows.size() != n || a.samples.veto.size() != m) refuse("the sample map is incomplete");
  if (a.samples.backend != RifeBackend::Cpu && a.samples.backend != RifeBackend::Cuda)
    refuse("the sample map names an unknown backend");
  // Every fractional sample map must name the backend its sampling method runs on, slot-bearing maps included;
  // the ready-worker backend of slot-bearing records is still verified below.
  if (a.settings.performance.sampling == Sampling::RifeCuda) {
    if (a.samples.backend != RifeBackend::Cuda) refuse("the sample map backend does not match RifeCuda sampling");
  } else if (a.samples.backend != RifeBackend::Cpu) {
    refuse("the sample map backend does not match RifeCpu sampling");
  }
  std::size_t shot = 0;  // the shot holding the current row; the shots partition the rows in order
  bool holdStarted = false;
  for (std::size_t i = 0; i < n; ++i) {
    const SampledRow& s = a.samples.rows[i];
    const std::size_t limit = s.op == SampleOpKind::Direct ? m : s.op == SampleOpKind::Between ? a.samples.slots.size() : n;
    if (s.op > SampleOpKind::Hold || s.index >= limit) refuse("sample row out of range");
    if (s.reason > SampleReason::Held || s.protect > Protect::NotNeighbour) refuse("a sample row carries an unknown enum");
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
    if (s.alpha > Alpha::Straight) refuse("the slot names an unknown alpha");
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
    if (r.protocol != kRifeProtocol || r.adapter != kRifeAdapter)
      refuse("the sample map names an unverified worker protocol");
    if (r.device.empty() || r.deviceName.empty() || r.python.empty() || r.torch.empty() ||
        r.backend != (a.settings.performance.sampling == Sampling::RifeCuda ? "cuda" : "cpu") ||
        !isHex64(r.sourceTreeSha256) || !isHex64(r.flownetSha256) || !isHex64(r.runtimeLockSha256) ||
        !isHex64(r.manifestSha256) || !isHex64(r.workerSha256))
      refuse("the sample map carries an incomplete worker identity");
  }
}

void checkWhole(const Analysis& a) {
  const auto n=a.recipes.size(), m=a.donorFrames.size();
  const auto& opt=a.settings.performance;
  if (!a.settings.followPerformance || a.sampled || opt.sampling!=Sampling::Whole ||
      !opt.anchors.empty() || opt.priority>Priority::Lips || n==0 || m==0 || n>4096 || m>4096 ||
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

std::string serializeAnalysis(const Analysis& analysis) {
  Archive a;
  a.text = std::string(kFormat) + "\n";
  Analysis copy = analysis;
  io(a, copy);
  return a.text;
}

std::string serializeWholeAnalysis(const Analysis& analysis) {
  checkWhole(analysis);
  Archive a;
  a.bounded=true;
  a.text=std::string(kFormat)+"\n";
  Analysis copy=analysis;
  io(a,copy);
  return std::move(a.text);
}

static bool parseRecord(const std::string& text, Analysis& out, std::string& error, bool bounded, bool wholeOnly = false) {
  try {
    const std::string head = std::string(kFormat) + "\n";
    if (text.compare(0, head.size(), head) != 0) refuse("unsupported analysis format");
    Archive a;
    a.bounded=bounded;
    if (bounded && text.size()>(8u<<20)) refuse("oversized Follow record");
    a.writing = false;
    a.text = text;
    a.at = head.size();
    Analysis parsed;
    io(a, parsed);
    if (a.at != text.size()) refuse("trailing data");
    if (wholeOnly) checkWhole(parsed); else validate(parsed);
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
  return parseRecord(text,out,error,true,true);
}
bool parseSampledAnalysis(const std::string& text, Analysis& out, std::string& error) {
  return parseRecord(text,out,error,true);
}
}  // namespace shiftloom::ma::perf
