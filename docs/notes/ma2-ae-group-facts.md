# After Effects SDK facts: collapsed parameter groups (Motion Align 2 "Pairs")

Source root (only this tree was searched): `D:\ShiftloomBuild\deps\ae-sdk-27\AfterEffectsSDK\`
Header paths below are relative to `Examples\Headers\` unless noted; `Util` is `Examples\Util\`.

## Q1. How is a group declared, and can it start collapsed?

**Group markers.** The header defines the group markers as two `PF_ParamType` enum values:

- `AE_Effect.h:430-431`
  ```
  PF_Param_GROUP_START,
  PF_Param_GROUP_END,
  ```
  (Same enum as `PF_Param_CHECKBOX`, `PF_Param_POINT`, etc.; `PF_ParamType` typedef in the same block.)

**Convenience macros** (`Examples\Util\Param_Utils.h`, not the main header):

- `Util\Param_Utils.h:292-300` — `PF_ADD_TOPIC(NAME, ID)`:
  ```
  #define PF_ADD_TOPIC(NAME, ID) \
  	do	{\
  		PF_Err	priv_err = PF_Err_NONE; \
  		def.param_type = PF_Param_GROUP_START; \
  		PF_STRNNCPY(def.PF_DEF_NAME, (NAME), sizeof(def.PF_DEF_NAME) ); \
  		def.uu.id = (ID); \
  		if ((priv_err = PF_ADD_PARAM(in_data, -1, &def)) != PF_Err_NONE) return priv_err; \
  	} while (0)
  ```
- `Util\Param_Utils.h:303-310` — `PF_END_TOPIC(ID)`: sets `def.param_type = PF_Param_GROUP_END`, `def.uu.id = (ID)`, and calls `PF_ADD_PARAM(in_data, -1, &def)`.
- `Util\Param_Utils.h:329-334` — `PF_ADD_TOPICX(NAME, FLAGS, ID)`: "newer safer version" that does `AEFX_CLR_STRUCT(def); def.flags = (FLAGS);` and then calls `PF_ADD_TOPIC`.

Key detail: plain `PF_ADD_TOPIC` does **not** clear `def`. Whatever is in `def.flags` when it is called is what the group start gets. `PF_ADD_TOPICX` is the variant that clears the struct and sets flags in one step.

**Start-collapsed flag.** `AE_Effect.h:463-470` (doc comment in the `PF_ParamFlags` block):

> `PF_ParamFlag_COLLAPSE_TWIRLY / PF_ParamFlag_START_COLLAPSED`
> "Set this flag if you want the parameter's twirly arrow in the Effect Control Window to be twirled up by default when the effect is first applied. New in AE 4.0: you can now set & clear this bit when handling PF_Cmd_UPDATE_PARAMS_UI and PF_Cmd_USER_CHANGED_PARAM messages, so as to twirl your parameters and groups up and down at will."

Definitions:

- `AE_Effect.h:506` — `PF_ParamFlag_COLLAPSE_TWIRLY = 1 << 5,  /* controls the twirl-state of the twirly-arrow in the ECW (dynamic) */`
- `AE_Effect.h:509-510` — `/* when first applied, param comes up collapsed */` then `PF_ParamFlag_START_COLLAPSED = PF_ParamFlag_COLLAPSE_TWIRLY,`

So `PF_ParamFlag_START_COLLAPSED` is an alias for `PF_ParamFlag_COLLAPSE_TWIRLY` (same bit). It can be set on the group start's `def.flags` before `PF_ADD_TOPIC`. The Transformer sample does exactly that:

- `Examples\Effect\Transformer\Transformer.cpp:80-83`
  ```
  AEFX_CLR_STRUCT(def);

  def.flags = PF_ParamFlag_START_COLLAPSED;

  PF_ADD_TOPIC(STR(StrID_Topic_Name), TOPIC_DISK_ID);
  ```
- `Transformer.cpp:104` — `PF_END_TOPIC(END_TOPIC_DISK_ID);`

**Second, effect-level flag required for the group to honour it.** `AE_Effect.h:861-866` (`PF_OutFlag2` doc):

> `PF_OutFlag2_PARAM_GROUP_START_COLLAPSED_FLAG`
> "If you want a parameter group to honor the PF_ParamFlag_COLLAPSE_TWIRLY or PF_ParamFlag_START_COLLAPSED flag, set this bit. Otherwise, all parameter groups will be collapsed by default."

Enum value and phase: `AE_Effect.h:1018` — `PF_OutFlag2_PARAM_GROUP_START_COLLAPSED_FLAG= 1L << 3,      // PF_Cmd_GLOBAL_SETUP`

Samples that set it in `out_flags2` during GLOBAL_SETUP:

- `Examples\Effect\Transformer\Transformer.cpp:52` — `out_data->out_flags2 = PF_OutFlag2_PARAM_GROUP_START_COLLAPSED_FLAG | PF_OutFlag2_SUPPORTS_THREADED_RENDERING;`
- `Examples\Effect\Convolutrix\Convolutrix.cpp:47` — same pattern.
- `Examples\UI\Supervisor\Supervisor.cpp:158` — same pattern.

**Other flags.** No other flag is stated as necessary for a group to start collapsed. The only related flags are:
- `PF_ParamFlag_SUPERVISE` (`AE_Effect.h:507`) — gets `PF_Cmd_USER_CHANGED_PARAM` when the param changes. Not needed for start-collapsed.
- `PF_PUI_TOPIC` (`AE_Effect.h:2270-2276`) — a UI flag for event handling on the "topic" area, not a collapse flag.

**Not stated:** whether `PF_ParamFlag_START_COLLAPSED` must be on the GROUP_START def specifically, or on the group's child params, is not stated in the header. The samples put it on the GROUP_START def. Whether the twirl state persists in saved projects is not stated.

## Q2. Do group start and group end each occupy an index?

**Yes, per the samples and the param count rule.** Each marker is a full `PF_ParamDef` added through `PF_ADD_PARAM`, so each takes one slot in the params sequence. Evidence:

**(a) Sample enums.** Both samples use an enum for param indexes that includes the group markers as separate entries, with `*_NUM_PARAMS` as the total:

- `Examples\Effect\Transformer\Transformer.h:53-61` (enum with `XFORM_INPUT = 0` ... `XFORM_NUM_PARAMS`):
  ```
  XFORM_INPUT = 0,         // line 54, value 0
  XFORM_COLORBLEND,        // line 55, value 1
  XFORM_COLOR,             // line 56, value 2
  XFORM_GROUP_BEGIN,       // line 57, value 3
  XFORM_LAYERBLEND,        // line 58, value 4
  XFORM_LAYER,             // line 59, value 5
  XFORM_GROUP_END,         // line 60, value 6
  XFORM_NUM_PARAMS         // line 61, value 7
  ```
- `Examples\Effect\Convolutrix\Convolutrix.h:53-59`:
  ```
  CONVO_INPUT = 0,                  // line 53, value 0
  CONVO_AMOUNT,                     // line 54, value 1
  CONVO_BLEND_GROUP_START,          // line 55, value 2
  CONVO_BLEND_COLOR_AMOUNT,         // line 56, value 3
  CONVO_COLOR,                      // line 57, value 4
  CONVO_BLEND_GROUP_END,            // line 58, value 5
  CONVO_NUM_PARAMS                  // line 59, value 6
  ```

**(b) Sample setup code adds the markers in order, then sets the count to the enum total.**

- `Transformer.cpp:83` `PF_ADD_TOPIC(...)` (group start) ... `Transformer.cpp:104` `PF_END_TOPIC(...)` (group end), then `Transformer.cpp:106` `out_data->num_params = XFORM_NUM_PARAMS;`
- `Convolutrix.cpp:74` `PF_ADD_TOPIC(...)`, `Convolutrix.cpp:93` `PF_END_TOPIC(...)`, and then `Convolutrix.cpp:95` `out_data->num_params = CONVO_NUM_PARAMS;`.

**(c) Header rule that the count includes everything.** `AE_Effect.h:2880-2884` (`num_params` in the PF_Cmd_PARAMS_SETUP section):
> "The calling application will sanity check the num_params field vs the times add_param is called. The implicit main layer parameter MUST be included in the parameter count."

Since the group markers are added via `add_param` (`AE_Effect.h:2763`, `PF_ADD_PARAM` with index `-1`, "add to end"), they must be included in `num_params`.

**(d) `PF_Cmd_USER_CHANGED_PARAM` `param_index`.** `AE_Effect.h:2183-2184`:
> `PF_ParamIndex param_index;` / `} PF_UserChangedParamExtra; // passed as extra for PF_Cmd_USER_CHANGED_PARAM`

`AE_Effect.h:1204-1206`: "The "extra" field will be a pointer to a PF_UserChangedParamExtra structure which contains the param_index of the changed parameter."

The index is the same `PF_ParamIndex` as the `params[]` / `PF_CHECKOUT_PARAM` index. `PF_ParamIndex` is `A_long` at `AE_Effect.h:1313`. Index convention: `AE_Effect.h:2576` and `2751`: `// 0 = input, 1..n = param`. Group markers are not stated to be skipped, and the sample enums say they are not. A group marker itself would not normally be the changed param, since it has no value. Whether AE ever sends USER_CHANGED_PARAM for a group marker is not stated.

**(e) AEGP stream indexes.** The header says the AEGP index space is the same as the effect's param index space, with 0 as the input layer:

- `Headers\AE_GeneralPlug.h:1755-1757` — `AEGP_GetEffectNumParamStreams(AEGP_EffectRefH effect_refH, A_long* num_paramsPL)` (no comment).
- `Headers\AE_GeneralPlug.h:1759-1763`:
  ```
  SPAPI A_Err (*AEGP_GetNewEffectStreamByIndex)(
      AEGP_PluginID aegp_plugin_id,
      AEGP_EffectRefH effect_refH,
      PF_ParamIndex
          param_index, /* >> valid in range [0 to AEGP_GetEffectNumParamStreams - 1], where 0 is the effect's input layer */
      AEGP_StreamRefH* streamPH); /* << must be disposed by caller! */
  ```
  A second copy of the same comment is at `AE_GeneralPlug.h:2470`.

**Not stated:** the AEGP comments do not say whether group start/end markers are counted in `AEGP_GetEffectNumParamStreams`, or whether they appear as their own stream. The text only states the range is `0 .. count-1`. Whether a group marker appears as a stream of its own, versus being represented by the group's child streams, is not stated in the headers I read. The stream-grouping enum (`AE_GeneralPlug.h:1924-1928`: `AEGP_StreamGroupingType_NONE=-1, LEAF, NAMED_GROUP, INDEXED_GROUP`) is for the newer dynamic-streams API and is not a statement about PF_Param group markers.

## Summary for the Motion Align 2 design

- Use `PF_ADD_TOPIC` / `PF_END_TOPIC` (or `PF_ADD_TOPICX`, which clears `def` for you) around the 24 Pairs params. Group start and end each take one slot in `num_params` and in the params[] index space; plan the enum accordingly (sample pattern: `GROUP_START`, children, `GROUP_END`).
- For a collapsed-by-default group: set `def.flags = PF_ParamFlag_START_COLLAPSED` (= `PF_ParamFlag_COLLAPSE_TWIRLY`, `AE_Effect.h:510`) on the GROUP_START def, and set `PF_OutFlag2_PARAM_GROUP_START_COLLAPSED_FLAG` in `out_flags2` in GLOBAL_SETUP (`AE_Effect.h:861-866`, `AE_Effect.h:1018`). Without the second bit, the header's own wording is that "all parameter groups will be collapsed by default", so the expected state should be verified in-app rather than assumed.
- Check any `PF_Cmd_USER_CHANGED_PARAM` handling against the `params[]` index, and skip group markers there (see the "Not stated" note above).

## Not stated in the headers (summary)

1. Whether `AEGP_GetEffectNumParamStreams` / `AEGP_GetNewEffectStreamByIndex` count group markers as streams.
2. Whether USER_CHANGED_PARAM can fire with a group marker's index.
3. Whether `PF_ParamFlag_START_COLLAPSED` is needed on the GROUP_START def or is also honored on other params within the group.
4. Persistence of the user's twirl state across saves.
