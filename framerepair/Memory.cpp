#include "framerepair/Memory.h"

#include <cstdlib>
#include <algorithm>
#include <cmath>
#include "framerepair/Frame.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>

#include <fstream>
#include <sstream>
#endif

namespace shiftloom::fr {
RepairMemory::RepairMemory(std::uint64_t count, std::uint64_t ceiling, std::uint64_t (*live)()) : live_(live) {
  const auto ram = availableRam();
  if (!ram.measured || !count || count > 500001)
    throw Error(ErrorKind::Input, "cannot establish Frame Repair memory allowance");
  initial_ = remaining_ = std::min<std::uint64_t>({2ull << 30, ram.bytes / 4, ceiling});
  retain((64ull << 20) + 4096ull * count);
}
std::uint64_t RepairMemory::available() const {
  if (!live_) return remaining_;
  const auto cap = std::min(initial_, live_()), used = initial_ - remaining_;
  return cap > used ? cap - used : 0;
}
void RepairMemory::retain(std::uint64_t bytes) {
  if (bytes >= available()) throw Error(ErrorKind::Sink,"insufficient memory for repair records");
  remaining_ -= bytes;
}
void RepairMemory::admit(std::uint32_t w, std::uint32_t h, std::uint32_t proxy,
                         bool solving, bool ffmpeg, std::uint64_t returned, std::uint64_t extra) const {
  const auto p = std::uint64_t(w) * h;
  if (!p || p > 16777216 || returned > 64) throw Error(ErrorKind::Sink,"unsupported repair geometry or span");
  const std::uint64_t x = proxy && proxy < w ? proxy : w;
  const auto y = std::max<std::uint64_t>(1, static_cast<std::uint64_t>(std::round(double(x)*h/w)));
  const auto tiles = ((x+15)/16)*((y+15)/16);
  const auto peak = solving ? 208*p + (ffmpeg ? (15+35*returned)*p : 68*p+30)
                            : 96*p + 160*x*y + 192*tiles;
  const auto free = available();
  if (peak > free || extra > free - peak)
    throw Error(ErrorKind::Sink,"the selected repair needs more working memory than available");
}
void RepairMemory::publish(std::uint32_t w, std::uint32_t h, std::uint64_t receipt) const {
  const auto p = std::uint64_t(w)*h;
  const auto free = available();
  if (!p || p > 16777216 || 96*p > free || std::max(receipt,16*p) > free-96*p)
    throw Error(ErrorKind::Sink,"insufficient memory for repair verification");
}

namespace {

MemoryReading none(const std::string& reason) { return {false, 0, reason}; }

struct NvmlMemory {
  unsigned long long total, free, used;
};

class Nvml {
public:
  Nvml() {
#ifdef _WIN32
    library_ = LoadLibraryExW(L"nvml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
#else
    library_ = dlopen("libnvidia-ml.so.1", RTLD_NOW | RTLD_LOCAL);
#endif
  }
  ~Nvml() {
    if (!library_) return;
#ifdef _WIN32
    FreeLibrary(library_);
#else
    dlclose(library_);
#endif
  }
  Nvml(const Nvml&) = delete;
  bool loaded() const { return library_ != nullptr; }
  template <class F>
  F symbol(const char* name) const {
#ifdef _WIN32
    return reinterpret_cast<F>(GetProcAddress(library_, name));
#else
    return reinterpret_cast<F>(dlsym(library_, name));
#endif
  }

private:
#ifdef _WIN32
  HMODULE library_ = nullptr;
#else
  void* library_ = nullptr;
#endif
};

}  // namespace

MemoryReading availableRam() {
#ifdef _WIN32
  MEMORYSTATUSEX status{};
  status.dwLength = sizeof status;
  if (!GlobalMemoryStatusEx(&status)) return none("GlobalMemoryStatusEx failed");
  return {true, status.ullAvailPhys, {}};
#else
  std::ifstream in("/proc/meminfo");
  std::string line;
  while (std::getline(in, line)) {
    std::istringstream fields(line);
    std::string key, unit;
    std::uint64_t value = 0;
    if (fields >> key && key == "MemAvailable:") {
      if (fields >> value >> unit && unit == "kB" && value <= UINT64_MAX / 1024) return {true, value * 1024, {}};
      break;
    }
  }
  return none("MemAvailable is missing from /proc/meminfo");
#endif
}

MemoryReading freeVram() {
  using Device = void*;
  using Init = int (*)();
  using Count = int (*)(unsigned int*);
  using ByIndex = int (*)(unsigned int, Device*);
  using Uuid = int (*)(Device, char*, unsigned int);
  using ByUuid = int (*)(const char*, Device*);
  using Info = int (*)(Device, NvmlMemory*);

  std::string visible;
  const char* env = std::getenv("CUDA_VISIBLE_DEVICES");
  if (env) {
    visible = env;
    if (visible.rfind("GPU-", 0) != 0 || visible.find(',') != std::string::npos)
      return none("CUDA_VISIBLE_DEVICES does not name exactly one GPU UUID");
  }
  Nvml nvml;
  if (!nvml.loaded()) return none("NVML could not be loaded");
  const auto init = nvml.symbol<Init>("nvmlInit_v2");
  const auto shutdown = nvml.symbol<Init>("nvmlShutdown");
  const auto count = nvml.symbol<Count>("nvmlDeviceGetCount_v2");
  const auto byIndex = nvml.symbol<ByIndex>("nvmlDeviceGetHandleByIndex_v2");
  const auto uuidOf = nvml.symbol<Uuid>("nvmlDeviceGetUUID");
  const auto byUuid = nvml.symbol<ByUuid>("nvmlDeviceGetHandleByUUID");
  const auto info = nvml.symbol<Info>("nvmlDeviceGetMemoryInfo");
  if (!init || !shutdown || !count || !byIndex || !uuidOf || !byUuid || !info)
    return none("NVML is missing a required function");
  if (init() != 0) return none("NVML could not be initialised");
  struct Guard {
    Init shutdown;
    ~Guard() { shutdown(); }
  } guard{shutdown};
  if (!env) {
    unsigned int devices = 0;
    if (count(&devices) != 0 || devices != 1) return none("the CUDA device is ambiguous (not exactly one GPU)");
    Device first = nullptr;
    char uuid[96] = {};
    if (byIndex(0, &first) != 0 || uuidOf(first, uuid, sizeof uuid) != 0) return none("the GPU UUID is unreadable");
    visible = uuid;
  }
  Device device = nullptr;
  if (byUuid(visible.c_str(), &device) != 0) return none("NVML does not know the selected GPU UUID");
  NvmlMemory memory{};
  if (info(device, &memory) != 0) return none("NVML memory query failed");
  return {true, memory.free, {}};
}

}  // namespace shiftloom::fr
