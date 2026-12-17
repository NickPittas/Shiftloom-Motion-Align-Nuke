// Strict RIFE client (R3.1 §3.7): the packaged framerepair/rife_worker.py under
// a matching schema-2 profile. Shared by Frame Repair (T11) and the Motion Align
// fractional sampling (T13). No fallback of any kind.
//
// Every open re-reads <data dir>/rife-profiles/<cpu|cuda>.json and re-verifies
// the digests. CUDA checks its full memory reserve once before spawn. The
// worker reports allocation failures during inference. CPU checks available
// RAM before spawn, after ready and around each request. At most one session per process (per
// linked binary).
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

#include "framerepair/Frame.h"

namespace shiftloom::fr {

enum class Backend : std::uint8_t { Cpu, Cuda };
const char* backendLabel(Backend backend);  // "cpu", "cuda"

// The interpolation model. RIFE is the default everywhere, so every call site
// written before GIMM-VFI and BiM-VFI existed compiles and behaves unchanged.
// GIMM and BiM run only on CUDA, from the python/vfi runtime and vfi_worker.py.
enum class Model : std::uint8_t { Rife, Gimm, Bim };
const char* modelLabel(Model model);  // "RIFE", "GIMM-VFI", "BiM-VFI" (user-facing)
const char* modelKey(Model model);    // "rife", "gimm", "bim" (worker protocol)

// SHIFTLOOM_PLUGIN_RUNTIME, else the per-user ShiftloomPlugins/runtime folder.
std::filesystem::path defaultDataDir();

struct RifeConfig {
  // Empty: defaultDataDir(). Holds python/rife and rife-profiles.
  std::filesystem::path dataDir;
  // The plug-in's rife_worker.py, supplied by the host/package. Required.
  std::filesystem::path workerScript;
  // Which model the session opens. Rife: python/rife + workerScript itself.
  // Gimm/Bim: python/vfi + vfi_worker.py beside workerScript.
  Model model = Model::Rife;
};

struct RifeProfile {
  Backend backend = Backend::Cpu;
  Digest workerSha256{};
  Digest sourceTreeSha256{};
  Digest flownetSha256{};
  Digest runtimeLockSha256{};
  Digest manifestSha256{};
  std::uint64_t maxPaddedGrid = 0;
  double openDeadlineSecs = 0;
  double requestDeadlineSecs = 0;
  double cleanupDeadlineSecs = 0;
  std::uint64_t reserveBytes = 0;
};

// Reads and strictly validates the record from disk; throws Error(Engine)
// "no qualified RIFE profile for <backend>: <why> (<path>)".
// GIMM/BiM read rife-profiles/gimm-cuda.json / bim-cuda.json.
RifeProfile loadRifeProfile(const std::filesystem::path& dataDir, Backend backend, Model model = Model::Rife);

struct RifeIdentity {
  std::string deviceName;
  std::string torch;
  std::string python;
  Digest workerSha256{};
  Digest sourceTreeSha256{};
  Digest flownetSha256{};
  Digest runtimeLockSha256{};
  Digest manifestSha256{};
};

// One worker process. All calls on one thread. Any error spends the session.
// `cancel` is polled on the calling thread while waiting.
class RifeSession {
public:
  static std::unique_ptr<RifeSession> open(const RifeConfig& config, Backend backend, const CancelFn& cancel);
  ~RifeSession();
  RifeSession(const RifeSession&) = delete;
  RifeSession& operator=(const RifeSession&) = delete;

  const RifeProfile& profile() const;
  const RifeIdentity& identity() const;
  Model model() const;

  // One picture at interior phase 0 < t < 1 between two equal-geometry straight
  // linear RGB donors (alpha ignored). Extended RGB is kept; the result's alpha
  // is 0: alpha and placement belong to the caller.
  Image interpolate(const Image& a, const Image& b, double t, const CancelFn& cancel);

  // close, wait for exit 0 and a clean end of output, within the cleanup deadline.
  void shutdownChecked(const CancelFn& cancel);

  // Serializes interactive frames on one session owner. Host callbacks stay on the caller.
  static Image retimeFrame(const Image& a, const Image& b, double phase,
                           const std::filesystem::path& worker, const CancelFn& cancel,
                           Model model = Model::Rife);
  // AE owns a dedicated effect module and calls stopRetime at global setdown.
  // The warm session is shut down and reopened when the model changes.
  static void warmRetime(const std::filesystem::path& worker, Model model = Model::Rife);
  static Image retimePreview(Image a, Image b, double phase,
                             const std::filesystem::path& worker, const CancelFn& cancel,
                             Model model = Model::Rife);
  static void stopRetime();

private:
  static std::unique_ptr<RifeSession> openExclusive(const RifeConfig&, Backend, const CancelFn&);
  struct Impl;
  explicit RifeSession(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> impl_;
};

}  // namespace shiftloom::fr
