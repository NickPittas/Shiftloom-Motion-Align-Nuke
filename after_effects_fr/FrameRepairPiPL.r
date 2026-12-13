/* Shiftloom Frame Repair - After Effects PiPL (T16). Preprocessed with MSVC /EP, converted by the SDK PiPLtool, then
   preprocessed again and compiled as a Windows resource into the .aex (see cmake/AfterEffectsFrameRepair.cmake). Windows x64 only.
   Include directory required: <AE SDK>/Examples/Headers (AEConfig.h, AE_EffectVers.h).

   Frozen values (must match FrameRepairAE.h exactly):
     Effect version  = PF_VERSION(1, 0, 0, PF_Stage_RELEASE, 1) = 525825
     Out flags       = 0x02000006
     Out flags 2     = 0x08021400
     Name/Match name = "Shiftloom Frame Repair", Category "Shiftloom", entry point EffectMain
     PiPL resource ID 16000

   UNVERIFIED: the adapter sets PF_OutFlag_SEQUENCE_DATA_NEEDS_FLATTENING at run time in GLOBAL_SETUP. Its bit is not in
   Global OutFlags below; the Windows build owner must confirm the SDK 27 bit value and add it here, or remove the runtime flag. */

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
			0x02000006
		},
		AE_Effect_Global_OutFlags_2 {
			0x08021400
		},
		AE_Effect_Match_Name {
			"Shiftloom Frame Repair"
		},
		AE_Reserved_Info {
			0
		}
	}
};
