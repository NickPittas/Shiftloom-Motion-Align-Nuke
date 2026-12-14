#pragma once
#include <cstdint>
#include <cstddef>
#include <type_traits>

// Owned by the caller. Frame data is top-down linear RGBA, valid until release.
// All callbacks run synchronously on the entering thread and must not throw.
extern "C" {
struct SlFrame {
  const float* pixels;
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
  void* ctx;
  int64_t first, numerator, denominator;
  uint64_t revision, count;
  const uint64_t* requests;
  uint64_t length;
  uint32_t proxy;
  uint8_t engine, protect;
  uint8_t (*cancel)(void*);
  uint8_t (*progress)(void*, uint64_t, uint64_t);
  uint8_t (*read)(void*, uint64_t, SlFrame*);
  void (*release)(void*);
  uint8_t (*fits)(void*, uint32_t, uint32_t, uint64_t);
  uint8_t (*mark)(void*, uint8_t, uint64_t);
  uint8_t (*run)(void*, const SlRun*);
  uint8_t (*prepare)(void*);
  uint8_t (*interpolate)(void*, const float*, const float*, uint32_t, uint32_t, uint64_t, double);
  uint8_t (*result)(void*, uint64_t, SlFrame*);
  uint8_t (*stage)(void*, uint64_t, uint64_t, uint64_t, const SlFrame*, float, float);
  uint8_t (*blocked)(void*, uint64_t, uint64_t, const uint8_t*, uint64_t);
  uint8_t (*close)(void*);
};
uint8_t sl_fr_analyse_v1(const SlRepair*, uint8_t*, uint64_t);
uint8_t sl_fr_generate_v1(const SlRepair*, uint8_t*, uint64_t);
}
static_assert(std::is_standard_layout_v<SlRepair> && sizeof(SlRepair)==184 && offsetof(SlRepair,cancel)==80);
static_assert(sizeof(SlFrame)==56 && offsetof(SlFrame,alpha)==48);
static_assert(sizeof(SlRun)==48 && offsetof(SlRun,review)==44);
