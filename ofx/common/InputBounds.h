#pragma once
#include "OfxCommon.h"
#include <cstring>
#include <cstdint>
#include <stdexcept>

namespace shiftloom::ofx {
// A Nuke expression on the input node is stable across temporal requests.
// The reversed default interval means the stand-alone OFX supplies its own bounds.
inline void defineBounds(const shiftloom::ofx::OfxCommon& c, OfxParamSetHandle params, bool target) {
  namespace api = shiftloom::ofx;
  for (const char* key : {target ? "targetFirst" : "sourceFirst", target ? "targetLast" : "sourceLast"}) {
    OfxPropertySetHandle field = nullptr;
    if (api::defineParam(c, params, kOfxParamTypeInteger, key, &field) != kOfxStatOK)
      throw std::runtime_error("Cannot register input bounds");
    api::setPropInt(c, field, kOfxParamPropDefault, std::strstr(key, "Last") ? -1 : 0);
    api::setParamSecretOnSet(c, field, true);
  }
}

inline bool connectedBounds(const shiftloom::ofx::OfxCommon& c, void* effect, bool target,
                     std::int64_t& first, std::int64_t& last) {
  namespace api = shiftloom::ofx;
  OfxParamSetHandle params = nullptr;
  if (api::effectParamSet(c, effect, &params) != kOfxStatOK)
    throw std::runtime_error("Cannot read input bounds");
  auto value = [&](const char* key) {
    OfxParamHandle knob = nullptr;
    int v = 0;
    if (api::getParamHandle(c, params, key, &knob) != kOfxStatOK ||
        api::getParamIntAtTime(c, knob, 0, &v) != kOfxStatOK)
      throw std::runtime_error("Cannot read connected frame range");
    return v;
  };
  first = value(target ? "targetFirst" : "sourceFirst");
  last = value(target ? "targetLast" : "sourceLast");
  if (first == 0 && last == -1) return false;
  if (last < first) throw std::runtime_error("Invalid connected frame range");
  return true;
}

}  // namespace shiftloom::ofx
