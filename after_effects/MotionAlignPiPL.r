/* Shiftloom Motion Align - After Effects PiPL (T22). Preprocessed with MSVC /EP, converted by the SDK PiPLtool, then
   preprocessed again and compiled as a Windows resource into the .aex (see cmake/AfterEffects.cmake). Windows x64 only.
   Include directory required: <AE SDK>/Examples/Headers (AEConfig.h, AE_EffectVers.h). No vendor file is copied here.

   Frozen values (must match the adapter's GLOBAL_SETUP exactly):
     Effect version  = PF_VERSION(1, 0, 0, PF_Stage_RELEASE, 1) = (1<<19)|(3<<9)|1 = 525825
     Out flags       = 0x02000006
     Out flags 2     = 0x08021400
     Spec version    = PF_PLUG_IN_VERSION, PF_PLUG_IN_SUBVERS (AE_EffectVers.h, SDK 13.29)
     Name/Match name = "Shiftloom Motion Align" / "Shiftloom Motion Align", Category "Shiftloom", entry point EffectMain
     PiPL resource ID 16000 */

#include "AEConfig.h"
#include "AE_EffectVers.h"

#ifndef AE_OS_WIN
	#error "MotionAlignPiPL.r is Windows x64 only"
#endif

resource 'PiPL' (16000) {
	{
		Kind {
			AEEffect
		},
		Name {
			"Shiftloom Motion Align"
		},
		Category {
			"Shiftloom"
		},
#ifdef AE_PROC_INTELx64
		CodeWin64X86 {"EffectMain"},
#else
	#error "MotionAlignPiPL.r requires an x64 target"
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
			0x02000006
		},
		AE_Effect_Global_OutFlags_2 {
			0x08021400
		},
		AE_Effect_Match_Name {
			"Shiftloom Motion Align"
		},
		AE_Reserved_Info {
			0
		}
	}
};
