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
};
