// Binds Motion Align's fractional sampling to the shared strict RIFE client (framerepair/Rife.h, T11). Built into
// shiftloom_ma_perf only with SHIFTLOOM_BUILD_FR_CORE=ON; without it a host has no factory and fractional sampling is
// refused by name. No second worker implementation and no fallback.
#pragma once

#include <string>

#include "engine/perf/Sampling.h"

namespace shiftloom::ma::perf {

// UTF-8 paths. An empty dataDir means the client's own default (SHIFTLOOM_PLUGIN_RUNTIME, else the per-user plug-in runtime);
// workerScript is the packaged tools/rife_worker.py.
RifeFactory makeRifeFactory(const std::string& dataDir, const std::string& workerScript);

}  // namespace shiftloom::ma::perf
