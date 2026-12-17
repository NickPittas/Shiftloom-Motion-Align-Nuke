#pragma once
#include <cstddef>
#include <cstdint>
#include <type_traits>

// Nonzero return codes from the exported functions. Callback codes are private
// to their individual protocols. The caller's first exception takes precedence.
enum SlFailure : uint8_t { SlInput = 1, SlCancelled, SlEngine, SlSink };

// Owned by the caller. Frame data is top-down linear RGBA, valid until release.
// All callbacks run synchronously on the entering thread and must not throw.
extern "C" {
struct SlFrame {
  const float *pixels;
  uint64_t count;
  int64_t x, y;
  uint32_t width, height, formatW, formatH;
  uint8_t alpha;
};
struct SlRun {
  uint64_t anchor, start, end, next, retained;
  float confidence;
  uint8_t review, fits, admitted;
};
struct SlRepair {
  uint32_t version, size;
  void *ctx;
  int64_t first, numerator, denominator;
  uint64_t revision, count;
  const uint64_t *requests;
  uint64_t length;
  uint32_t proxy;
  uint8_t engine, protect;
  uint8_t (*cancel)(void *);
  uint8_t (*progress)(void *, uint64_t, uint64_t);
  uint8_t (*read)(void *, uint64_t, SlFrame *);
  void (*release)(void *);
  uint8_t (*fits)(void *, uint32_t, uint32_t, uint64_t);
  uint8_t (*mark)(void *, uint8_t, uint64_t);
  uint8_t (*run)(void *, const SlRun *);
  uint8_t (*prepare)(void *);
  uint8_t (*interpolate)(void *, const float *, const float *, uint32_t,
                         uint32_t, uint64_t, double);
  uint8_t (*result)(void *, uint64_t, SlFrame *);
  uint8_t (*stage)(void *, uint64_t, uint64_t, uint64_t, const SlFrame *, float,
                   float);
  uint8_t (*blocked)(void *, uint64_t, uint64_t, const uint8_t *, uint64_t);
  uint8_t (*close)(void *);
};
uint8_t sl_fr_analyse_v1(const SlRepair *, uint8_t *, uint64_t);
uint8_t sl_fr_generate_v1(const SlRepair *, uint8_t *, uint64_t);
}
static_assert(std::is_standard_layout_v<SlRepair> && sizeof(SlRepair) == 184 &&
              offsetof(SlRepair, cancel) == 80);
static_assert(sizeof(SlFrame) == 56 && offsetof(SlFrame, alpha) == 48);
static_assert(sizeof(SlRun) == 48 && offsetof(SlRun, review) == 44);

extern "C" {
struct SlScore {
  const uint8_t *name;
  uint64_t length;
  float value;
};
struct SlFace {
  float xyz[478][3], matrix[4][4];
  SlScore scores[52];
};
struct SlMeasure {
  int64_t graph;
  uint64_t seq, index;
  const uint8_t *rgb, *valid;
  const float *mask;
  const SlFace *faces;
  uint64_t rgbSize, validSize, maskSize, faceCount;
  uint32_t width, height;
  uint8_t stream, available;
};
struct SlChannel {
  uint32_t indices[4];
  float gaps[2];
  uint8_t present[6];
};
struct SlDecision {
  int64_t graph, native, frame;
  uint64_t phase, samplePhase, fraction;
  uint32_t shot, donor, a, b;
  float patch, landmark, offsets[4][2], support[4];
  SlChannel channels[2];
  uint16_t flags;
  uint8_t present[7], status, anchor, conflict, cadence, clamped, hold, sampled,
      kind, reason, protect, constrained;
};
struct SlFollow {
  uint32_t version, size;
  void *ctx;
  uint8_t (*poll)(void *, float);
  uint8_t (*emitRow)(void *, const SlDecision *);
  uint64_t n, m, shotCount, pinCount;
  int64_t start, x, y, tn, td, sn, sd, hold;
  const int64_t *frames, *native, *pins;
  const uint32_t *shots;
  const uint8_t *adjacent, *veto;
  uint32_t tw, th, sw, sh, held, absent, repeats;
  uint8_t mask, priority, sampling, hasHold;
};
uint8_t sl_follow_begin_v1(const SlFollow *, void **, uint8_t *, uint64_t);
uint8_t sl_follow_push_v1(const SlFollow *, void *, const SlMeasure *,
                          uint8_t *, uint64_t);
uint8_t sl_follow_solve_v1(const SlFollow *, void *, uint8_t *, uint64_t);
void sl_follow_destroy_v1(void *);
}
static_assert(sizeof(SlFollow) == 208 && sizeof(SlMeasure) == 104 &&
              sizeof(SlDecision) == 208);

static_assert(std::is_standard_layout_v<SlFollow> && offsetof(SlFollow,frames)==128 &&
              offsetof(SlFollow,mask)==204 && offsetof(SlMeasure,stream)==96 &&
              offsetof(SlDecision,channels)==120 && offsetof(SlDecision,present)==186 &&
              sizeof(SlScore)==24 && sizeof(SlFace)==7048);
