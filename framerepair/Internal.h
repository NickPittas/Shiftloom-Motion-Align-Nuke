// Helpers shared by the Frame Repair translation units (not a host API).
#pragma once

#include <cstddef>

#include "framerepair/FrameRepair.h"

namespace shiftloom::fr::detail {

void execute(Source&, Job&, const AnalyseOptions&, Analysis&, RepairMemory&, const Requests* = nullptr,
             const GenerateOptions* = nullptr, Sink* = nullptr, Summary* = nullptr);

}  // namespace shiftloom::fr::detail
