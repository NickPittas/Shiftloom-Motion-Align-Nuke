/* Shiftloom Frame Repair - After Effects PiPL (T16). Preprocessed with MSVC /EP, converted by the SDK PiPLtool, then
   preprocessed again and compiled as a Windows resource into the .aex (see cmake/AfterEffectsFrameRepair.cmake). Windows x64 only.
   Include directory required: <AE SDK>/Examples/Headers (AEConfig.h, AE_EffectVers.h).

   Frozen values (must match FrameRepairAE.h exactly):
     Effect version  = PF_VERSION(1, 0, 0, PF_Stage_RELEASE, 1) = 525825
     Out flags       = 0x02008016 (DEEP_COLOR_AWARE | NON_PARAM_VARY | WIDE_TIME_INPUT | SEQUENCE_DATA_NEEDS_FLATTENING |
                       CUSTOM_UI; bit values from SDK 27 AE_Effect.h: 1<<2, 1<<1, 1<<4, 1<<15, 1<<25)
     Out flags 2     = 0x08821400 (THREADED | AUTOMATIC_WIDE_TIME_INPUT | FLOAT_COLOR_AWARE | SMART_RENDER |
                       SUPPORTS_GET_FLATTENED_SEQUENCE_DATA; bit values from SDK 27 AE_Effect.h)
     Name/Match name = "Shiftloom Frame Repair", Category "Shiftloom", entry point EffectMain
     PiPL resource ID 16000 */

#include "AEConfig.h"
#include "AE_EffectVers.h"

#ifndef AE_OS_WIN
	#error "FrameRepairPiPL.r is Windows x64 only"
#endif

resource 'PiPL' (16000) {
	{
		Kind {
			AEEffect
		},
		Name {
			"Shiftloom Frame Repair"
		},
		Category {
			"Shiftloom"
		},
#ifdef AE_PROC_INTELx64
		CodeWin64X86 {"EffectMain"},
#else
	#error "FrameRepairPiPL.r requires an x64 target"
#endif
		AE_PiPL_Version {
			2,
			0
		},
		AE_Effect_Spec_Version {
			PF_PLUG_IN_VERSION,
			PF_PLUG_IN_SUBVERS
		},
		AE_Effect_Version {
			525825
		},
		AE_Effect_Info_Flags {
			0
		},
		AE_Effect_Global_OutFlags {
			0x02008016
		},
		AE_Effect_Global_OutFlags_2 {
			0x08821400
		},
		AE_Effect_Match_Name {
			"Shiftloom Frame Repair"
		},
		AE_Reserved_Info {
			0
		}
	}
};
