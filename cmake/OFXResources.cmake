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
