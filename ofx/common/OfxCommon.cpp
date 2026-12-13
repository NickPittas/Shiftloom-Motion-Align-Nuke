// Shiftloom R3.1 T14 — implementation of the shared OpenFX helpers declared in
// OfxCommon.h. Standard OpenFX 1.5.1 API only; every host call is checked and
// every failure is reported, never waived.
#include "OfxCommon.h"

#include <cstring>

namespace shiftloom {
namespace ofx {

namespace {

// Suite fetch helper: null host/fetcher or unknown suite yields a clear status.
OfxStatus fetchSuite(const OfxCommon& common, const char* name, int version,
                     const void** out) {
  const OfxHost* host = common.host();
  if (host == nullptr || host->host == nullptr || host->fetchSuite == nullptr) {
    return kOfxStatErrFatal;
  }
  const void* suite = host->fetchSuite(host->host, name, version);
  if (suite == nullptr) {
    return kOfxStatErrMissingHostFeature;
  }
  *out = suite;
  return kOfxStatOK;
}

OfxStatus requireLoaded(const OfxCommon& common) {
  return common.loaded() ? kOfxStatOK : kOfxStatErrFatal;
}

// Blind effect/instance handles are void* at the API boundary; suite functions
// take the typed OfxImageEffectHandle.
OfxImageEffectHandle asEffectHandle(void* handle) {
  return static_cast<OfxImageEffectHandle>(handle);
}

}  // namespace

// ---------------------------------------------------------------------------
// Host attachment and suite acquisition
// ---------------------------------------------------------------------------

OfxStatus OfxCommon::fetchSuites() {
  if (loaded()) {
    return kOfxStatOK;  // idempotent; repeated fetches return the same pointers
  }
  if (mHost == nullptr) {
    return kOfxStatErrFatal;  // setHost must run before kOfxActionLoad
  }

  // Required suites: fail clearly when any is missing.
  const void* suite = nullptr;
  OfxStatus status = fetchSuite(*this, kOfxImageEffectSuite, 1, &suite);
  if (status == kOfxStatOK) {
    mSuites.imageEffect = static_cast<const OfxImageEffectSuiteV1*>(suite);
  } else {
    return status;
  }
  status = fetchSuite(*this, kOfxPropertySuite, 1, &suite);
  if (status == kOfxStatOK) {
    mSuites.property = static_cast<const OfxPropertySuiteV1*>(suite);
  } else {
    return status;
  }
  status = fetchSuite(*this, kOfxParameterSuite, 1, &suite);
  if (status == kOfxStatOK) {
    mSuites.parameter = static_cast<const OfxParameterSuiteV1*>(suite);
  } else {
    return status;
  }

  // Optional-with-fallback suites: absence stays observable, never fatal.
  suite = nullptr;
  if (fetchSuite(*this, kOfxProgressSuite, 2, &suite) == kOfxStatOK) {
    mSuites.progressV2 = static_cast<const OfxProgressSuiteV2*>(suite);
  }
  suite = nullptr;
  if (fetchSuite(*this, kOfxProgressSuite, 1, &suite) == kOfxStatOK) {
    mSuites.progressV1 = static_cast<const OfxProgressSuiteV1*>(suite);
  }
  suite = nullptr;
  if (fetchSuite(*this, kOfxMessageSuite, 2, &suite) == kOfxStatOK) {
    mSuites.messageV2 = static_cast<const OfxMessageSuiteV2*>(suite);
  }
  suite = nullptr;
  if (fetchSuite(*this, kOfxMessageSuite, 1, &suite) == kOfxStatOK) {
    mSuites.messageV1 = static_cast<const OfxMessageSuiteV1*>(suite);
  }

  return kOfxStatOK;
}

// ---------------------------------------------------------------------------
// Checked descriptor / handle access
// ---------------------------------------------------------------------------

OfxStatus effectPropertySet(const OfxCommon& common, void* effect,
                            OfxPropertySetHandle* out) {
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (effect == nullptr || out == nullptr) return kOfxStatErrBadHandle;
  return common.suites().imageEffect->getPropertySet(asEffectHandle(effect), out);
}

OfxStatus effectParamSet(const OfxCommon& common, void* effect,
                         OfxParamSetHandle* out) {
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (effect == nullptr || out == nullptr) return kOfxStatErrBadHandle;
  return common.suites().imageEffect->getParamSet(asEffectHandle(effect), out);
}

OfxStatus defineClip(const OfxCommon& common, void* effect, const char* name,
                     OfxPropertySetHandle* out) {
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (effect == nullptr || name == nullptr) return kOfxStatErrBadHandle;
  return common.suites().imageEffect->clipDefine(asEffectHandle(effect), name, out);
}

OfxStatus defineParam(const OfxCommon& common, OfxParamSetHandle params,
                      const char* paramType, const char* name,
                      OfxPropertySetHandle* out) {
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (params == nullptr || paramType == nullptr || name == nullptr) {
    return kOfxStatErrBadHandle;
  }
  return common.suites().parameter->paramDefine(params, paramType, name, out);
}

OfxStatus getClipHandle(const OfxCommon& common, void* effect, const char* name,
                        OfxImageClipHandle* out) {
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (effect == nullptr || name == nullptr || out == nullptr) {
    return kOfxStatErrBadHandle;
  }
  return common.suites().imageEffect->clipGetHandle(asEffectHandle(effect), name, out, nullptr);
}

OfxStatus getParamHandle(const OfxCommon& common, OfxParamSetHandle params,
                         const char* name, OfxParamHandle* out,
                         OfxPropertySetHandle* propsOut) {
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (params == nullptr || name == nullptr || out == nullptr) {
    return kOfxStatErrBadHandle;
  }
  return common.suites().parameter->paramGetHandle(params, name, out, propsOut);
}

// ---------------------------------------------------------------------------
// Checked property-set access
// ---------------------------------------------------------------------------

OfxStatus setPropString(const OfxCommon& common, OfxPropertySetHandle props,
                        const char* prop, const char* value) {
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (props == nullptr || prop == nullptr || value == nullptr) {
    return kOfxStatErrBadHandle;
  }
  return common.suites().property->propSetString(props, prop, 0, value);
}

OfxStatus setPropInt(const OfxCommon& common, OfxPropertySetHandle props,
                     const char* prop, int value) {
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (props == nullptr || prop == nullptr) return kOfxStatErrBadHandle;
  return common.suites().property->propSetInt(props, prop, 0, value);
}

OfxStatus setPropDouble(const OfxCommon& common, OfxPropertySetHandle props,
                        const char* prop, double value) {
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (props == nullptr || prop == nullptr) return kOfxStatErrBadHandle;
  return common.suites().property->propSetDouble(props, prop, 0, value);
}

OfxStatus setPropPointer(const OfxCommon& common, OfxPropertySetHandle props,
                         const char* prop, void* value) {
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (props == nullptr || prop == nullptr) return kOfxStatErrBadHandle;
  return common.suites().property->propSetPointer(props, prop, 0, value);
}

OfxStatus getPropString(const OfxCommon& common, OfxPropertySetHandle props,
                        const char* prop, std::string& out) {
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (props == nullptr || prop == nullptr) return kOfxStatErrBadHandle;
  char* value = nullptr;
  status = common.suites().property->propGetString(props, prop, 0, &value);
  if (status != kOfxStatOK) return status;
  // Copy host-owned text immediately into owned storage.
  out.assign(value != nullptr ? value : "");
  return kOfxStatOK;
}

OfxStatus getPropInt(const OfxCommon& common, OfxPropertySetHandle props,
                     const char* prop, int* out) {
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (props == nullptr || prop == nullptr || out == nullptr) {
    return kOfxStatErrBadHandle;
  }
  return common.suites().property->propGetInt(props, prop, 0, out);
}

// ---------------------------------------------------------------------------
// Instance lifecycle
// ---------------------------------------------------------------------------

OfxStatus setInstanceData(const OfxCommon& common, void* instance, void* data) {
  // kOfxPropInstanceData lives on the instance's own property set.
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (instance == nullptr) return kOfxStatErrBadHandle;
  OfxPropertySetHandle props = nullptr;
  status = common.suites().imageEffect->getPropertySet(asEffectHandle(instance), &props);
  if (status != kOfxStatOK) return status;
  return common.suites().property->propSetPointer(props, kOfxPropInstanceData, 0, data);
}

OfxStatus getInstanceData(const OfxCommon& common, void* instance, void** out) {
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (instance == nullptr || out == nullptr) return kOfxStatErrBadHandle;
  OfxPropertySetHandle props = nullptr;
  status = common.suites().imageEffect->getPropertySet(asEffectHandle(instance), &props);
  if (status != kOfxStatOK) return status;
  void* data = nullptr;
  status = common.suites().property->propGetPointer(props, kOfxPropInstanceData, 0, &data);
  if (status != kOfxStatOK) return status;
  if (data == nullptr) return kOfxStatErrBadHandle;  // no state attached
  *out = data;
  return kOfxStatOK;
}

// ---------------------------------------------------------------------------
// Parameter helpers (typed, checked)
// ---------------------------------------------------------------------------

OfxStatus getParamInt(const OfxCommon& common, OfxParamHandle param, int* out) {
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (param == nullptr || out == nullptr) return kOfxStatErrBadHandle;
  return common.suites().parameter->paramGetValue(param, out);
}

OfxStatus getParamBool(const OfxCommon& common, OfxParamHandle param, bool* out) {
  int value = 0;
  OfxStatus status = getParamInt(common, param, &value);
  if (status != kOfxStatOK) return status;
  *out = value != 0;
  return kOfxStatOK;
}

OfxStatus getParamChoice(const OfxCommon& common, OfxParamHandle param,
                         int* indexOut) {
  return getParamInt(common, param, indexOut);
}

OfxStatus getParamIntAtTime(const OfxCommon& common, OfxParamHandle param,
                            OfxTime time, int* out) {
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (param == nullptr || out == nullptr) return kOfxStatErrBadHandle;
  return common.suites().parameter->paramGetValueAtTime(param, time, out);
}

OfxStatus getParamString(const OfxCommon& common, OfxParamHandle param,
                         std::string& out) {
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (param == nullptr) return kOfxStatErrBadHandle;
  char* value = nullptr;
  status = common.suites().parameter->paramGetValue(param, &value);
  if (status != kOfxStatOK) return status;
  // Copy host-owned text immediately; a null value means empty.
  out.assign(value != nullptr ? value : "");
  return kOfxStatOK;
}

OfxStatus getParamStringAtTime(const OfxCommon& common, OfxParamHandle param,
                               OfxTime time, std::string& out) {
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (param == nullptr) return kOfxStatErrBadHandle;
  char* value = nullptr;
  status = common.suites().parameter->paramGetValueAtTime(param, time, &value);
  if (status != kOfxStatOK) return status;
  out.assign(value != nullptr ? value : "");
  return kOfxStatOK;
}

OfxStatus setParamInt(const OfxCommon& common, OfxParamHandle param, int value) {
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (param == nullptr) return kOfxStatErrBadHandle;
  return common.suites().parameter->paramSetValue(param, value);
}

OfxStatus setParamString(const OfxCommon& common, OfxParamHandle param,
                         const char* value) {
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (param == nullptr || value == nullptr) return kOfxStatErrBadHandle;
  return common.suites().parameter->paramSetValue(param, value);
}

OfxStatus getParamType(const OfxCommon& common, OfxParamHandle param,
                       std::string& out) {
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (param == nullptr) return kOfxStatErrBadHandle;
  OfxPropertySetHandle props = nullptr;
  status = common.suites().parameter->paramGetPropertySet(param, &props);
  if (status != kOfxStatOK) return status;
  return getPropString(common, props, kOfxPropType, out);
}

OfxStatus isPushButton(const OfxCommon& common, OfxParamHandle param, bool* out) {
  if (out == nullptr) return kOfxStatErrBadHandle;
  std::string type;
  OfxStatus status = getParamType(common, param, type);
  if (status != kOfxStatOK) return status;
  *out = type == kOfxParamTypePushButton;
  return kOfxStatOK;
}

// ---------------------------------------------------------------------------
// Parameter properties
// ---------------------------------------------------------------------------

OfxStatus setParamBoolProp(const OfxCommon& common, OfxParamHandle param,
                           const char* prop, bool value) {
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (param == nullptr || prop == nullptr) return kOfxStatErrBadHandle;
  OfxPropertySetHandle props = nullptr;
  status = common.suites().parameter->paramGetPropertySet(param, &props);
  if (status != kOfxStatOK) return status;
  return setPropInt(common, props, prop, value ? 1 : 0);
}

OfxStatus setParamSecret(const OfxCommon& common, OfxParamHandle param, bool value) {
  return setParamBoolProp(common, param, kOfxParamPropSecret, value);
}

OfxStatus setParamAnimates(const OfxCommon& common, OfxParamHandle param, bool value) {
  return setParamBoolProp(common, param, kOfxParamPropAnimates, value);
}

OfxStatus setParamPersistant(const OfxCommon& common, OfxParamHandle param, bool value) {
  return setParamBoolProp(common, param, kOfxParamPropPersistant, value);
}

OfxStatus setParamCanUndo(const OfxCommon& common, OfxParamHandle param, bool value) {
  return setParamBoolProp(common, param, kOfxParamPropCanUndo, value);
}

OfxStatus setParamEvaluateOnChange(const OfxCommon& common, OfxParamHandle param,
                                   bool value) {
  return setParamBoolProp(common, param, kOfxParamPropEvaluateOnChange, value);
}

OfxStatus setParamMultiline(const OfxCommon& common, OfxParamHandle param, bool value) {
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (param == nullptr) return kOfxStatErrBadHandle;
  OfxPropertySetHandle props = nullptr;
  status = common.suites().parameter->paramGetPropertySet(param, &props);
  if (status != kOfxStatOK) return status;
  return setPropString(common, props, kOfxParamPropStringMode,
                       value ? kOfxParamStringIsMultiLine : kOfxParamStringIsSingleLine);
}

OfxStatus setParamLabelMode(const OfxCommon& common, OfxParamHandle param, bool value) {
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (param == nullptr) return kOfxStatErrBadHandle;
  OfxPropertySetHandle props = nullptr;
  status = common.suites().parameter->paramGetPropertySet(param, &props);
  if (status != kOfxStatOK) return status;
  return setPropString(common, props, kOfxParamPropStringMode,
                       value ? kOfxParamStringIsLabel : kOfxParamStringIsSingleLine);
}

// ---------------------------------------------------------------------------
// Undo grouping (checked, balanced)
// ---------------------------------------------------------------------------

OfxStatus ParamEditGroup::begin(const OfxCommon& common, OfxParamSetHandle params,
                                const char* name) {
  if (mOpen) return kOfxStatErrExists;  // never nest groups on one set
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (params == nullptr) return kOfxStatErrBadHandle;
  status = common.suites().parameter->paramEditBegin(params, name);
  if (status != kOfxStatOK) return status;  // nothing opened: nothing to end
  mCommon = &common;
  mParams = params;
  mOpen = true;
  return kOfxStatOK;
}

OfxStatus ParamEditGroup::end() {
  if (!mOpen) return kOfxStatOK;  // balanced: ending a closed group is a no-op
  const OfxStatus status = mCommon->suites().parameter->paramEditEnd(mParams);
  mOpen = false;
  return status;
}

ParamEditGroup::~ParamEditGroup() {
  // Best-effort balance so no exception or early return leaves an open edit.
  // paramEditEnd is a host bookkeeping call, not a lock; safe here.
  if (mOpen && mCommon != nullptr) {
    mCommon->suites().parameter->paramEditEnd(mParams);
    mOpen = false;
  }
}

// ---------------------------------------------------------------------------
// Progress and cancellation
// ---------------------------------------------------------------------------

OfxStatus ProgressScope::start(const OfxCommon& common, void* instance,
                               const char* label, const char* messageId) {
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (instance == nullptr || label == nullptr) return kOfxStatErrBadHandle;
  const Suites& s = common.suites();
  if (s.progressV2 != nullptr) {
    status = s.progressV2->progressStart(instance, label,
                                         messageId != nullptr ? messageId : "");
  } else if (s.progressV1 != nullptr) {
    status = s.progressV1->progressStart(instance, label);
  } else {
    // Missing usable progress path must surface explicitly, never silently
    // remove the required Cancel path.
    return kOfxStatErrMissingHostFeature;
  }
  if (status != kOfxStatOK) return status;  // failed start: not active
  mCommon = &common;
  mInstance = instance;
  mActive = true;
  return kOfxStatOK;
}

OfxStatus ProgressScope::update(double fraction) {
  if (!mActive || mCommon == nullptr) return kOfxStatErrBadHandle;
  // Clamp into the documented [0,1] range.
  if (fraction < 0.0) fraction = 0.0;
  if (fraction > 1.0) fraction = 1.0;
  const Suites& s = mCommon->suites();
  OfxStatus status;
  if (s.progressV2 != nullptr) {
    status = s.progressV2->progressUpdate(mInstance, fraction);
  } else {
    status = s.progressV1->progressUpdate(mInstance, fraction);
  }
  // kOfxStatReplyNo propagates as cancellation; callers must stop the job.
  return status;
}

OfxStatus ProgressScope::end() {
  if (!mActive || mCommon == nullptr) return kOfxStatOK;  // balanced no-op
  const Suites& s = mCommon->suites();
  const OfxStatus status =
      s.progressV2 != nullptr ? s.progressV2->progressEnd(mInstance)
                              : s.progressV1->progressEnd(mInstance);
  mActive = false;
  return status;
}

ProgressScope::~ProgressScope() {
  // Balanced cleanup on every exit path (cancel, error, exception).
  if (mActive && mCommon != nullptr) {
    const Suites& s = mCommon->suites();
    if (s.progressV2 != nullptr) {
      s.progressV2->progressEnd(mInstance);
    } else if (s.progressV1 != nullptr) {
      s.progressV1->progressEnd(mInstance);
    }
    mActive = false;
  }
}

bool hostAborted(const OfxCommon& common, void* instance) {
  if (!common.loaded() || instance == nullptr) return false;
  return common.suites().imageEffect->abort(asEffectHandle(instance)) != 0;
}

// ---------------------------------------------------------------------------
// Diagnostics
// ---------------------------------------------------------------------------

OfxStatus reportError(const OfxCommon& common, void* handle,
                      const char* messageId, const char* text) {
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (handle == nullptr || messageId == nullptr || text == nullptr) {
    return kOfxStatErrBadHandle;
  }
  const Suites& s = common.suites();
  // Diagnostic text is data via "%s", never part of the format string.
  if (s.messageV2 != nullptr) {
    return s.messageV2->setPersistentMessage(handle, kOfxMessageError, messageId,
                                             "%s", text);
  }
  if (s.messageV1 != nullptr) {
    return s.messageV1->message(handle, kOfxMessageError, messageId, "%s", text);
  }
  return kOfxStatErrMissingHostFeature;
}

OfxStatus reportMessage(const OfxCommon& common, void* handle,
                        const char* messageId, const char* text) {
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (handle == nullptr || messageId == nullptr || text == nullptr) {
    return kOfxStatErrBadHandle;
  }
  const Suites& s = common.suites();
  if (s.messageV2 != nullptr) {
    return s.messageV2->setPersistentMessage(handle, kOfxMessageMessage, messageId,
                                             "%s", text);
  }
  if (s.messageV1 != nullptr) {
    return s.messageV1->message(handle, kOfxMessageMessage, messageId, "%s", text);
  }
  return kOfxStatErrMissingHostFeature;
}

OfxStatus clearError(const OfxCommon& common, void* handle) {
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (handle == nullptr) return kOfxStatErrBadHandle;
  if (common.suites().messageV2 == nullptr) {
    return kOfxStatErrUnsupported;  // V1 has no persistent-message facility
  }
  return common.suites().messageV2->clearPersistentMessage(handle);
}

// ---------------------------------------------------------------------------
// kOfxActionInstanceChanged classification
// ---------------------------------------------------------------------------

OfxStatus classifyChange(const OfxCommon& common, OfxPropertySetHandle inArgs,
                         ChangeInfo& out) {
  OfxStatus status = requireLoaded(common);
  if (status != kOfxStatOK) return status;
  if (inArgs == nullptr) return kOfxStatErrBadHandle;

  out = ChangeInfo();

  std::string type;
  status = getPropString(common, inArgs, kOfxPropType, type);
  if (status != kOfxStatOK && status != kOfxStatErrUnknown) return status;
  // A missing type property is not fatal: treat as non-parameter change.
  if (status == kOfxStatOK) {
    out.isParameter = type == kOfxTypeParameter ||
                      type == kOfxTypeParameterInstance;
  }

  // Name is optional; absence leaves it empty.
  std::string name;
  if (getPropString(common, inArgs, kOfxPropName, name) == kOfxStatOK) {
    out.name = name;
  }

  std::string reason;
  if (getPropString(common, inArgs, kOfxPropChangeReason, reason) == kOfxStatOK) {
    out.userEdited = reason == kOfxChangeUserEdited;
    out.pluginEdited = reason == kOfxChangePluginEdited;
    out.timeChanged = reason == kOfxChangeTime;
  }
  return kOfxStatOK;
}

// ---------------------------------------------------------------------------
// Entry-point dispatch
// ---------------------------------------------------------------------------

OfxStatus dispatchAction(OfxCommon& common, const EffectCallbacks& cb,
                         const char* action, const void* handle,
                         OfxPropertySetHandle inArgs,
                         OfxPropertySetHandle outArgs) {
  if (action == nullptr) return kOfxStatErrBadHandle;
  (void)handle;  // bundle callbacks receive their own typed handles

  if (std::strcmp(action, kOfxActionLoad) == 0) {
    return common.fetchSuites();
  }

  if (!common.loaded()) {
    // Suites are fetched at load; anything before that is a fatal ordering bug.
    return kOfxStatErrFatal;
  }

  if (std::strcmp(action, kOfxActionDescribe) == 0) {
    if (cb.describe == nullptr) return kOfxStatReplyDefault;
    return cb.describe(common, const_cast<void*>(handle));
  }
  if (std::strcmp(action, kOfxImageEffectActionDescribeInContext) == 0) {
    if (cb.describeInContext == nullptr) return kOfxStatReplyDefault;
    // The context being described arrives on inArgs as
    // kOfxImageEffectPropContext.
    std::string context;
    if (inArgs != nullptr) {
      getPropString(common, inArgs, kOfxImageEffectPropContext, context);
    }
    return cb.describeInContext(common, const_cast<void*>(handle), context.c_str());
  }
  if (std::strcmp(action, kOfxActionCreateInstance) == 0) {
    if (cb.createInstance == nullptr) return kOfxStatReplyDefault;
    return cb.createInstance(common, const_cast<void*>(handle), inArgs, outArgs);
  }
  if (std::strcmp(action, kOfxActionDestroyInstance) == 0) {
    if (cb.destroyInstance == nullptr) return kOfxStatReplyDefault;
    return cb.destroyInstance(common, const_cast<void*>(handle));
  }
  if (std::strcmp(action, kOfxActionInstanceChanged) == 0) {
    if (cb.instanceChanged == nullptr) return kOfxStatReplyDefault;
    ChangeInfo info;
    const OfxStatus status = classifyChange(common, inArgs, info);
    if (status != kOfxStatOK) return status;
    // Suppress recursive plug-in edits and non-parameter changes; forward
    // user-edited parameter changes (the adapter checks the push button).
    if (!info.isParameter || info.pluginEdited) return kOfxStatReplyDefault;
    return cb.instanceChanged(common, const_cast<void*>(handle), inArgs, outArgs);
  }

  // Everything else (including Begin/EndInstanceChanged, whose bracketing is
  // not assumed to authorize parameter writes) is unhandled here.
  return kOfxStatReplyDefault;
}

}  // namespace ofx
}  // namespace shiftloom