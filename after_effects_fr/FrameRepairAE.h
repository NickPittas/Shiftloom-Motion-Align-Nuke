// Shiftloom Frame Repair - After Effects .aex adapter (plan R3.1 T16). Public surface of the single adapter translation unit.
//
// Applied to the generated Source layer (effect input 0 only). Windows x64 only. The PiPL (after_effects_fr/FrameRepairPiPL.r)
// must match kEffectVersion / kOutFlags / kOutFlags2 here. Built only with SHIFTLOOM_BUILD_AE_FRAME_REPAIR=ON.
// See FrameRepairAE.cpp for the implementation status and the list of unverified SDK assumptions.
#pragma once

#include "AEConfig.h"
#include "AE_Effect.h"
#include "AE_PluginData.h"

namespace shiftloom::fr::ae {

constexpr int kPiplResourceId = 16000;                    // FrameRepairPiPL.r
constexpr const char* kEffectName = "Shiftloom Frame Repair";  // display name == match name
constexpr const char* kCategory = "Shiftloom";
constexpr A_u_long kEffectVersion = 525825;               // PF_VERSION(1, 0, 0, PF_Stage_RELEASE, 1)
// DEEP_COLOR_AWARE | NON_PARAM_VARY | WIDE_TIME_INPUT | SEQUENCE_DATA_NEEDS_FLATTENING (1<<4) | CUSTOM_UI (1<<15)
constexpr A_long kOutFlags = 0x02008016;
// THREADED | AUTOMATIC_WIDE_TIME_INPUT | FLOAT_COLOR_AWARE | SMART_RENDER | SUPPORTS_GET_FLATTENED_SEQUENCE_DATA (1<<23, required with
// SEQUENCE_DATA_NEEDS_FLATTENING on a threaded effect)
constexpr A_long kOutFlags2 = 0x08821400;

// Parameter order (index 0 is the effect's input layer) and stable on-disk ids. Never renumber: ids are saved in projects.
enum ParamIndex : int {
  kParamInput = 0,
  kParamEngine = 1,    // popup: FFmpeg | RIFE CPU | RIFE CUDA | GIMM-VFI | BiM-VFI (default RIFE CUDA)
  kParamAnalyse = 2,   // supervised button
  kParamGenerate = 3,  // supervised button
  kParamState = 4,     // invisible arbitrary data: the active published manifest text ("" = no result)
  kParamStatus = 5,    // read-only custom UI row (PF_Param_NO_DATA, PF_PUI_CONTROL), drawn in PF_Event_DRAW
  kParamResults = 6,   // read-only custom UI row: the Results folder
  kParamProtect = 7,
  kParamStorage = 8,
  kParamCount = 9
};
enum ParamDiskId : int { kIdEngine = 1, kIdAnalyse = 2, kIdGenerate = 3, kIdState = 4, kIdStatus = 5, kIdResults = 6 };

constexpr int kEngineFfmpeg = 1;  // popup values are 1-based
constexpr int kEngineRifeCpu = 2;
constexpr int kEngineRifeCuda = 3;
constexpr int kEngineGimmCuda = 4;
constexpr int kEngineBimCuda = 5;

}  // namespace shiftloom::fr::ae

#define SHIFTLOOM_FR_AE_EXPORT extern "C" __declspec(dllexport)

SHIFTLOOM_FR_AE_EXPORT PF_Err PluginDataEntryFunction2(PF_PluginDataPtr inPtr, PF_PluginDataCB2 inPluginDataCallBackPtr,
                                                       SPBasicSuite* inSPBasicSuitePtr, const char* inHostName,
                                                       const char* inHostVersion);
SHIFTLOOM_FR_AE_EXPORT PF_Err EffectMain(PF_Cmd cmd, PF_InData* in_data, PF_OutData* out_data, PF_ParamDef* params[],
                                         PF_LayerDef* output, void* extra);
