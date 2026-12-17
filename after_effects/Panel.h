#pragma once
#include "AEConfig.h"
#include "AE_Effect.h"
#include "AE_GeneralPlug.h"
// Only numeric identifiers and fixed-size error text cross DLL boundaries.
// AE owns the effect handle for the duration of EffectCallGeneric.
struct ShiftloomAction {
  unsigned magic = 0x534c5031;
  int action = 0, comp = 0, layer = 0, target = 0, index = 0, stream = 0;
  AEGP_EffectRefH effect = nullptr;
  char error[512]{};
  bool completed = false;
  // Optional wire fields (Motion Align actions 2, 9 and 10, D6). -1 when the message did not supply them. They sit at the
  // end so the Frame Repair layout of the fields above is unchanged. holdEnabled / holdFrame are the dock's Hold after
  // frame values (Face and Lips only); -1 = not supplied.
  int maskLayer = -1, maskStage = -1, maskChannel = -1, analysis = -1;
  int holdEnabled = -1, holdFrame = -1;
};
