// Shiftloom Motion Align 2 - After Effects SmartFX effect (plan R3.1 T17). Public surface of the single adapter translation unit.
//
// Windows x64 only, SDK 27. The effect is applied to the generated Source layer (input 0). Its "Target" layer picker names the
// original Target layer. Analyse (supervised button) solves the timing and saves an immutable result through the shared store
// (store/ResultStore.h). Render reads only the saved result plus the current Target and the solved Source donors; it never runs
// an engine and never writes a parameter.
//
// Descriptor values below are frozen for this revision and must match MotionAlign2PiPL.r exactly.
#pragma once

#include "AEConfig.h"
#include "AE_Effect.h"
#include "AE_PluginData.h"

namespace shiftloom::ma2::ae {

constexpr int kPiplResourceId = 16200;                        // MotionAlign2PiPL.r
constexpr const char* kEffectName = "Shiftloom Motion Align 2";  // display name
constexpr const char* kMatchName = "Shiftloom Motion Align 2";   // unique match name (distinct from the shipped effect)
constexpr const char* kCategory = "Shiftloom";
constexpr A_u_long kEffectVersion = 525825;                   // PF_VERSION(1, 0, 0, PF_Stage_RELEASE, 1)
constexpr A_long kOutFlags = 0x06008006;                      // DEEP_COLOR_AWARE | SEND_UPDATE_PARAMS_UI | CUSTOM_UI | NON_PARAM_VARY | WIDE_TIME_INPUT
constexpr A_long kOutFlags2 = 0x08021408;                     // PARAM_GROUP_START_COLLAPSED | THREADED | AUTOMATIC_WIDE_TIME_INPUT | FLOAT_COLOR_AWARE | SMART_RENDER

// Parameter order (index 0 is the effect's input layer, the generated Source). An index is also the stable disk id
// (kDiskIdBase + index); the Pairs sit last, inside one collapsed group, whose start and end markers each take an index.
enum ParamIndex : int {
  kParamInput = 0,        // the Source layer (input 0)
  kParamTarget = 1,       // native PF_Param_LAYER: the original Target layer
  kParamAnalyze = 2,      // supervised button
  kParamStatus = 3,       // read-only popup: analysis state
  kParamResults = 4,      // read-only popup: results folder
  kParamDetectCuts = 5,   // checkbox, default off
  kParamKeepWhole = 6,    // checkbox, default off (Keep whole Source frames)
  kParamFollow = 7,       // checkbox, default off (Follow Performance)
  kParamPriority = 8,     // popup Face / Lips (conditional on Follow Performance)
  kParamSampling = 9,     // popup Automatic / RIFE CPU / RIFE CUDA / Whole Frames
  kParamHoldEnable = 10,  // checkbox, conditional
  kParamHoldFrame = 11,   // Target frame for Hold after frame, conditional
  kParamState = 12,       // hidden arbitrary manifest (persistent, undoable)
  kParamExport = 13,      // Create Retimer
  kParamReset = 14,       // supervised button: Reset to analysis
  kParamStorage = 15,
  kParamAnalysis = 16,     // popup: Use saved settings (older projects only) | General | People | Face | Lips | Custom Mask
  kParamMaskLayer = 17,    // layer: the Custom Mask layer
  kParamMaskChannel = 18,  // popup: Alpha | Luma (Custom Mask only)
  kParamAnalysisSet = 19,  // hidden checkbox: an Analysis mode was chosen (false on older projects)
  kParamPairGroupStart = 20,  // topic group "Manual matches (Pairs)", starts collapsed
  kParamPairFirst = 21,       // 8 pairs x (enable, Target frame, Source frame), 21..44
  kParamPairGroupEnd = 45,    // end of the Pairs group
  kParamLineUp = 46,          // checkbox, default off: Line up by body tracking (General and Custom Mask only)
  kParamCount = 47
};

constexpr int kPairCount = 8;
constexpr int kDiskIdBase = 1000;
inline int pairEnableIndex(int i) { return kParamPairFirst + 3 * i; }
inline int pairTargetIndex(int i) { return kParamPairFirst + 3 * i + 1; }
inline int pairSourceIndex(int i) { return kParamPairFirst + 3 * i + 2; }

// Popup values are 1-based in After Effects.
enum StatusValue : int { kStNotAnalysed = 1, kStAnalysed, kStRefused, kStCancelled, kStPending, kStUncertain };
enum PriorityValue : int { kPriorityFace = 1, kPriorityLips };
enum SamplingValue : int { kSamplingAuto = 1, kSamplingRifeCpu, kSamplingRifeCuda, kSamplingWhole, kSamplingFfmpeg, kSamplingGimm, kSamplingBim };
// Analysis popup: kAnalysisSaved is the UI-only "Use saved settings" entry (older projects); the others map to the engine
// modes by kAnalysisGeneral-based offset (General = 0 ... Custom Mask = 4). It is never stored as a mode.
enum AnalysisValue : int { kAnalysisSaved = 1, kAnalysisGeneral, kAnalysisPeople, kAnalysisFace, kAnalysisLips, kAnalysisCustomMask };
enum MaskChannelValue : int { kMaskAlpha = 1, kMaskLuma };

}  // namespace shiftloom::ma2::ae

#define SHIFTLOOM_MA2_AE_EXPORT extern "C" __declspec(dllexport)

SHIFTLOOM_MA2_AE_EXPORT PF_Err PluginDataEntryFunction2(PF_PluginDataPtr inPtr, PF_PluginDataCB2 inPluginDataCallBackPtr,
                                                        SPBasicSuite* inSPBasicSuitePtr, const char* inHostName,
                                                        const char* inHostVersion);
SHIFTLOOM_MA2_AE_EXPORT PF_Err EffectMain(PF_Cmd cmd, PF_InData* in_data, PF_OutData* out_data, PF_ParamDef* params[],
                                          PF_LayerDef* output, void* extra);
