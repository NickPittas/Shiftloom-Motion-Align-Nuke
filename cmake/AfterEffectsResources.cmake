# Shared AE worker-script staging (plan R3.1 packaging §4, T21).
#
# Included by cmake/AfterEffectsFrameRepair.cmake and cmake/AfterEffectsMotionAlign2.cmake.
#
# SHIFTLOOM_AE_TOOLS_DIR enables packaging and supplies the face worker and lock.
# Rife.cpp uses the shared plug-in worker bundled with its sources. The app
# worker uses another transport and cannot be substituted by basename.
# An empty tools directory setting selects a compile-only build.
#
# Staging copies each script exactly (verbatim original bytes) beside/under the target's .aex output directory
# with copy_if_different. The copy is tracked as an OUTPUT of a custom command that depends on the source script,
# so an edited script is re-staged on the next build. Every staged path differs between the two effects (Frame
# Repair stages <aex_dir>/rife_worker.py; Motion Align 2 stages <aex_dir>/tools/...), so no two custom commands
# ever write the same output and there is no duplicate-output race.

include_guard(GLOBAL)

set(SHIFTLOOM_AE_TOOLS_DIR "${CMAKE_CURRENT_LIST_DIR}/../runtime" CACHE PATH
  "Directory with motion_align_face.py and motion-align-face-lock.txt for Motion Align 2. Empty = no staging (compile-only).")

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
# Each staged path is relative to the AEX output directory.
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
  # Only the installer reads setup assets. Never install dependencies on host load.
  # Give every distinct destination exactly one writer, even in parallel builds.
  get_filename_component(_stage_dir "${aex_dir}" ABSOLUTE)
  if(WIN32)
    string(TOLOWER "${_stage_dir}" _stage_dir)
  endif()
  string(SHA256 _stage_id "${_stage_dir}")
  set(_setup_target "shiftloom_runtime_setup_${_stage_id}")
  if(NOT TARGET ${_setup_target})
    set(_setup_outputs)
    foreach(_file setup.py rife_setup.py rife-runtime-lock.txt vfi_setup.py vfi-runtime-lock.txt motion_align_face.py motion-align-face-lock.txt motion_align_pose.py motion-align-pose-provenance.txt)
      if(_file STREQUAL "motion_align_face.py" OR _file STREQUAL "motion-align-face-lock.txt" OR _file STREQUAL "motion_align_pose.py" OR _file STREQUAL "motion-align-pose-provenance.txt")
        set(_input "${SHIFTLOOM_AE_TOOLS_DIR}/${_file}")
      else()
        set(_input "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../runtime/${_file}")
      endif()
      if(NOT EXISTS "${_input}")
        message(FATAL_ERROR "${target}: required setup file is missing: ${_input}")
      endif()
      set(_output "${aex_dir}/runtime/${_file}")
      add_custom_command(OUTPUT "${_output}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${aex_dir}/runtime"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_input}" "${_output}"
        DEPENDS "${_input}" VERBATIM)
      list(APPEND _setup_outputs "${_output}")
    endforeach()
    add_custom_target(${_setup_target} DEPENDS ${_setup_outputs})
  endif()
  add_dependencies(${target} ${_setup_target})
  set(_outputs)
  foreach(_script IN LISTS _scripts)
    get_filename_component(_src_name "${_script}" NAME)
    if(_src_name STREQUAL "rife_worker.py" OR _src_name STREQUAL "vfi_worker.py")
      set(_src "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../framerepair/${_src_name}")
    else()
      set(_src "${SHIFTLOOM_AE_TOOLS_DIR}/${_src_name}")
    endif()
    set(_dst "${aex_dir}/${_script}")
    if(NOT EXISTS "${_src}")
      message(FATAL_ERROR
        "${target}: required worker script is missing: ${_src}")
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
