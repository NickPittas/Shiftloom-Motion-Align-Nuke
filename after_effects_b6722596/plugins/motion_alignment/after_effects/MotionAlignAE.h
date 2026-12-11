// Shiftloom Motion Align - After Effects 26.5 SmartFX adapter (T22). Public surface of the single adapter translation unit.
//
// The adapter is a synchronous, CPU-only, 8/16/32-bpc SmartFX effect. It owns no engine logic: correspondence, donor selection,
// recipe serialization, field regeneration and reconstruction all come from the shared engine (engine/FastSolve.h, engine/Decision.h).
// Windows x64 only. The PiPL (after_effects/MotionAlignPiPL.r) is frozen and must match kEffectVersion / kOutFlags / kOutFlags2 here.
#pragma once

#include "AEConfig.h"
#include "AE_Effect.h"
#include "AE_PluginData.h"

namespace shiftloom::ma::ae {

constexpr int kPiplResourceId = 16000;                       // MotionAlignPiPL.r
constexpr const char* kEffectName = "Shiftloom Motion Align";  // display name == match name
constexpr const char* kCategory = "Shiftloom";
constexpr A_u_long kEffectVersion = 525825;                 // PF_VERSION(1, 0, 0, PF_Stage_RELEASE, 1)
constexpr A_long kOutFlags = 0x02000006;                    // DEEP_COLOR_AWARE | NON_PARAM_VARY | WIDE_TIME_INPUT
constexpr A_long kOutFlags2 = 0x08021400;                   // THREADED | AUTOMATIC_WIDE_TIME_INPUT | FLOAT_COLOR_AWARE | SMART_RENDER

// Parameter order (index 0 is the effect's input layer) and their stable on-disk ids. Never renumber: ids are saved in projects.
enum ParamIndex : int {
  kParamInput = 0,
  kParamSource = 1,   // native layer picker (stage must stay "Source")
  kParamAnalyze = 2,  // supervised button
  kParamStatus = 3,   // read-only popup: analysis state
  kParamState = 4,    // invisible, non-time-varying arbitrary data: versioned recipe, role bindings, per-frame times/digests
  kParamDetectCuts = 5,  // checkbox, default OFF: ON infers shot boundaries, OFF treats each role as one continuous shot. Read by Analyze only
  kParamWholeFrames = 6,  // checkbox, default OFF: ON makes every Target frame a clean whole Source frame (no warp, no blend). Read by Analyze only
  kParamCount = 7
};
enum ParamDiskId : int { kIdSource = 1, kIdAnalyze = 2, kIdStatus = 3, kIdState = 4, kIdDetectCuts = 5, kIdWholeFrames = 6 };

constexpr int kStateFormatVersion = 1;

}  // namespace shiftloom::ma::ae

#define SHIFTLOOM_MA_AE_EXPORT extern "C" __declspec(dllexport)

SHIFTLOOM_MA_AE_EXPORT PF_Err PluginDataEntryFunction2(PF_PluginDataPtr inPtr, PF_PluginDataCB2 inPluginDataCallBackPtr,
                                                       SPBasicSuite* inSPBasicSuitePtr, const char* inHostName,
                                                       const char* inHostVersion);
SHIFTLOOM_MA_AE_EXPORT PF_Err EffectMain(PF_Cmd cmd, PF_InData* in_data, PF_OutData* out_data, PF_ParamDef* params[],
                                         PF_LayerDef* output, void* extra);
