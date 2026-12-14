#include "AEConfig.h"
#include "AE_EffectVers.h"

#ifndef AE_OS_WIN
	#error "RetimePiPL.r is Windows x64 only"
#endif

resource 'PiPL' (16300) {
	{
		Kind {
			AEEffect
		},
		Name {
			"Shiftloom RIFE Retimer"
		},
		Category {
			"Shiftloom"
		},
#ifdef AE_PROC_INTELx64
		CodeWin64X86 {"EffectMain"},
#else
	#error "RetimePiPL.r requires an x64 target"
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
			"Shiftloom RIFE Retimer"
		},
		AE_Reserved_Info {
			0
		}
	}
};
