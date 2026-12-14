# Shared OFX bundle resource staging (plan R3.1 packaging §4, T21).
#
# Included by cmake/OFXFrameRepair.cmake and cmake/OFXMotionAlign.cmake.
#
# SHIFTLOOM_OFX_TOOLS_DIR: a directory supplied by the separate build owner that holds the bundled runtime scripts
# (rife_worker.py for both bundles; motion_align_face.py and motion-align-face-lock.txt for Motion Align). It is an
# explicit input only; no application path is hardcoded here. Empty (the default) builds the bundles without a
# Contents/Resources/tools directory and prints a warning, so a source-only checkout still compiles. Such a build is
# NOT a packaged bundle.
#
# Staging copies each script into <bundle>/Contents/Resources/tools/ with copy_if_different. The copy is tracked as an
# OUTPUT of a custom command that depends on the source script, so an edited script is re-staged on the next build.

include_guard(GLOBAL)

set(SHIFTLOOM_OFX_TOOLS_DIR "" CACHE PATH
  "Directory with the OFX bundle runtime scripts (rife_worker.py, and motion_align_face.py + motion-align-face-lock.txt for Motion Align). Empty = no staging.")

# shiftloom_ofx_set_config_output_dirs(<target> <bundle_dir>)
# Places the module in <bundle_dir> for every configuration. Multi-config generators (Visual Studio) would otherwise
# append a configuration subdirectory such as Release/, which is not the packaged layout.
function(shiftloom_ofx_set_config_output_dirs target bundle_dir)
  set_target_properties(${target} PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY "${bundle_dir}"
    RUNTIME_OUTPUT_DIRECTORY "${bundle_dir}")
  foreach(_cfg DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
    set_target_properties(${target} PROPERTIES
      LIBRARY_OUTPUT_DIRECTORY_${_cfg} "${bundle_dir}"
      RUNTIME_OUTPUT_DIRECTORY_${_cfg} "${bundle_dir}")
  endforeach()
endfunction()

# shiftloom_ofx_stage_tools(<target> <bundle_dir> <script>...)
# <bundle_dir> is <bundle>/Contents/<arch>; the scripts go to <bundle>/Contents/Resources/tools/.
function(shiftloom_ofx_stage_tools target bundle_dir)
  set(_scripts ${ARGN})
  if(NOT SHIFTLOOM_OFX_TOOLS_DIR)
    message(WARNING
      "${target}: SHIFTLOOM_OFX_TOOLS_DIR is empty. The bundle is built WITHOUT Contents/Resources/tools "
      "(${_scripts}). This is a compile-only build, not a packaged bundle.")
    return()
  endif()
  get_filename_component(_contents_dir "${bundle_dir}/.." ABSOLUTE)
  set(_res_dir "${_contents_dir}/Resources/tools")
  set(_outputs)
  foreach(_script IN LISTS _scripts)
    set(_src "${SHIFTLOOM_OFX_TOOLS_DIR}/${_script}")
    # The OFX RIFE client uses f32-extended-1. Pin its matching worker independently of the app.
    if(_script STREQUAL "rife_worker.py")
      set(_src "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../framerepair/rife_worker.py")
    endif()
    set(_dst "${_res_dir}/${_script}")
    if(NOT EXISTS "${_src}")
      message(WARNING "${target}: ${_src} is missing; ${_script} will NOT be staged into the bundle.")
      continue()
    endif()
    add_custom_command(
      OUTPUT "${_dst}"
      COMMAND ${CMAKE_COMMAND} -E make_directory "${_res_dir}"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_src}" "${_dst}"
      DEPENDS "${_src}"
      VERBATIM)
    list(APPEND _outputs "${_dst}")
  endforeach()
  if(_outputs)
    add_custom_target(${target}_resources ALL DEPENDS ${_outputs})
    add_dependencies(${target} ${target}_resources)
  endif()
endfunction()

# shiftloom_ofx_stage_opencv_runtime(<target> <bundle_dir>)
# Linux-only portable OFX packaging (prerelease 4429407 fix). The EL8-built OpenCV 4.12.0 shared
# libraries the bundles link are absent on a target host, and the baked link-path RUNPATH
# (/opt/ma-opencv/lib64) does not exist there either. For Linux shared-OpenCV builds this function
#   1. bakes a literal $ORIGIN RUNPATH into the module (BUILD_WITH_INSTALL_RPATH applies it to the
#      build-tree module as well) and drops the absolute link-path RUNPATH, and
#   2. copies the three OpenCV libraries (opencv_core, opencv_imgproc, opencv_video) as real bytes
#      under their exact SONAME file names (libopencv_*.so.412) into <bundle_dir> (Contents/<arch>,
#      beside the .ofx), tracked as build outputs via copy_if_different; no symlinks.
# The SONAME names come from the imported targets' IMPORTED_SONAME properties. Generator expressions
# are used for the source bytes ($<TARGET_FILE:...>); the OUTPUT list is a configure-time path
# because CMake does not evaluate generator expressions in add_custom_command OUTPUT.
# Windows, macOS and static OpenCV builds are untouched. The OpenCV LICENSE and third-party
# notices are a packaging handoff reported at configure time, not vendored into the bundle.
function(shiftloom_ofx_stage_opencv_runtime target bundle_dir)
  if(WIN32 OR APPLE)
    return()
  endif()

  set(_outputs)
  set(_locations)
  foreach(_opencv IN ITEMS opencv_core opencv_imgproc opencv_video)
    if(NOT TARGET ${_opencv})
      message(FATAL_ERROR
        "${target}: Linux OFX runtime staging requires the imported OpenCV target ${_opencv} "
        "(the 4.12.0 config package located by cmake/Dependencies.cmake).")
    endif()
    get_target_property(_loc ${_opencv} IMPORTED_LOCATION)
    if(NOT _loc)
      get_target_property(_loc ${_opencv} IMPORTED_LOCATION_RELEASE)
    endif()
    if(NOT _loc OR NOT EXISTS "${_loc}")
      message(FATAL_ERROR
        "${target}: imported OpenCV target ${_opencv} has no usable IMPORTED_LOCATION.")
    endif()
    # Static OpenCV builds are left untouched: nothing to stage beside the module and no OpenCV
    # RUNPATH to redirect.
    if(NOT _loc MATCHES "\\.so(\\.[0-9.]+)?$")
      message(STATUS "${target}: ${_opencv} is not a shared library (${_loc}); no OpenCV runtime staging.")
      return()
    endif()
    get_target_property(_soname ${_opencv} IMPORTED_SONAME)
    if(NOT _soname)
      get_target_property(_soname ${_opencv} IMPORTED_SONAME_RELEASE)
    endif()
    if(NOT _soname)
      message(FATAL_ERROR
        "${target}: imported OpenCV target ${_opencv} has no SONAME property; cannot stage it beside the module.")
    endif()
    set(_dst "${bundle_dir}/${_soname}")
    add_custom_command(
      OUTPUT "${_dst}"
      COMMAND ${CMAKE_COMMAND} -E make_directory "${bundle_dir}"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:${_opencv}>" "${_dst}"
      DEPENDS "${_loc}"
      VERBATIM)
    list(APPEND _outputs "${_dst}")
    list(APPEND _locations "${_loc}")
  endforeach()

  # Literal $ORIGIN (no shell expansion), applied at link time to the build-tree module too.
  set_target_properties(${target} PROPERTIES
    BUILD_WITH_INSTALL_RPATH TRUE
    INSTALL_RPATH "$ORIGIN"
    INSTALL_RPATH_USE_LINK_PATH FALSE)

  add_custom_target(${target}_opencv_runtime ALL DEPENDS ${_outputs})
  add_dependencies(${target} ${target}_opencv_runtime)

  # Packaging handoff, not vendoring: the distributed bundle must carry the OpenCV 4.12.0 LICENSE
  # (Apache 2.0) and the third-party notices shipped with the OpenCV install
  # (<prefix>/share/licenses/opencv4). Staging deliberately does not copy them into the bundle.
  list(GET _locations 0 _first_loc)
  get_filename_component(_opencv_prefix "${_first_loc}/../.." ABSOLUTE)
  message(STATUS "${target}: staged OpenCV runtime beside the module: ${_outputs}; "
    "packaging must include the OpenCV LICENSE and notices from ${_opencv_prefix}.")
endfunction()
