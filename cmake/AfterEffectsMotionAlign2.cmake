# After Effects Motion Align 2 .aex (plan R3.1 T17).
#
# Included from CMakeLists.txt only when SHIFTLOOM_BUILD_AE_MOTION_ALIGN2=ON (default OFF).
# Windows x64 / MSVC only. The Adobe SDK is never copied into git: it is consumed only from the explicit
# -DSHIFTLOOM_AE_SDK_DIR=<...>/AfterEffectsSDK directory (the one that contains Examples/). No global SDK search.
# The effect links the shared Motion Align performance port, the Frame Repair core (RIFE client) and the result store.
# Worker-script staging (plan R3.1 T21): see cmake/AfterEffectsResources.cmake and SHIFTLOOM_AE_TOOLS_DIR.

if(NOT SHIFTLOOM_BUILD_AE_MOTION_ALIGN2)
  message(WARNING "cmake/AfterEffectsMotionAlign2.cmake was included while SHIFTLOOM_BUILD_AE_MOTION_ALIGN2 is OFF")
  return()
endif()

if(NOT WIN32 OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "SHIFTLOOM_BUILD_AE_MOTION_ALIGN2 requires a native Windows x64 build (MSVC).")
endif()
if(NOT MSVC)
  message(FATAL_ERROR "SHIFTLOOM_BUILD_AE_MOTION_ALIGN2 requires MSVC (cl.exe runs the PiPL preprocessing steps).")
endif()
if(NOT SHIFTLOOM_AE_SDK_DIR)
  message(FATAL_ERROR "SHIFTLOOM_AE_SDK_DIR must name the AfterEffectsSDK directory (the one containing Examples/); "
                      "no global SDK search is performed.")
endif()
foreach(_req shiftloom_ma_perf shiftloom_fr_core shiftloom_store)
  if(NOT TARGET ${_req})
    message(FATAL_ERROR "SHIFTLOOM_BUILD_AE_MOTION_ALIGN2 needs target ${_req}: enable SHIFTLOOM_BUILD_ENGINE_PERF, "
                        "SHIFTLOOM_BUILD_FR_CORE and SHIFTLOOM_BUILD_STORE together.")
  endif()
endforeach()
unset(_req)

set(SHIFTLOOM_AE_MA2_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/after_effects_ma2/MotionAlign2AE.cpp")
set(SHIFTLOOM_AE_MA2_PIPL_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/after_effects_ma2/MotionAlign2PiPL.r")
if(NOT EXISTS "${SHIFTLOOM_AE_MA2_SOURCE}")
  message(FATAL_ERROR "after_effects_ma2/MotionAlign2AE.cpp is missing from the source tree.")
endif()

set(SHIFTLOOM_AE_HEADERS_DIR "${SHIFTLOOM_AE_SDK_DIR}/Examples/Headers" CACHE PATH "AE SDK Headers directory")
set(SHIFTLOOM_AE_PIPLTOOL "${SHIFTLOOM_AE_SDK_DIR}/Examples/Resources/PiPLtool.exe" CACHE FILEPATH "AE SDK PiPLtool.exe")
set(SHIFTLOOM_AE_UTIL_DIR "${SHIFTLOOM_AE_SDK_DIR}/Examples/Util" CACHE PATH "AE SDK Util directory")
foreach(_p "${SHIFTLOOM_AE_HEADERS_DIR}/AEConfig.h" "${SHIFTLOOM_AE_HEADERS_DIR}/AE_EffectVers.h"
           "${SHIFTLOOM_AE_HEADERS_DIR}/SP" "${SHIFTLOOM_AE_UTIL_DIR}" "${SHIFTLOOM_AE_PIPLTOOL}")
  if(NOT EXISTS "${_p}")
    message(FATAL_ERROR "After Effects SDK path not found: ${_p} (check SHIFTLOOM_AE_SDK_DIR).")
  endif()
endforeach()
unset(_p)

enable_language(RC)

# PiPL: .r --(cl /EP)--> .rr --(PiPLtool)--> .rrc --(cl /EP)--> .rc, all under the build tree.
set(_ma2_gen "${CMAKE_CURRENT_BINARY_DIR}/ma2_pipl")
file(MAKE_DIRECTORY "${_ma2_gen}")
set(_ma2_rr  "${_ma2_gen}/MotionAlign2PiPL.rr")
set(_ma2_rrc "${_ma2_gen}/MotionAlign2PiPL.rrc")
set(_ma2_rc  "${_ma2_gen}/MotionAlign2PiPL.rc")
add_custom_command(
  OUTPUT "${_ma2_rc}"
  COMMAND "${CMAKE_CXX_COMPILER}" /nologo /D MSWindows /EP /P "/I${SHIFTLOOM_AE_HEADERS_DIR}" "/Fi${_ma2_rr}" /Tp "${SHIFTLOOM_AE_MA2_PIPL_SOURCE}"
  COMMAND "${SHIFTLOOM_AE_PIPLTOOL}" "${_ma2_rr}" "${_ma2_rrc}"
  COMMAND "${CMAKE_CXX_COMPILER}" /nologo /D MSWindows /EP /P "/Fi${_ma2_rc}" /Tp "${_ma2_rrc}"
  DEPENDS "${SHIFTLOOM_AE_MA2_PIPL_SOURCE}" "${SHIFTLOOM_AE_PIPLTOOL}"
  WORKING_DIRECTORY "${_ma2_gen}"
  COMMENT "Generating After Effects Motion Align 2 PiPL resource"
  VERBATIM)
set_source_files_properties("${_ma2_rc}" PROPERTIES GENERATED TRUE LANGUAGE RC)

add_library(ShiftloomMotionAlign2AE MODULE "${SHIFTLOOM_AE_MA2_SOURCE}" "${_ma2_rc}")
set_target_properties(ShiftloomMotionAlign2AE PROPERTIES PREFIX "" SUFFIX ".aex" OUTPUT_NAME "ShiftloomMotionAlign2AE")
target_include_directories(ShiftloomMotionAlign2AE PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(ShiftloomMotionAlign2AE SYSTEM PRIVATE
  "${SHIFTLOOM_AE_HEADERS_DIR}" "${SHIFTLOOM_AE_HEADERS_DIR}/SP" "${SHIFTLOOM_AE_UTIL_DIR}")
target_compile_definitions(ShiftloomMotionAlign2AE PRIVATE MSWindows)
target_compile_options(ShiftloomMotionAlign2AE PRIVATE /EHsc)
target_link_libraries(ShiftloomMotionAlign2AE PRIVATE shiftloom_ma_perf shiftloom_fr_core shiftloom_store)
# /MD and /fp:strict come from the shared policy (shiftloom_ma_apply_policy in cmake/Dependencies.cmake).
shiftloom_ma_apply_policy(ShiftloomMotionAlign2AE)

unset(_ma2_gen)
unset(_ma2_rr)
unset(_ma2_rrc)
unset(_ma2_rc)

# Packaged layout (plan R3.1 T21): the .aex lands in one staging directory under the build tree (outside git), shared
# with Frame Repair when that target is also enabled. Motion Align 2 resolves its worker scripts under tools/ beside
# the .aex (tools/rife_worker.py, tools/motion_align_face.py, tools/motion-align-face-lock.txt); MotionAlign2AE.cpp
# is owned by a separate writer that removes the SHIFTLOOM_TOOLS_DIR environment dependency and resolves the same
# tools/ location module-relatively. No runtime dependency on the build directory: wherever the .aex is installed,
# the tools/ directory must travel with it (SHIFTLOOM_AE_TOOLS_DIR empty = compile-only build with a warning).
set(_ma2_ae_staging_dir "${CMAKE_BINARY_DIR}/staging/AfterEffects")
include(${CMAKE_CURRENT_LIST_DIR}/AfterEffectsResources.cmake)
shiftloom_ae_set_output_dirs(ShiftloomMotionAlign2AE "${_ma2_ae_staging_dir}")
shiftloom_ae_stage_tools(ShiftloomMotionAlign2AE "${_ma2_ae_staging_dir}"
  tools/rife_worker.py tools/vfi_worker.py tools/motion_align_face.py tools/motion-align-face-lock.txt
  tools/motion_align_pose.py tools/motion-align-pose-provenance.txt)
unset(_ma2_ae_staging_dir)

# Load the dock's command hook once with AE, independently of effect instances.
set(_dock "${CMAKE_CURRENT_BINARY_DIR}/shiftloom-panel")
file(MAKE_DIRECTORY "${_dock}")
add_custom_command(OUTPUT "${_dock}/panel.rc"
  COMMAND "${CMAKE_CXX_COMPILER}" /nologo /D MSWindows /EP /P "/I${SHIFTLOOM_AE_HEADERS_DIR}" "/Fi${_dock}/panel.rr" /Tp "${CMAKE_CURRENT_SOURCE_DIR}/after_effects/PanelPiPL.r"
  COMMAND "${SHIFTLOOM_AE_PIPLTOOL}" "${_dock}/panel.rr" "${_dock}/panel.rrc"
  COMMAND "${CMAKE_CXX_COMPILER}" /nologo /D MSWindows /EP /P "/Fi${_dock}/panel.rc" /Tp "${_dock}/panel.rrc"
  DEPENDS after_effects/PanelPiPL.r VERBATIM)
add_library(ShiftloomControls MODULE after_effects/Panel.cpp "${_dock}/panel.rc")
set_target_properties(ShiftloomControls PROPERTIES PREFIX "" SUFFIX ".aex")
target_include_directories(ShiftloomControls SYSTEM PRIVATE "${SHIFTLOOM_AE_HEADERS_DIR}" "${SHIFTLOOM_AE_HEADERS_DIR}/SP" "${SHIFTLOOM_AE_UTIL_DIR}")
target_compile_definitions(ShiftloomControls PRIVATE MSWindows)
target_compile_options(ShiftloomControls PRIVATE /EHsc)
shiftloom_ma_apply_policy(ShiftloomControls)
shiftloom_ae_set_output_dirs(ShiftloomControls "${CMAKE_BINARY_DIR}/staging/AfterEffects")
add_dependencies(ShiftloomMotionAlign2AE ShiftloomControls)
unset(_dock)
