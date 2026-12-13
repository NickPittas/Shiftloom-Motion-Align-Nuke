# Nuke OFX Frame Repair bundle (plan R3.1 T18).
#
# Included from CMakeLists.txt only when SHIFTLOOM_BUILD_OFX_FRAME_REPAIR=ON (default OFF). It needs the
# shared OpenFX plumbing (shiftloom_ofx_common, SHIFTLOOM_BUILD_OFX), the Frame Repair core
# (shiftloom_fr_core, SHIFTLOOM_BUILD_FR_CORE) and the result store (shiftloom_store, SHIFTLOOM_BUILD_STORE).
#
# Output: ShiftloomFrameRepair.ofx.bundle/Contents/<arch>/ShiftloomFrameRepair.ofx, with <arch> Linux-x86-64
# or Win64. The packaged RIFE worker is expected at Contents/Resources/tools/rife_worker.py (packaging step).

if(NOT SHIFTLOOM_BUILD_OFX_FRAME_REPAIR)
  message(WARNING "cmake/OFXFrameRepair.cmake was included while SHIFTLOOM_BUILD_OFX_FRAME_REPAIR is OFF")
  return()
endif()

foreach(_shiftloom_fr_required IN ITEMS shiftloom_ofx_common shiftloom_fr_core shiftloom_store)
  if(NOT TARGET ${_shiftloom_fr_required})
    message(FATAL_ERROR
      "SHIFTLOOM_BUILD_OFX_FRAME_REPAIR=ON requires SHIFTLOOM_BUILD_OFX, SHIFTLOOM_BUILD_FR_CORE and "
      "SHIFTLOOM_BUILD_STORE (missing target ${_shiftloom_fr_required}).")
  endif()
endforeach()

if(WIN32)
  set(_shiftloom_ofx_arch "Win64")
else()
  set(_shiftloom_ofx_arch "Linux-x86-64")
endif()
set(_shiftloom_ofx_bundle_dir
  "${CMAKE_BINARY_DIR}/ShiftloomFrameRepair.ofx.bundle/Contents/${_shiftloom_ofx_arch}")

add_library(shiftloom_ofx_frame_repair MODULE
  ofx/FrameRepair/FrameRepairClips.cpp
  ofx/FrameRepair/FrameRepairPlugin.cpp)

include(${CMAKE_CURRENT_LIST_DIR}/OFXResources.cmake)

set_target_properties(shiftloom_ofx_frame_repair PROPERTIES
  PREFIX ""
  SUFFIX ".ofx"
  OUTPUT_NAME "ShiftloomFrameRepair"
  POSITION_INDEPENDENT_CODE ON
  CXX_VISIBILITY_PRESET hidden
  VISIBILITY_INLINES_HIDDEN ON)
# Per-configuration output dirs: the .ofx lands directly in Contents/<arch> for every configuration, with no Release/.
shiftloom_ofx_set_config_output_dirs(shiftloom_ofx_frame_repair "${_shiftloom_ofx_bundle_dir}")

target_link_libraries(shiftloom_ofx_frame_repair PRIVATE
  shiftloom_ofx_common
  shiftloom_fr_core
  shiftloom_store
  ${CMAKE_DL_LIBS})
shiftloom_ma_apply_policy(shiftloom_ofx_frame_repair)

# Runtime script read by FrameRepairPlugin workerScriptPath(): <bundle>/Contents/Resources/tools/rife_worker.py.
shiftloom_ofx_stage_tools(shiftloom_ofx_frame_repair "${_shiftloom_ofx_bundle_dir}" rife_worker.py)

# Portable Linux bundle: stage the OpenCV 4.12.0 shared libraries beside the .ofx under their exact
# .so.412 names and bake a literal $ORIGIN RUNPATH (Linux-only; Windows/static untouched).
shiftloom_ofx_stage_opencv_runtime(shiftloom_ofx_frame_repair "${_shiftloom_ofx_bundle_dir}")
