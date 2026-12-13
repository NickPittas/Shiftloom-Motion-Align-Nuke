# Nuke 17.1 OFX Motion Align bundle (plan R3.1 T19).
#
# Included from CMakeLists.txt only when SHIFTLOOM_BUILD_OFX_MOTION_ALIGN=ON (default OFF).
# Builds ShiftloomMotionAlign.ofx.bundle with Contents/Linux-x86-64/ShiftloomMotionAlign.ofx (Linux) or
# Contents/Win64/ShiftloomMotionAlign.ofx (Windows). It links the shared OFX plumbing (shiftloom_ofx_common, T14), the
# Motion Align engine port (shiftloom_ma_perf, T13), the Frame Repair core (shiftloom_fr_core, T11) and the result
# store (shiftloom_store, T12). Position-independent, single-view standard OFX, no DDImage, NDK or host runtime.

if(NOT SHIFTLOOM_BUILD_OFX_MOTION_ALIGN)
  message(WARNING "cmake/OFXMotionAlign.cmake was included while SHIFTLOOM_BUILD_OFX_MOTION_ALIGN is OFF")
  return()
endif()

foreach(_shiftloom_required IN ITEMS shiftloom_ofx_common shiftloom_ma_perf shiftloom_fr_core shiftloom_store)
  if(NOT TARGET ${_shiftloom_required})
    message(FATAL_ERROR
      "SHIFTLOOM_BUILD_OFX_MOTION_ALIGN=ON requires ${_shiftloom_required}: configure with "
      "-DSHIFTLOOM_BUILD_OFX=ON -DSHIFTLOOM_BUILD_ENGINE_PERF=ON -DSHIFTLOOM_BUILD_FR_CORE=ON -DSHIFTLOOM_BUILD_STORE=ON.")
  endif()
endforeach()

include(${CMAKE_CURRENT_LIST_DIR}/OFXResources.cmake)

add_library(shiftloom_ofx_motion_align MODULE ofx/MotionAlignOfx.cpp)
set_target_properties(shiftloom_ofx_motion_align PROPERTIES
  OUTPUT_NAME "ShiftloomMotionAlign"
  PREFIX ""
  SUFFIX ".ofx"
  POSITION_INDEPENDENT_CODE ON
  # Exported entry points (OfxGetNumberOfPlugins, OfxGetPlugin) must keep default visibility; the linked static
  # libraries stay hidden and resolve inside this one module.
  CXX_VISIBILITY_PRESET default
  VISIBILITY_INLINES_HIDDEN ON)

if(WIN32)
  set(_shiftloom_ofx_arch "Win64")
elseif(APPLE)
  message(FATAL_ERROR "ShiftloomMotionAlign.ofx.bundle: macOS layout is not part of this module (Linux x86-64 and Windows x64 only).")
else()
  set(_shiftloom_ofx_arch "Linux-x86-64")
endif()
set(_shiftloom_ofx_bundle_dir "${CMAKE_BINARY_DIR}/ShiftloomMotionAlign.ofx.bundle/Contents/${_shiftloom_ofx_arch}")
# Per-configuration output dirs: the .ofx lands directly in Contents/<arch> for every configuration, with no Release/.
shiftloom_ofx_set_config_output_dirs(shiftloom_ofx_motion_align "${_shiftloom_ofx_bundle_dir}")

target_link_libraries(shiftloom_ofx_motion_align PRIVATE
  shiftloom_ofx_common
  shiftloom_ma_perf
  shiftloom_fr_core
  shiftloom_store)

shiftloom_ma_apply_policy(shiftloom_ofx_motion_align)

# Runtime scripts: rife_worker.py (FrameRepairPlugin workerScriptPath), and the face worker plus its wheel lock
# (engine/perf/Face.cpp appFaceProvision reads them from the tools directory).
shiftloom_ofx_stage_tools(shiftloom_ofx_motion_align "${_shiftloom_ofx_bundle_dir}"
  rife_worker.py motion_align_face.py motion-align-face-lock.txt)

# Portable Linux bundle: stage the OpenCV 4.12.0 shared libraries beside the .ofx under their exact
# .so.412 names and bake a literal $ORIGIN RUNPATH (Linux-only; Windows/static untouched).
shiftloom_ofx_stage_opencv_runtime(shiftloom_ofx_motion_align "${_shiftloom_ofx_bundle_dir}")
