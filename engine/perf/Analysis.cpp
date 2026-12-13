#include "engine/perf/Analysis.h"

#include <cstring>
#include <type_traits>

namespace shiftloom::ma::perf {
namespace {

const char* const kFormat = "shiftloom.motion_alignment.performance v1";
constexpr std::size_t kMaxItems = 1u << 20;

// One field list serves both directions: every value is a space-terminated unsigned token, strings are length-prefixed.
struct Archive {
  bool writing = true;
  std::string text;
  std::size_t at = 0;

  void word(std::uint64_t& v) {
    if (writing) {
      text += std::to_string(v);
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
    a.text += s;
  } else {
    if (n > a.text.size() - a.at) refuse("truncated record");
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
  if (!a.settings.followPerformance) {
    if (!a.decisions.empty() || !a.shots.empty() || a.sampled) refuse("unexpected performance data");
    return;
  }
  if (a.donorNative.size() != m || a.decisions.size() != n) refuse("incomplete performance data");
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
    const Decision& d = a.decisions[i];
    if (r.method != 0) refuse("a performance recipe is not direct");
    if (d.donor >= m || d.shot >= a.shots.size() || r.donorIndex[0] != d.donor) refuse("decision out of range");
    if (d.hold && (!a.settings.performance.holdAfter || d.graph <= *a.settings.performance.holdAfter)) refuse("bad hold row");
  }
  const bool fractional = a.settings.performance.sampling != Sampling::Whole;
  if (a.sampled != fractional) refuse("the sample map does not match the settings");
  if (!a.sampled) return;
  if (a.samples.rows.size() != n || a.samples.veto.size() != m) refuse("the sample map is incomplete");
  for (const SampledRow& s : a.samples.rows) {
    const std::size_t limit = s.op == SampleOpKind::Direct ? m : s.op == SampleOpKind::Between ? a.samples.slots.size() : n;
    if (s.op > SampleOpKind::Hold || s.index >= limit) refuse("sample row out of range");
  }
  for (const Slot& s : a.samples.slots)
    if (s.lo >= m || s.hi >= m || s.width == 0 || s.height == 0 ||
        s.bytes != static_cast<std::uint64_t>(s.width) * s.height * 16 || s.proof[0].index != s.lo || s.proof[1].index != s.hi)
      refuse("bad sample slot");
  if (!a.samples.slots.empty() && !a.samples.ready) refuse("the sample map names no worker");
}

}  // namespace

std::string serializeAnalysis(const Analysis& analysis) {
  Archive a;
  a.text = std::string(kFormat) + "\n";
  Analysis copy = analysis;
  io(a, copy);
  return a.text;
}

bool parseAnalysis(const std::string& text, Analysis& out, std::string& error) {
  try {
    const std::string head = std::string(kFormat) + "\n";
    if (text.compare(0, head.size(), head) != 0) refuse("unsupported analysis format");
    Archive a;
    a.writing = false;
    a.text = text;
    a.at = head.size();
    Analysis parsed;
    io(a, parsed);
    if (a.at != text.size()) refuse("trailing data");
    validate(parsed);
    out = std::move(parsed);
    return true;
  } catch (const std::exception& e) {
    error = std::string("Motion Align analysis record: ") + e.what();
    return false;
  }
}

}  // namespace shiftloom::ma::perf
