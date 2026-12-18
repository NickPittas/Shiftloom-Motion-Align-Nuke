#include "engine/perf/Reuse.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace shiftloom::ma::perf {
namespace {

constexpr const char* kKeyHeader = "slma-timing-key-1";

void put(std::string& t, const char* name, const std::string& v) {
  t += name;
  t += '=';
  t += v;
  t += '\n';
}
void put(std::string& t, const char* name, std::int64_t v) { put(t, name, std::to_string(v)); }
void put(std::string& t, const char* name, std::uint64_t v) { put(t, name, std::to_string(v)); }
std::string bits(double v) {
  if (v == 0) v = 0;  // -0 and +0 are one value
  std::uint64_t b = 0;
  std::memcpy(&b, &v, sizeof b);
  char s[17];
  std::snprintf(s, sizeof s, "%016llx", static_cast<unsigned long long>(b));
  return s;
}
// Opaque text: byte length, colon, bytes.
std::string text(const std::string& s) { return std::to_string(s.size()) + ":" + s; }
void putList(std::string& t, const char* name, const std::vector<std::string>& v) {
  std::string s = std::to_string(v.size());
  for (const std::string& e : v) s += "," + text(e);
  put(t, name, s);
}
std::string rate(const Rate& r) { return std::to_string(r.num) + "/" + std::to_string(r.den); }
std::string placement(const Placement& p) {
  std::string s = bits(p.m.a) + " " + bits(p.m.b) + " " + bits(p.m.c) + " " + bits(p.m.d) + " " + bits(p.m.tx) + " " + bits(p.m.ty) +
                  " clip" + std::to_string(p.clip.n);
  const std::size_t n = std::min<std::size_t>(p.clip.n, 8);
  for (std::size_t i = 0; i < n; ++i) s += " " + bits(p.clip.x[i]) + " " + bits(p.clip.y[i]);
  return s;
}
void putPlacements(std::string& t, const char* name, const std::vector<Placement>& v) {
  put(t, name, static_cast<std::uint64_t>(v.size()));
  for (const Placement& p : v) put(t, "p", placement(p));
}

AnalysisMode effectiveMode(const Settings& s) { return s.analysisExplicit ? s.analysis : deriveAnalysis(s, s.matchMask); }
bool followMode(AnalysisMode m) { return m == AnalysisMode::Face || m == AnalysisMode::Lips; }

}  // namespace

std::string timingKey(const Analysis& a, const TimingKeyInputs& in) {
  const Settings& s = a.settings;
  const AnalysisMode mode = effectiveMode(s);
  std::string t;
  put(t, "key", std::string(kKeyHeader));
  put(t, "mode", static_cast<std::uint64_t>(mode));
  put(t, "explicit", std::string(s.analysisExplicit ? "1" : "0"));
  put(t, "maskInput", std::string(s.matchMask ? "1" : "0"));
  if (mode == AnalysisMode::CustomMask) put(t, "maskChannel", static_cast<std::uint64_t>(s.maskChannel));
  put(t, "maskBound", std::string(a.maskBinding.present ? "1" : "0"));
  put(t, "maskLayer", a.maskBinding.layerId);
  put(t, "maskStage", static_cast<std::int64_t>(a.maskBinding.stage));
  put(t, "maskRows", static_cast<std::uint64_t>(a.maskRows.size()));
  for (const MaskRow& r : a.maskRows) put(t, "m", r.present ? "1:" + r.planeSha256 : std::string("0"));
  putList(t, "legacyMask", in.legacyMaskDigests);
  putList(t, "targetDigests", in.targetRowDigests);
  putList(t, "donorDigests", in.donorDigests);
  put(t, "targetStart", a.targetStart);
  put(t, "targetRows", static_cast<std::uint64_t>(a.recipes.size()));
  put(t, "targetRate", rate(a.targetFps));
  put(t, "sourceRate", rate(a.sourceRate));
  std::string donors = std::to_string(a.donorFrames.size());
  for (const std::int64_t f : a.donorFrames) donors += "," + std::to_string(f);
  put(t, "donorFrames", donors);
  donors = std::to_string(a.donorNative.size());
  for (const std::int64_t f : a.donorNative) donors += "," + std::to_string(f);
  put(t, "donorNative", donors);
  put(t, "targetFormat", std::to_string(a.targetWidth) + "x" + std::to_string(a.targetHeight));
  put(t, "sourceFormat", std::to_string(a.sourceWidth) + "x" + std::to_string(a.sourceHeight));
  put(t, "canvas", std::to_string(a.canvas.width) + "x" + std::to_string(a.canvas.height) + " par " + rate(a.canvas.par) +
                       " tick " + rate(a.canvas.tick) + " origin " + std::to_string(a.canvas.origin));
  putPlacements(t, "canvasTarget", a.canvas.target);
  putPlacements(t, "canvasSource", a.canvas.source);
  putPlacements(t, "canvasMask", a.canvas.mask);
  putPlacements(t, "canvasSourceNominal", a.canvas.sourceNominal);
  put(t, "colour", text(in.colourIdentity));
  put(t, "view", text(in.view));
  put(t, "detectCuts", std::string(s.detectCuts ? "1" : "0"));
  {  // Manual matches steer every mode's timing (C4): always hashed, normalised.
    std::vector<Anchor> pins = s.performance.anchors;
    std::sort(pins.begin(), pins.end(), [](const Anchor& x, const Anchor& y) { return x.target != y.target ? x.target < y.target : x.source < y.source; });
    pins.erase(std::unique(pins.begin(), pins.end(), [](const Anchor& x, const Anchor& y) { return x.target == y.target && x.source == y.source; }), pins.end());
    std::string p = std::to_string(pins.size());
    for (const Anchor& x : pins) p += "," + std::to_string(x.target) + ">" + std::to_string(x.source);
    put(t, "pins", p);
  }
  if (s.followPerformance) {  // Face/Lips timing options; Fast modes ignore them
    put(t, "hold", s.performance.holdAfter ? std::to_string(*s.performance.holdAfter) : std::string("none"));
    put(t, "priority", static_cast<std::uint64_t>(s.performance.priority));
    if (followMode(mode) && s.performance.sampling != Sampling::Whole)
      put(t, "rustGroup", std::string(s.performance.sampling == Sampling::RifeCpu ? "cpu" : "cuda"));
  }
  if (s.lineUp) put(t, "lineUp", std::string("1"));  // two-pass records only; older keys keep their text
  put(t, "pose", mode == AnalysisMode::People || s.lineUp ? a.poseModelSha256 : std::string());
  put(t, "timingRevision", static_cast<std::uint64_t>(a.timingRevision));
  return sha256Hex(t.data(), t.size());
}

bool canReuseTiming(const Analysis& saved, const std::string& currentKey, Sampling requested, bool nukeHost) {
  if (requested == Sampling::Whole || !saved.sampled || saved.recordVersion != 2) return false;
  if (currentKey.size() != 64 || saved.timingKeySha256 != currentKey) return false;
  const AnalysisMode mode = effectiveMode(saved.settings);
  if (!followMode(mode)) return true;  // Fast modes: timing is backend-independent
  if (nukeHost) return false;          // D5: Nuke Face/Lips engine switch is a fresh solve
  const auto cuda = [](RifeBackend b) { return b == RifeBackend::Cuda || b == RifeBackend::Ffmpeg || b == RifeBackend::Gimm || b == RifeBackend::Bim; };
  return cuda(saved.samples.backend) == cuda(sampleBackend(requested));
}

std::vector<ResolvedSample> rebuildResolved(const Analysis& saved) {
  if (!saved.sampled || saved.recordVersion != 2) refuse("the saved timing is not a sampled v2 record");
  const std::vector<SampledRow>& rows = saved.samples.rows;
  if (rows.size() != saved.recipes.size()) refuse("the saved sample rows do not match the Target rows");
  std::vector<ResolvedSample> out(rows.size());
  for (std::size_t i = 0; i < rows.size(); ++i) {
    const SampledRow& r = rows[i];
    ResolvedSample& o = out[i];
    std::memcpy(&o.phase, &r.phaseBits, sizeof o.phase);
    o.reason = r.reason;
    o.protect = r.protect;
    o.constrained = r.constrained;
    for (std::size_t j = 0; j < saved.shots.size(); ++j)
      if (i >= saved.shots[j].targetBegin && i < saved.shots[j].targetEnd) o.shot = static_cast<std::uint32_t>(j);
    o.op.kind = r.op;
    switch (r.op) {
      case SampleOpKind::Direct:
        o.op.a = r.index;
        break;
      case SampleOpKind::Between: {
        if (r.index >= saved.samples.slots.size()) refuse("the saved sample map is damaged");
        const Slot& slot = saved.samples.slots[r.index];
        o.op.a = slot.lo;
        o.op.b = slot.hi;
        std::memcpy(&o.op.fraction, &slot.fractionBits, sizeof o.op.fraction);
        break;
      }
      case SampleOpKind::Hold:
        if (r.index >= rows.size() || rows[r.index].op == SampleOpKind::Hold) refuse("the saved sample map is damaged");
        o.op.a = r.index;  // the saved active row, kept apart from the donor its sample uses
        break;
    }
  }
  return out;
}

SamplesData restage(const Inputs& inputs, const Analysis& saved, RifeBackend backend, const RifeFactory& factory,
                    FrameReader& reader, InputIdentity& identity, SlotStore& store, const CancelFn& cancelled,
                    const std::function<void(float)>& progress) {
  const std::vector<ResolvedSample> resolved = rebuildResolved(saved);
  if (inputs.coverage.frames != saved.donorFrames ||
      (!saved.donorNative.empty() && inputs.coverage.native != saved.donorNative) ||
      saved.samples.veto.size() != saved.donorFrames.size())
    refuse("the Source donors differ from the saved timing");
  Inputs staged;
  staged.coverage = inputs.coverage;
  staged.targetStart = saved.targetStart;
  staged.targetCount = saved.recipes.size();
  staged.targetFps = saved.targetFps;
  staged.sourceVeto = saved.samples.veto;
  return stageSamples(staged, resolved, backend, factory, reader, identity, store, cancelled, progress);
}

}  // namespace shiftloom::ma::perf
