// Port of src/comp/motion_align/sampling.rs: the unique fractional samples of one analysis, synthesized once.
// engine/perf holds NO RIFE worker: the host binds RifeFactory to the shared strict client (engine/framerepair, T11).
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "engine/perf/Coverage.h"
#include "engine/perf/Timing.h"

namespace shiftloom::ma::perf {

enum class RifeBackend : std::uint8_t { Cpu = 1, Cuda = 2, Ffmpeg = 3, Gimm = 4, Bim = 5 };

inline RifeBackend sampleBackend(Sampling mode) {
  if (mode == Sampling::Ffmpeg) return RifeBackend::Ffmpeg;
  if (mode == Sampling::Gimm) return RifeBackend::Gimm;
  if (mode == Sampling::Bim) return RifeBackend::Bim;
  return mode == Sampling::RifeCuda ? RifeBackend::Cuda : RifeBackend::Cpu;
}

// The strict worker protocol and adapter. The shared client verifies them against its own pinned constants at open
// (framerepair/Rife.cpp kProtocol/kAdapter) and does not expose them, so a successful strict open proves them and
// the binding persists these verified values in the ready identity.
inline constexpr const char* kRifeProtocol = "shiftloom-rife-1";
inline constexpr const char* kRifeAdapter = "shiftloom-rife-worker-1";

// The strict worker's resolved ready identity. Opaque to engine/perf beyond storage and slot keying.
struct RifeIdentity {
  std::string protocol, adapter, backend, device, deviceName, python, torch;
  std::string sourceTreeSha256, flownetSha256, runtimeLockSha256, manifestSha256, workerSha256;
};

class RifeSampler {
 public:
  virtual ~RifeSampler() = default;
  virtual RifeIdentity identity() = 0;
  // Interpolates between two opaque Source frames of identical geometry at `fraction` in (0,1). Only out.rgba's RGB,
  // width and height are used. No fallback: any failure returns false with a named `error`.
  virtual bool interpolate(const Picture& a, const Picture& b, double fraction, Picture& out, std::string& error) = 0;
  virtual bool finish(std::string& error) = 0;
};

// Qualifies and starts the pinned worker for `backend`; a missing prerequisite returns null with `error`.
using RifeFactory = std::function<std::unique_ptr<RifeSampler>(RifeBackend, const CancelFn&, std::string& error)>;

struct DonorProof {
  std::uint32_t index = 0;
  std::int64_t graph = 0, native = 0;
  std::string pixelSha256;  // of the donor RGBA32F bytes as read
  std::uint32_t width = 0, height = 0;
  std::int64_t originX = 0, originY = 0;
};

struct Slot {
  std::string key, payloadSha256;
  std::uint64_t bytes = 0;
  std::uint32_t width = 0, height = 0;
  std::int64_t originX = 0, originY = 0;
  Alpha alpha = Alpha::None;
  std::uint32_t lo = 0, hi = 0;  // donor table entries
  std::uint64_t fractionBits = 0;
  DonorProof proof[2];
};

struct SampledRow {
  std::uint64_t phaseBits = 0;
  SampleReason reason = SampleReason::Unresolved;
  Protect protect = Protect::None;
  bool constrained = false;
  SampleOpKind op = SampleOpKind::Direct;
  std::uint32_t index = 0;  // Direct: donor; Synth (Between): slot; Hold: active row
};

struct SamplesData {
  RifeBackend backend = RifeBackend::Cpu;
  std::optional<RifeIdentity> ready;  // absent when no row needed synthesis
  std::vector<std::uint8_t> veto;
  std::vector<DonorProof> donors;  // every synthesized donor
  std::vector<SampledRow> rows;
  std::vector<Slot> slots;
};

std::string pixelDigest(const Picture& picture);
bool samePicture(const DonorProof& proof, const Picture& picture);

// `identity` is the InputIdentity the analysis staged: every donor re-read here must still match what it recorded
// before its pixels are synthesized.
SamplesData stageSamples(const Inputs& inputs, const std::vector<ResolvedSample>& resolved, RifeBackend backend,
                         const RifeFactory& factory, FrameReader& reader, InputIdentity& identity, SlotStore& store,
                         const CancelFn& cancelled, const std::function<void(float)>& progress);

}  // namespace shiftloom::ma::perf
