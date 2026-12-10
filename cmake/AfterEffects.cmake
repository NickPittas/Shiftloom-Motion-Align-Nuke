# After Effects 26.5 plug-in target (SDK 13.29), Windows x64 only (T22). Included only when SHIFTLOOM_BUILD_AE=ON.
#
# The Adobe SDK is never copied into git: it is consumed only from the explicit -DSHIFTLOOM_AE_SDK_DIR=<...>/AfterEffectsSDK
# (the directory that contains Examples/). Tool paths below default from it and can each be overridden in the cache.
# The adapter source after_effects/MotionAlignAE.cpp is a separate deliverable; configuring with the option ON before it
# exists stops with a clear error. Nothing here builds a stand-in.

if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "SHIFTLOOM_BUILD_AE requires a native Windows x64 build (MSVC).")
endif()
if(NOT MSVC)
  message(FATAL_ERROR "SHIFTLOOM_BUILD_AE requires MSVC (cl.exe is used for the PiPL preprocessing steps).")
endif()
if(NOT SHIFTLOOM_AE_SDK_DIR)
  message(FATAL_ERROR "SHIFTLOOM_AE_SDK_DIR must name the AfterEffectsSDK directory (the one containing Examples/); "
                      "no global SDK search is performed.")
endif()

set(SHIFTLOOM_AE_ADAPTER_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/after_effects/MotionAlignAE.cpp")
set(SHIFTLOOM_AE_PIPL_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/after_effects/MotionAlignPiPL.r")
if(NOT EXISTS "${SHIFTLOOM_AE_ADAPTER_SOURCE}")
  message(FATAL_ERROR "after_effects/MotionAlignAE.cpp (the adapter) is not present; it is delivered separately.")
endif()

set(SHIFTLOOM_AE_HEADERS_DIR "${SHIFTLOOM_AE_SDK_DIR}/Examples/Headers" CACHE PATH "AE SDK Headers directory")
set(SHIFTLOOM_AE_PIPLTOOL "${SHIFTLOOM_AE_SDK_DIR}/Examples/Resources/PiPLtool.exe" CACHE FILEPATH "AE SDK PiPLtool.exe")
set(SHIFTLOOM_AE_UTIL_DIR "${SHIFTLOOM_AE_SDK_DIR}/Examples/Util" CACHE PATH "AE SDK Util directory")
foreach(_p "${SHIFTLOOM_AE_HEADERS_DIR}/AEConfig.h" "${SHIFTLOOM_AE_HEADERS_DIR}/AE_EffectVers.h"
           "${SHIFTLOOM_AE_HEADERS_DIR}/SP" "${SHIFTLOOM_AE_UTIL_DIR}" "${SHIFTLOOM_AE_PIPLTOOL}")
  if(NOT EXISTS "${_p}")
    message(FATAL_ERROR "After Effects SDK path not found: ${_p} (check SHIFTLOOM_AE_SDK_DIR / SHIFTLOOM_AE_* overrides).")
  endif()
endforeach()
unset(_p)
# Headers/Win is absent in SDK 27: an extra include directory only when present.
set(_ae_win_inc "")
if(EXISTS "${SHIFTLOOM_AE_HEADERS_DIR}/Win")
  set(_ae_win_inc "${SHIFTLOOM_AE_HEADERS_DIR}/Win")
endif()

enable_language(RC)

# PiPL: .r --(cl /EP)--> .rr --(PiPLtool)--> .rrc --(cl /EP)--> .rc, all under the build tree. Arguments are passed with
# VERBATIM so directories and files containing spaces are quoted by CMake.
set(_ae_gen "${CMAKE_CURRENT_BINARY_DIR}/ae_pipl")
file(MAKE_DIRECTORY "${_ae_gen}")
set(_ae_rr  "${_ae_gen}/MotionAlignPiPL.rr")
set(_ae_rrc "${_ae_gen}/MotionAlignPiPL.rrc")
set(_ae_rc  "${_ae_gen}/MotionAlignPiPL.rc")
add_custom_command(
  OUTPUT "${_ae_rc}"
  COMMAND "${CMAKE_CXX_COMPILER}" /nologo /D MSWindows /EP /P "/I${SHIFTLOOM_AE_HEADERS_DIR}" "/Fi${_ae_rr}" /Tp "${SHIFTLOOM_AE_PIPL_SOURCE}"
  COMMAND "${SHIFTLOOM_AE_PIPLTOOL}" "${_ae_rr}" "${_ae_rrc}"
  COMMAND "${CMAKE_CXX_COMPILER}" /nologo /D MSWindows /EP /P "/Fi${_ae_rc}" /Tp "${_ae_rrc}"
  DEPENDS "${SHIFTLOOM_AE_PIPL_SOURCE}" "${SHIFTLOOM_AE_PIPLTOOL}"
  WORKING_DIRECTORY "${_ae_gen}"
  COMMENT "Generating After Effects PiPL resource"
  VERBATIM)
set_source_files_properties("${_ae_rc}" PROPERTIES GENERATED TRUE LANGUAGE RC)

# MODULE (DLL) named ShiftloomMotionAlignAE.aex. Engine comes only from the shared static target; OpenCV stays private to it.
add_library(ShiftloomMotionAlignAE MODULE "${SHIFTLOOM_AE_ADAPTER_SOURCE}" "${_ae_rc}")
set_target_properties(ShiftloomMotionAlignAE PROPERTIES PREFIX "" SUFFIX ".aex" OUTPUT_NAME "ShiftloomMotionAlignAE")
target_include_directories(ShiftloomMotionAlignAE PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(ShiftloomMotionAlignAE SYSTEM PRIVATE
  "${SHIFTLOOM_AE_HEADERS_DIR}" "${SHIFTLOOM_AE_HEADERS_DIR}/SP" ${_ae_win_inc} "${SHIFTLOOM_AE_UTIL_DIR}")
target_compile_definitions(ShiftloomMotionAlignAE PRIVATE MSWindows)
target_compile_options(ShiftloomMotionAlignAE PRIVATE /EHsc)
target_link_libraries(ShiftloomMotionAlignAE PRIVATE shiftloom_ma_engine)
# /MD and /fp:strict come from the shared policy (no GPU / UTF8-27 flag, no CLI or OpenFX).
shiftloom_ma_apply_policy(ShiftloomMotionAlignAE)
unset(_ae_win_inc)
unset(_ae_gen)
unset(_ae_rr)
unset(_ae_rrc)
unset(_ae_rc)
