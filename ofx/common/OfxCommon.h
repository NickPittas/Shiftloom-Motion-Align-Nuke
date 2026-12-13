// Shiftloom R3.1 T14 — shared OpenFX host, instance, parameter, progress and
// diagnostic helpers for the OFX effect bundles (T18 Frame Repair, T19 Motion
// Align). Standard OpenFX 1.5.1 API only (ASWF OFX_Release_1.5.1, pinned commit
// ab779510b2655b4d11a7e01e5c521f9aa8c88976). No DDImage, NDK, engine, store,
// worker, ORT or host runtime linkage.
//
// Ownership: T14 provides reusable callback plumbing and checked helpers.
// T18/T19 own the bundle exports, concrete descriptors, clip ordering,
// time/view policy and the effect operation invoked on a button press.
// No durable identity is derived from instance pointers anywhere here.
#pragma once

#include <string>

#include "ofxCore.h"
#include "ofxProperty.h"
#include "ofxParam.h"
#include "ofxImageEffect.h"
#include "ofxProgress.h"
#include "ofxMessage.h"

namespace shiftloom {
namespace ofx {

// ---------------------------------------------------------------------------
// Host attachment and suite acquisition
// ---------------------------------------------------------------------------

// Suites fetched from the host during kOfxActionLoad. A null member means that
// suite/version is unavailable. A suite is only stored when every function on
// this helper surface is present; a partially implemented suite counts as
// unavailable, so progressUsable()/messageUsable() reflect the documented
// V2-then-V1 fallback picking the usable version or staying explicitly
// unavailable.
struct Suites {
  const OfxImageEffectSuiteV1* imageEffect = nullptr;
  const OfxPropertySuiteV1* property = nullptr;
  const OfxParameterSuiteV1* parameter = nullptr;
  const OfxProgressSuiteV2* progressV2 = nullptr;
  const OfxProgressSuiteV1* progressV1 = nullptr;
  const OfxMessageSuiteV2* messageV2 = nullptr;
  const OfxMessageSuiteV1* messageV1 = nullptr;

  bool progressUsable() const { return progressV2 != nullptr || progressV1 != nullptr; }
  bool messageUsable() const { return messageV2 != nullptr || messageV1 != nullptr; }
};

// OfxPlugin::setHost stores the host pointer only and must not call OFX
// functions. fetchSuites() runs during kOfxActionLoad and checks every required
// suite; a missing required suite or unusable required capability is reported
// as a non-OK status, never silently waived.
class OfxCommon {
 public:
  void setHost(OfxHost* host) { mHost = host; }

  // Fetches ImageEffect/Property/Parameter V1 (required) and Progress/Message
  // (V2 then V1, optional but observable). Idempotent: repeated calls keep the
  // same pointers (host guarantee) and never fail once loaded.
  OfxStatus fetchSuites();

  // True once all three required suites are held.
  bool loaded() const {
    return mSuites.imageEffect != nullptr && mSuites.property != nullptr &&
           mSuites.parameter != nullptr;
  }

  const OfxHost* host() const { return mHost; }
  const Suites& suites() const { return mSuites; }

 private:
  OfxHost* mHost = nullptr;
  Suites mSuites;
};

// ---------------------------------------------------------------------------
// Checked descriptor / handle access
// ---------------------------------------------------------------------------

// Property set of an effect descriptor or instance handle.
OfxStatus effectPropertySet(const OfxCommon& common, void* effect,
                            OfxPropertySetHandle* out);
// Parameter set of an effect descriptor or instance handle.
OfxStatus effectParamSet(const OfxCommon& common, void* effect,
                         OfxParamSetHandle* out);

// Define a clip on a descriptor (describe/describeInContext). Checked.
OfxStatus defineClip(const OfxCommon& common, void* effect, const char* name,
                     OfxPropertySetHandle* out);
// Define a parameter on a parameter set. Checked.
OfxStatus defineParam(const OfxCommon& common, OfxParamSetHandle params,
                      const char* paramType, const char* name,
                      OfxPropertySetHandle* out);

// Fetch the instance handle of a clip by name. Checked; bad handle on failure.
OfxStatus getClipHandle(const OfxCommon& common, void* effect, const char* name,
                        OfxImageClipHandle* out);
// Fetch a parameter handle by name (optionally its property set). Checked.
OfxStatus getParamHandle(const OfxCommon& common, OfxParamSetHandle params,
                         const char* name, OfxParamHandle* out,
                         OfxPropertySetHandle* propsOut = nullptr);

// ---------------------------------------------------------------------------
// Checked property-set access
// ---------------------------------------------------------------------------

OfxStatus setPropString(const OfxCommon& common, OfxPropertySetHandle props,
                        const char* prop, const char* value);
OfxStatus setPropInt(const OfxCommon& common, OfxPropertySetHandle props,
                     const char* prop, int value);
OfxStatus setPropDouble(const OfxCommon& common, OfxPropertySetHandle props,
                        const char* prop, double value);
OfxStatus setPropPointer(const OfxCommon& common, OfxPropertySetHandle props,
                         const char* prop, void* value);

// Copying reads: host-owned strings are copied immediately into owned storage.
OfxStatus getPropString(const OfxCommon& common, OfxPropertySetHandle props,
                        const char* prop, std::string& out);
OfxStatus getPropInt(const OfxCommon& common, OfxPropertySetHandle props,
                     const char* prop, int* out);

// ---------------------------------------------------------------------------
// Instance lifecycle
// ---------------------------------------------------------------------------

// Attach plugin-owned state on an instance via kOfxPropInstanceData. Checked.
// The pointer is unique per instance; never derive durable identity from it.
OfxStatus setInstanceData(const OfxCommon& common, void* instance, void* data);
// Read back instance-owned state. Checked; missing pointer is kOfxStatErrBadHandle.
OfxStatus getInstanceData(const OfxCommon& common, void* instance, void** out);

// ---------------------------------------------------------------------------
// Parameter helpers (typed, checked)
// ---------------------------------------------------------------------------

// Integer-family reads (Integer, Boolean, Choice index) of the current value.
// paramGetValue is legal in kOfxActionInstanceChanged / interact actions only.
OfxStatus getParamInt(const OfxCommon& common, OfxParamHandle param, int* out);
OfxStatus getParamBool(const OfxCommon& common, OfxParamHandle param, bool* out);
OfxStatus getParamChoice(const OfxCommon& common, OfxParamHandle param, int* indexOut);

// Render-time reads use paramGetValueAtTime, never paramGetValue.
OfxStatus getParamIntAtTime(const OfxCommon& common, OfxParamHandle param,
                            OfxTime time, int* out);

// String reads copy the host-owned value immediately.
OfxStatus getParamString(const OfxCommon& common, OfxParamHandle param,
                         std::string& out);
OfxStatus getParamStringAtTime(const OfxCommon& common, OfxParamHandle param,
                               OfxTime time, std::string& out);

// Writes. Legal only in callbacks where parameter writes are permitted
// (kOfxActionInstanceChanged and documented interact actions); never in render.
// Integer, Boolean and Choice writes all pass an int.
OfxStatus setParamInt(const OfxCommon& common, OfxParamHandle param, int value);
OfxStatus setParamString(const OfxCommon& common, OfxParamHandle param,
                         const char* value);

// Parameter type of a handle ("OfxParamTypePushButton" etc.), read from
// kOfxParamPropType — kOfxPropType on a property set is the object category,
// not the parameter type. Checked copy.
OfxStatus getParamType(const OfxCommon& common, OfxParamHandle param,
                       std::string& out);
OfxStatus isPushButton(const OfxCommon& common, OfxParamHandle param, bool* out);

// ---------------------------------------------------------------------------
// Parameter properties
// ---------------------------------------------------------------------------

OfxStatus setParamBoolProp(const OfxCommon& common, OfxParamHandle param,
                           const char* prop, bool value);
OfxStatus setParamSecret(const OfxCommon& common, OfxParamHandle param, bool value);
OfxStatus setParamAnimates(const OfxCommon& common, OfxParamHandle param, bool value);
OfxStatus setParamPersistant(const OfxCommon& common, OfxParamHandle param, bool value);
OfxStatus setParamCanUndo(const OfxCommon& common, OfxParamHandle param, bool value);
OfxStatus setParamEvaluateOnChange(const OfxCommon& common, OfxParamHandle param,
                                   bool value);
// String-mode controls: multiline editing (Frames, pairs) and display-only labels
// (Status, Results folder). Setting false restores single-line mode.
OfxStatus setParamMultiline(const OfxCommon& common, OfxParamHandle param, bool value);
OfxStatus setParamLabelMode(const OfxCommon& common, OfxParamHandle param, bool value);

// Descriptor-time variants: operate directly on the property set returned by
// paramDefine. paramGetHandle is banned during describe (ofxParam.h), so these
// are the only legal way to set descriptor parameter properties such as
// animation, persistence and undo.
OfxStatus setParamPropOnSet(const OfxCommon& common, OfxPropertySetHandle props,
                            const char* prop, bool value);
OfxStatus setParamSecretOnSet(const OfxCommon& common, OfxPropertySetHandle props,
                              bool value);
OfxStatus setParamAnimatesOnSet(const OfxCommon& common, OfxPropertySetHandle props,
                                bool value);
OfxStatus setParamPersistantOnSet(const OfxCommon& common, OfxPropertySetHandle props,
                                  bool value);
OfxStatus setParamCanUndoOnSet(const OfxCommon& common, OfxPropertySetHandle props,
                               bool value);
OfxStatus setParamEvaluateOnChangeOnSet(const OfxCommon& common,
                                        OfxPropertySetHandle props, bool value);
OfxStatus setParamMultilineOnSet(const OfxCommon& common, OfxPropertySetHandle props,
                                 bool value);
OfxStatus setParamLabelModeOnSet(const OfxCommon& common, OfxPropertySetHandle props,
                                 bool value);

// ---------------------------------------------------------------------------
// Undo grouping (checked, balanced)
// ---------------------------------------------------------------------------

// RAII-balanced paramEditBegin/paramEditEnd group. Grouping is not a
// transaction: a failed write inside the group is not rolled back by the host,
// so keep one authoritative write and check every status. The destructor ends
// an open group best-effort so no path leaves an unbalanced edit.
class ParamEditGroup {
 public:
  ParamEditGroup() = default;
  ParamEditGroup(const ParamEditGroup&) = delete;
  ParamEditGroup& operator=(const ParamEditGroup&) = delete;
  ~ParamEditGroup();

  OfxStatus begin(const OfxCommon& common, OfxParamSetHandle params,
                  const char* name);
  // Ends an open group and returns the end status; safe to call twice.
  OfxStatus end();
  bool open() const { return mOpen; }

 private:
  const OfxCommon* mCommon = nullptr;
  OfxParamSetHandle mParams = nullptr;
  bool mOpen = false;
};

// ---------------------------------------------------------------------------
// Progress and cancellation
// ---------------------------------------------------------------------------

// Modal progress object. Negotiates Progress V2 then V1. A missing usable
// progress path surfaces explicitly (kOfxStatErrMissingHostFeature from start)
// and must be reported by the caller; a failed start never silently removes
// the required Cancel path.
class ProgressScope {
 public:
  ProgressScope() = default;
  ProgressScope(const ProgressScope&) = delete;
  ProgressScope& operator=(const ProgressScope&) = delete;
  ~ProgressScope();

  // messageId may be null or "" (no XML override). A repeated start is
  // rejected before reaching the host: exactly one end per success.
  // Returns non-OK on failure.
  OfxStatus start(const OfxCommon& common, void* instance, const char* label,
                  const char* messageId = nullptr);
  // Fraction clamped to [0,1]. kOfxStatReplyNo is returned as-is: the caller
  // must treat it as cancellation.
  OfxStatus update(double fraction);
  // Ends the started progress object exactly once; safe to call twice.
  OfxStatus end();
  bool active() const { return mActive; }

 private:
  const OfxCommon* mCommon = nullptr;
  void* mInstance = nullptr;
  bool mActive = false;
};

// Host abort indication via OfxImageEffectSuiteV1::abort. An additional
// cancellation signal; it does not establish a visible Cancel button.
bool hostAborted(const OfxCommon& common, void* instance);

// ---------------------------------------------------------------------------
// Diagnostics
// ---------------------------------------------------------------------------

// Log only. The action returns its failure separately. Never request a modal
// error dialog from a render callback. Use V2 where available, else V1
// message. Stable plugin message id; diagnostic text is passed as data via
// "%s", never as format. Non-OK when no usable message capability exists.
OfxStatus reportError(const OfxCommon& common, void* handle,
                      const char* messageId, const char* text);
OfxStatus reportMessage(const OfxCommon& common, void* handle,
                        const char* messageId, const char* text);
// Clear a persistent message (V2 only). kOfxStatErrUnsupported without V2.
OfxStatus clearError(const OfxCommon& common, void* handle);

// ---------------------------------------------------------------------------
// kOfxActionInstanceChanged classification
// ---------------------------------------------------------------------------

struct ChangeInfo {
  bool isParameter = false;      // kOfxPropType is a parameter type
  std::string name;              // kOfxPropName (empty if absent)
  bool userEdited = false;       // kOfxChangeUserEdited (user, undo, redo, reset)
  bool pluginEdited = false;     // kOfxChangePluginEdited: recursive plug-in write
  bool timeChanged = false;      // kOfxChangeTime
};

// Inspects kOfxPropType, kOfxPropName and kOfxPropChangeReason. Real property
// read failures propagate; a missing type or reason leaves the change
// unidentified. User-edit identification is positive: undo, redo, resets and
// restored values can carry kOfxChangeUserEdited, so the dispatcher forwards
// only positively identified user edits and never recursive plug-in changes,
// time changes or unknown reasons. The effect adapter owns the operation
// invoked.
OfxStatus classifyChange(const OfxCommon& common, OfxPropertySetHandle inArgs,
                         ChangeInfo& out);

// ---------------------------------------------------------------------------
// Entry-point dispatch
// ---------------------------------------------------------------------------

// Concrete callbacks owned by the T18/T19 bundle descriptors. A null member
// means the action is unhandled by that bundle and dispatch returns
// kOfxStatReplyDefault.
struct EffectCallbacks {
  OfxStatus (*describe)(const OfxCommon& common, void* effect);
  OfxStatus (*describeInContext)(const OfxCommon& common, void* effect,
                                 const char* context);
  OfxStatus (*createInstance)(const OfxCommon& common, void* instance,
                              OfxPropertySetHandle inArgs,
                              OfxPropertySetHandle outArgs);
  OfxStatus (*destroyInstance)(const OfxCommon& common, void* instance);
  OfxStatus (*instanceChanged)(const OfxCommon& common, void* instance,
                               OfxPropertySetHandle inArgs,
                               OfxPropertySetHandle outArgs);
};

// Routes the standard lifecycle actions. kOfxActionLoad fetches suites;
// kOfxActionInstanceChanged forwards only positively identified user-edited
// parameter changes and suppresses recursive plug-in edits, time changes and
// unknown reasons; a required property read failure propagates. Everything
// else is unhandled (kOfxStatReplyDefault). Begin/EndInstanceChanged are not
// assumed to authorize parameter writes on their own.
OfxStatus dispatchAction(OfxCommon& common, const EffectCallbacks& cb,
                         const char* action, const void* handle,
                         OfxPropertySetHandle inArgs,
                         OfxPropertySetHandle outArgs);

}  // namespace ofx
}  // namespace shiftloom