// Helpers shared by the Frame Repair translation units (not a host API).
#pragma once

#include <cstddef>

#include "framerepair/Frame.h"

namespace shiftloom::fr::detail {

void checkCancelled(Job& job);
Frame readFrame(Source& source, std::size_t ordinal);

}  // namespace shiftloom::fr::detail
