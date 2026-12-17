#include "engine/perf/Follow.h"
#include <algorithm>
#include <cstring>

namespace shiftloom::ma::perf {
Follow::Follow(const Inputs &in, const Timeline &t, const Timeline &s,
               const CancelFn &c)
    : cancel(c) {
  job.version = 1;
  job.size = sizeof job;
  job.ctx = this;
  job.poll = poll;
  job.emitRow = receive;
  job.n = in.targetCount;
  job.m = in.coverage.frames.size();

  job.start = t.start;
  job.x = t.originX;
  job.y = t.originY;
  job.tw = t.formatWidth;
  job.th = t.formatHeight;
  job.sw = s.formatWidth;
  job.sh = s.formatHeight;
  job.tn = t.fps.num;
  job.td = t.fps.den;
  job.sn = in.coverage.rate.num;
  job.sd = in.coverage.rate.den;
  job.held = in.coverage.held;
  job.absent = in.coverage.absent;
  job.repeats = in.coverage.repeats;
  job.mask = in.mask;
  auto begin = job;
  begin.frames = in.coverage.frames.data();
  check(sl_follow_begin_v1(&begin, &state, error, sizeof error));
}
Follow::~Follow() { sl_follow_destroy_v1(state); }
void Follow::check(uint8_t status) {
  if (failure)
    std::rethrow_exception(failure);
  if (status == SlCancelled)
    cancelledError();
  if (status == SlInput)
    refuse(reinterpret_cast<const char *>(error));
  if (status)
    broke(reinterpret_cast<const char *>(error));
}
uint8_t Follow::poll(void *ctx, float f) noexcept {
  auto &owner = *static_cast<Follow *>(ctx);
  if (owner.failure)
    return 1;
  try {
    checkCancel(owner.cancel);
    if (f >= 0 && owner.progress)
      owner.progress(f);
    return 0;
  } catch (...) {
    owner.failure = std::current_exception();
    return 1;
  }
}
void Follow::push(const FaceKey &key, size_t index, const Measurement *value,
                  const std::vector<float> *mask) {
  SlMeasure m{};
  m.graph = key.graph;
  m.seq = key.seq;
  m.index = index;
  m.stream = static_cast<uint8_t>(key.stream);
  SlFace faces[2]{};
  if (value) {
    m.available = 1;
    m.width = value->width;
    m.height = value->height;
    const uint64_t pixels = uint64_t(m.width) * m.height;
    if (m.width != (m.stream ? job.sw : job.tw) ||
        m.height != (m.stream ? job.sh : job.th) || !pixels || pixels > 16777216 || value->rgb.size() != 3 * pixels ||
        value->valid.size() != pixels || value->faces.size() > 2 ||
        (mask && mask->size() != pixels))
      refuse("invalid face measurement dimensions");
    m.rgb = value->rgb.data();
    m.rgbSize = value->rgb.size();
    m.valid = value->valid.data();
    m.validSize = value->valid.size();
    if (mask) {
      m.mask = mask->data();
      m.maskSize = mask->size();
    }
    m.faces = faces;
    for (const auto &face : value->faces) {
      if (face.xyz.size() != 478 || face.scores.size() != 52)
        refuse("incomplete face observation");
      auto &f = faces[m.faceCount++];
      std::memcpy(f.xyz, face.xyz.data(), sizeof f.xyz);
      std::memcpy(f.matrix, face.matrix.data(), sizeof f.matrix);
      size_t i = 0;
      for (const auto &[name, v] : face.scores) {
        if (name.empty() || name.size() > 128)
          refuse("invalid expression name");
        f.scores[i++] = {reinterpret_cast<const uint8_t *>(name.data()),
                         name.size(), v};
      }
    }
  }
  check(sl_follow_push_v1(&job, state, &m, error, sizeof error));
}
namespace {
double decode(uint64_t bits) {
  double value;
  std::memcpy(&value, &bits, sizeof value);
  return value;
}
Channel decode(const SlChannel &c) {
  Channel o;
  if (c.present[0])
    o.fwdWinner = c.indices[0];
  if (c.present[1])
    o.fwdRunner = c.indices[1];
  if (c.present[2])
    o.revWinner = c.indices[2];
  if (c.present[3])
    o.revRunner = c.indices[3];
  if (c.present[4])
    o.gapFwd = c.gaps[0];
  if (c.present[5])
    o.gapRev = c.gaps[1];
  return o;
}
} // namespace
uint8_t Follow::receive(void *ctx, const SlDecision *p) noexcept {
  auto &o = *static_cast<Follow *>(ctx);
  if (o.failure)
    return 1;
  try {
    if (!p || !o.decisions || !o.samples)
      broke("unexpected Follow result");
    const auto &r = *p;
    if (o.decisions->size() >= o.job.n ||
        r.graph != o.job.start + static_cast<int64_t>(o.decisions->size()) ||
        r.shot >= o.job.shotCount || r.donor >= o.job.m || r.status > 3 ||
        r.kind > 2 || r.reason > 8 || r.protect > 6 ||
        r.anchor > 1 || r.conflict > 1 || r.cadence > 1 || r.clamped > 1 ||
        r.hold > 1 || r.constrained > 1 || (r.reason == 6) != (r.protect != 0) ||
        (r.sampled && (r.kind == 2 ? r.a >= o.decisions->size()
                                  : r.a >= o.job.m)) ||
        (r.kind == 1 && (r.b >= o.job.m || r.b != r.a + 1)) ||
        r.sampled != (o.job.sampling != 0))
      broke("invalid Follow result");
    Decision d;
    d.graph = r.graph;
    d.native = r.native;
    d.frame = r.frame;
    d.phase = decode(r.phase);
    d.shot = r.shot;
    d.donor = r.donor;
    if (r.present[0])
      d.patch = r.patch;
    if (r.present[1])
      d.landmark = r.landmark;
    if (r.present[2]) {
      auto &offsets = d.offsets.emplace();
      for (int i = 0; i < 4; i++)
        if (r.present[3 + i])
          offsets[i] = std::array<float, 2>{r.offsets[i][0], r.offsets[i][1]};
    }
    std::copy_n(r.support, 4, d.support.begin());
    d.flags = r.flags;
    d.patchChannel = decode(r.channels[0]);
    d.landmarkChannel = decode(r.channels[1]);
    d.status = static_cast<RowStatus>(r.status);
    d.anchor = r.anchor;
    d.conflict = r.conflict;
    d.cadence = r.cadence;
    d.clamped = r.clamped;
    d.hold = r.hold;
    o.decisions->push_back(d);
    if (r.sampled)
      o.samples->push_back(
          {decode(r.samplePhase),
           r.shot,
           {static_cast<SampleOpKind>(r.kind), r.a, r.b, decode(r.fraction)},
           static_cast<SampleReason>(r.reason),
           static_cast<Protect>(r.protect),
           r.constrained != 0});
    return 0;
  } catch (...) {
    o.failure = std::current_exception();
    return 1;
  }
}
void Follow::solve(const Inputs &in, const PerformanceOptions &opt,
                   std::vector<Decision> &d, std::vector<ResolvedSample> &s,
                   const std::function<void(float)> &cb) {
  if (in.coverage.frames.size() != job.m || in.coverage.native.size() != job.m ||
      in.targetAdjacent.size() != job.n || in.sourceVeto.size() != job.m ||
      opt.anchors.size() > job.n || in.shots.size() > job.n)
    refuse("invalid Follow table");
  std::vector<int64_t> pins;
  for (auto &a : opt.anchors)
    pins.insert(pins.end(), {a.target, a.source});
  std::vector<uint32_t> spans;
  for (auto &shot : in.shots)
    spans.insert(spans.end(), {shot.targetBegin, shot.targetEnd,
                               shot.sourceBegin, shot.sourceEnd});
  auto call = job;
  call.frames = in.coverage.frames.data();
  call.native = in.coverage.native.data();
  struct Reset {
    Follow &owner;
    ~Reset() {
      owner.progress = {};
      owner.decisions = nullptr;
      owner.samples = nullptr;
    }
  } reset{*this};
  call.shots = spans.data();
  job.shotCount = call.shotCount = in.shots.size();
  call.pins = pins.data();
  call.pinCount = opt.anchors.size();
  call.adjacent = in.targetAdjacent.data();
  call.veto = in.sourceVeto.data();
  call.priority = static_cast<uint8_t>(opt.priority);
  // Both GPU and draft interpolation request the same fractional timing map.
  job.sampling = call.sampling = static_cast<uint8_t>((opt.sampling == Sampling::Ffmpeg || opt.sampling == Sampling::Gimm || opt.sampling == Sampling::Bim) ? Sampling::RifeCuda : opt.sampling);
  call.hasHold = opt.holdAfter.has_value();
  call.hold = opt.holdAfter.value_or(0);
  decisions = &d;
  samples = &s;
  progress = cb;
  check(sl_follow_solve_v1(&call, state, error, sizeof error));
  if (d.size() != job.n || s.size() != (job.sampling ? job.n : 0))
    broke("incomplete Follow result");
}
} // namespace shiftloom::ma::perf
