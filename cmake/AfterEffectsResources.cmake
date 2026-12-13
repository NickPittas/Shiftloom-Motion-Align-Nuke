# Shared AE worker-script staging (plan R3.1 packaging §4, T21).
#
# Included by cmake/AfterEffectsFrameRepair.cmake and cmake/AfterEffectsMotionAlign2.cmake.
#
# SHIFTLOOM_AE_TOOLS_DIR: a directory supplied by the separate build owner that holds the bundled runtime worker
# scripts: rife_worker.py (Frame Repair, staged beside its .aex), and rife_worker.py, motion_align_face.py and
# motion-align-face-lock.txt (Motion Align 2, staged under tools/ beside its .aex). It is an explicit input only;
# no application or developer path is hardcoded here and nothing is copied into git. Empty (the default) builds
# the .aex without staged worker scripts and prints a warning, so a source-only checkout still compiles. Such a
# build is NOT a packaged effect. When the directory IS supplied, a missing script is a hard configure error.
#
# Staging copies each script exactly (verbatim original bytes) beside/under the target's .aex output directory
# with copy_if_different. The copy is tracked as an OUTPUT of a custom command that depends on the source script,
# so an edited script is re-staged on the next build. Every staged path differs between the two effects (Frame
# Repair stages <aex_dir>/rife_worker.py; Motion Align 2 stages <aex_dir>/tools/...), so no two custom commands
# ever write the same output and there is no duplicate-output race.

include_guard(GLOBAL)

set(SHIFTLOOM_AE_TOOLS_DIR "" CACHE PATH
  "Directory with the AE worker scripts (rife_worker.py; plus motion_align_face.py and motion-align-face-lock.txt for Motion Align 2). Empty = no staging (compile-only).")

# shiftloom_ae_set_output_dirs(<target> <aex_dir>)
# Places the .aex directly in <aex_dir> for every configuration. Multi-config generators (Visual Studio) would
# otherwise append a configuration subdirectory such as Release/, which is not the packaged layout.
function(shiftloom_ae_set_output_dirs target aex_dir)
  set_target_properties(${target} PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY "${aex_dir}"
    RUNTIME_OUTPUT_DIRECTORY "${aex_dir}")
  foreach(_cfg DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
    set_target_properties(${target} PROPERTIES
      LIBRARY_OUTPUT_DIRECTORY_${_cfg} "${aex_dir}"
      RUNTIME_OUTPUT_DIRECTORY_${_cfg} "${aex_dir}")
  endforeach()
endfunction()

# shiftloom_ae_stage_tools(<target> <aex_dir> <script>...)
# <script> is a path relative to <aex_dir> (e.g. rife_worker.py or tools/rife_worker.py); each script is copied
# verbatim from ${SHIFTLOOM_AE_TOOLS_DIR}/<file name of script> to <aex_dir>/<script>. SHIFTLOOM_AE_TOOLS_DIR is a
# flat directory: every script resides directly inside it under its file name, even when the staged relative path
# carries a tools/ prefix (Motion Align 2 supplies tools/rife_worker.py while the directory already IS the tools
# directory), so the source is resolved by file name only and the output keeps the full relative path.
function(shiftloom_ae_stage_tools target aex_dir)
  set(_scripts ${ARGN})
  if(NOT SHIFTLOOM_AE_TOOLS_DIR)
    message(WARNING
      "${target}: SHIFTLOOM_AE_TOOLS_DIR is empty. The .aex is built WITHOUT staged worker scripts "
      "(${_scripts}). This is a compile-only build, not a packaged effect.")
    return()
  endif()
  if(NOT IS_DIRECTORY "${SHIFTLOOM_AE_TOOLS_DIR}")
    message(FATAL_ERROR
      "${target}: SHIFTLOOM_AE_TOOLS_DIR is not a directory: ${SHIFTLOOM_AE_TOOLS_DIR}")
  endif()
  set(_outputs)
  foreach(_script IN LISTS _scripts)
    get_filename_component(_src_name "${_script}" NAME)
    set(_src "${SHIFTLOOM_AE_TOOLS_DIR}/${_src_name}")
    set(_dst "${aex_dir}/${_script}")
    if(NOT EXISTS "${_src}")
      message(FATAL_ERROR
        "${target}: required worker script is missing from SHIFTLOOM_AE_TOOLS_DIR: ${_src}")
    endif()
    get_filename_component(_dst_dir "${_dst}" DIRECTORY)
    add_custom_command(
      OUTPUT "${_dst}"
      COMMAND ${CMAKE_COMMAND} -E make_directory "${_dst_dir}"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_src}" "${_dst}"
      DEPENDS "${_src}"
      VERBATIM)
    list(APPEND _outputs "${_dst}")
  endforeach()
  if(_outputs)
    add_custom_target(${target}_ae_resources ALL DEPENDS ${_outputs})
    add_dependencies(${target} ${target}_ae_resources)
  endif()
endfunction()
