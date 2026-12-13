# Shared OpenFX plumbing (plan R3.1 T14): host/instance/parameter/progress/diagnostic
# helpers for the OFX effect bundles. Included from CMakeLists.txt only when
# SHIFTLOOM_BUILD_OFX=ON (default OFF); with the option off there is no SDK
# dependency at all.
#
# SDK: ASWF OpenFX OFX_Release_1.5.1, pinned commit
# ab779510b2655b4d11a7e01e5c521f9aa8c88976, header-only for this use, supplied
# via -DSHIFTLOOM_OFX_SDK_DIR=<sdk root> (headers under <root>/include). No
# global installation; no DDImage, NDK, engine, store, worker, ORT or host
# runtime linkage.

if(NOT SHIFTLOOM_BUILD_OFX)
  message(WARNING "cmake/OFX.cmake was included while SHIFTLOOM_BUILD_OFX is OFF")
  return()
endif()

if(NOT SHIFTLOOM_OFX_SDK_DIR OR SHIFTLOOM_OFX_SDK_DIR STREQUAL "")
  message(FATAL_ERROR
    "SHIFTLOOM_BUILD_OFX=ON requires SHIFTLOOM_OFX_SDK_DIR naming the OpenFX 1.5.1 SDK root "
    "(ASWF OFX_Release_1.5.1, commit ab779510b2655b4d11a7e01e5c521f9aa8c88976; headers under <root>/include).")
endif()

set(_shiftloom_ofx_include "${SHIFTLOOM_OFX_SDK_DIR}/include")
# Required list covers the headers this surface includes directly plus the
# transitive SDK headers they pull in (ofxInteract.h, ofxMemory.h,
# ofxMultiThread.h), so an incomplete SDK root fails configuration clearly.
foreach(_shiftloom_ofx_header IN ITEMS
    ofxCore.h ofxProperty.h ofxParam.h ofxImageEffect.h ofxProgress.h ofxMessage.h
    ofxInteract.h ofxMemory.h ofxMultiThread.h)
  if(NOT EXISTS "${_shiftloom_ofx_include}/${_shiftloom_ofx_header}")
    message(FATAL_ERROR
      "OpenFX SDK header missing: ${_shiftloom_ofx_include}/${_shiftloom_ofx_header}. "
      "SHIFTLOOM_OFX_SDK_DIR='${SHIFTLOOM_OFX_SDK_DIR}' is not a valid OpenFX 1.5.1 SDK root.")
  endif()
endforeach()

add_library(shiftloom_ofx_common STATIC ofx/common/OfxCommon.cpp)
set_target_properties(shiftloom_ofx_common PROPERTIES
  POSITION_INDEPENDENT_CODE ON
  CXX_VISIBILITY_PRESET hidden
  VISIBILITY_INLINES_HIDDEN ON)
# PUBLIC: consumers (T18/T19 bundles) include ofx/common/OfxCommon.h, which
# exposes the standard SDK headers; the SDK is header-only here.
target_include_directories(shiftloom_ofx_common PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/ofx/common)
target_include_directories(shiftloom_ofx_common SYSTEM PUBLIC "${_shiftloom_ofx_include}")
# Windows x64 Release: /MD (MultiThreadedDLL) via policy, /EHsc and /fp:strict
# per the R3.1 platform requirements; strict FP on the compiler side too.
if(MSVC)
  target_compile_options(shiftloom_ofx_common PRIVATE /EHsc)
endif()
shiftloom_ma_apply_policy(shiftloom_ofx_common)