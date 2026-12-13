/* Shiftloom Motion Align 2 - After Effects PiPL (plan R3.1 T17). Preprocessed with MSVC /EP, converted by the SDK PiPLtool,
   then preprocessed again and compiled as a Windows resource into the .aex (cmake/AfterEffectsMotionAlign2.cmake).
   Windows x64 only. Include directory required: <AE SDK>/Examples/Headers (AEConfig.h, AE_EffectVers.h).

   Frozen values (must match MotionAlign2AE.h exactly):
     Effect version  = PF_VERSION(1, 0, 0, PF_Stage_RELEASE, 1) = 525825
     Out flags       = 0x02000006
     Out flags 2     = 0x08021400
     Name            = "Shiftloom Motion Align 2", match name "Shiftloom Motion Align 2", category "Shiftloom"
     Entry point     = EffectMain
     PiPL resource ID = 16200 */

#include "AEConfig.h"
#include "AE_EffectVers.h"

#ifndef AE_OS_WIN
	#error "MotionAlign2PiPL.r is Windows x64 only"
#endif

resource 'PiPL' (16200) {
	{
		Kind {
			AEEffect
		},
		Name {
			"Shiftloom Motion Align 2"
		},
		Category {
			"Shiftloom"
		},
#ifdef AE_PROC_INTELx64
		CodeWin64X86 {"EffectMain"},
#else
	#error "MotionAlign2PiPL.r requires an x64 target"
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
			"Shiftloom Motion Align 2"
		},
		AE_Reserved_Info {
			0
		}
	}
};
