# After Effects Frame Repair .aex (plan R3.1 T16). Windows x64 only.
#
# Included from CMakeLists.txt only when SHIFTLOOM_BUILD_AE_FRAME_REPAIR=ON (default OFF). Links the shared Frame Repair core
# (shiftloom_fr_core) and the result store (shiftloom_store). Sources: after_effects_fr/FrameRepairAE.cpp and
# after_effects_fr/FrameRepairPiPL.r. Nothing here builds the frozen Motion Align effect (after_effects_b6722596/).
#
# The Adobe SDK is never copied into git. It is consumed only from the explicit -DSHIFTLOOM_AE_SDK_DIR=<...>/AfterEffectsSDK
# directory (the one that contains Examples/). No global SDK search is performed.
# Worker-script staging (plan R3.1 T21): see cmake/AfterEffectsResources.cmake and SHIFTLOOM_AE_TOOLS_DIR.

if(NOT SHIFTLOOM_BUILD_AE_FRAME_REPAIR)
  message(WARNING "cmake/AfterEffectsFrameRepair.cmake was included while SHIFTLOOM_BUILD_AE_FRAME_REPAIR is OFF")
  return()
endif()

if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "SHIFTLOOM_BUILD_AE_FRAME_REPAIR requires a native Windows x64 build (MSVC).")
endif()
if(NOT MSVC)
  message(FATAL_ERROR "SHIFTLOOM_BUILD_AE_FRAME_REPAIR requires MSVC (cl.exe is used for the PiPL preprocessing steps).")
endif()
if(NOT TARGET shiftloom_fr_core OR NOT TARGET shiftloom_store)
  message(FATAL_ERROR "SHIFTLOOM_BUILD_AE_FRAME_REPAIR requires SHIFTLOOM_BUILD_FR_CORE=ON and SHIFTLOOM_BUILD_STORE=ON.")
endif()
if(NOT SHIFTLOOM_AE_SDK_DIR)
  message(FATAL_ERROR "SHIFTLOOM_AE_SDK_DIR must name the AfterEffectsSDK directory (the one containing Examples/); "
                      "no global SDK search is performed.")
endif()

set(SHIFTLOOM_FR_AE_ADAPTER_SOURCE "${PROJECT_SOURCE_DIR}/after_effects_fr/FrameRepairAE.cpp")
set(SHIFTLOOM_FR_AE_PIPL_SOURCE "${PROJECT_SOURCE_DIR}/after_effects_fr/FrameRepairPiPL.r")
foreach(_src "${SHIFTLOOM_FR_AE_ADAPTER_SOURCE}" "${SHIFTLOOM_FR_AE_PIPL_SOURCE}")
  if(NOT EXISTS "${_src}")
    message(FATAL_ERROR "Frame Repair After Effects source is missing: ${_src}")
  endif()
endforeach()
unset(_src)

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
set(_fr_ae_win_inc "")
if(EXISTS "${SHIFTLOOM_AE_HEADERS_DIR}/Win")
  set(_fr_ae_win_inc "${SHIFTLOOM_AE_HEADERS_DIR}/Win")
endif()

enable_language(RC)

# PiPL: .r --(cl /EP)--> .rr --(PiPLtool)--> .rrc --(cl /EP)--> .rc, all under the build tree (same pipeline as the frozen effect).
foreach(_effect FrameRepair Retime)
  set(_pipl "${PROJECT_SOURCE_DIR}/after_effects_fr/${_effect}PiPL.r")
  set(_fr_ae_gen "${CMAKE_CURRENT_BINARY_DIR}/ae_${_effect}_pipl")
  file(MAKE_DIRECTORY "${_fr_ae_gen}")
  set(_fr_ae_rr  "${_fr_ae_gen}/${_effect}PiPL.rr")
  set(_fr_ae_rrc "${_fr_ae_gen}/${_effect}PiPL.rrc")
  set(_fr_ae_rc  "${_fr_ae_gen}/${_effect}PiPL.rc")
  add_custom_command(
    OUTPUT "${_fr_ae_rc}"
    COMMAND "${CMAKE_CXX_COMPILER}" /nologo /D MSWindows /EP /P "/I${SHIFTLOOM_AE_HEADERS_DIR}" "/Fi${_fr_ae_rr}" /Tp "${_pipl}"
    COMMAND "${SHIFTLOOM_AE_PIPLTOOL}" "${_fr_ae_rr}" "${_fr_ae_rrc}"
    COMMAND "${CMAKE_CXX_COMPILER}" /nologo /D MSWindows /EP /P "/Fi${_fr_ae_rc}" /Tp "${_fr_ae_rrc}"
    DEPENDS "${_pipl}" "${SHIFTLOOM_AE_PIPLTOOL}"
    WORKING_DIRECTORY "${_fr_ae_gen}"
    COMMENT "Generating After Effects ${_effect} PiPL resource"
    VERBATIM)
  set_source_files_properties("${_fr_ae_rc}" PROPERTIES GENERATED TRUE LANGUAGE RC)

  # MODULE (DLL) named Shiftloom${_effect}AE.aex. The engine comes only from the shared core and store targets.
  add_library(Shiftloom${_effect}AE MODULE "${SHIFTLOOM_FR_AE_ADAPTER_SOURCE}" "${_fr_ae_rc}")
  set_target_properties(Shiftloom${_effect}AE PROPERTIES PREFIX "" SUFFIX ".aex" OUTPUT_NAME "Shiftloom${_effect}AE")
  target_include_directories(Shiftloom${_effect}AE PRIVATE "${PROJECT_SOURCE_DIR}")
  target_include_directories(Shiftloom${_effect}AE SYSTEM PRIVATE
    "${SHIFTLOOM_AE_HEADERS_DIR}" "${SHIFTLOOM_AE_HEADERS_DIR}/SP" ${_fr_ae_win_inc} "${SHIFTLOOM_AE_UTIL_DIR}")
  target_compile_definitions(Shiftloom${_effect}AE PRIVATE MSWindows)
  target_compile_options(Shiftloom${_effect}AE PRIVATE /EHsc)
  target_link_libraries(Shiftloom${_effect}AE PRIVATE shiftloom_fr_core shiftloom_store)
  # /MD and /fp:strict come from the shared policy.
  shiftloom_ma_apply_policy(Shiftloom${_effect}AE)
endforeach()
target_compile_definitions(ShiftloomRetimeAE PRIVATE SHIFTLOOM_RETIME_AE)
unset(_pipl)
unset(_fr_ae_win_inc)
unset(_fr_ae_gen)
unset(_fr_ae_rr)
unset(_fr_ae_rrc)
unset(_fr_ae_rc)

# Packaged layout (plan R3.1 T21): the .aex lands in one staging directory under the build tree (outside git), shared
# with Motion Align 2 when that target is also enabled. FrameRepairAE.cpp rifeWorkerPath() resolves the worker beside
# the module itself: <aex dir>/rife_worker.py, so the script is staged flat beside the .aex. No runtime dependency on
# the build directory: wherever the .aex is installed, the worker must travel with it (SHIFTLOOM_AE_TOOLS_DIR empty
# = compile-only build with a warning).
set(_fr_ae_staging_dir "${CMAKE_BINARY_DIR}/staging/AfterEffects")
include(${CMAKE_CURRENT_LIST_DIR}/AfterEffectsResources.cmake)
shiftloom_ae_set_output_dirs(ShiftloomFrameRepairAE "${_fr_ae_staging_dir}")
shiftloom_ae_set_output_dirs(ShiftloomRetimeAE "${_fr_ae_staging_dir}")
shiftloom_ae_stage_tools(ShiftloomFrameRepairAE "${_fr_ae_staging_dir}" rife_worker.py)
configure_file("${PROJECT_SOURCE_DIR}/after_effects/Shiftloom.jsx"
  "${CMAKE_BINARY_DIR}/staging/ScriptUI Panels/Shiftloom.jsx" COPYONLY)
unset(_fr_ae_staging_dir)
