# Nuke 17.1 plug-in target (plan R6 sec. 8.1 / T13). Included only when SHIFTLOOM_MA_BUILD_NUKE=ON.
#
# The NDK is consumed only from the explicit -DNuke_DIR=<Nuke install>/cmake config directory (no global search).
# The module links libDDImage from the same install so every host symbol it uses is resolved at link time
# (--no-undefined on Linux); it is a MODULE with no "lib" prefix, as add_nuke_plugin defines.

find_package(Nuke CONFIG REQUIRED NO_DEFAULT_PATH)
get_filename_component(SHIFTLOOM_MA_NUKE_ROOT "${Nuke_DIR}" DIRECTORY)
find_library(SHIFTLOOM_MA_DDIMAGE DDImage PATHS "${SHIFTLOOM_MA_NUKE_ROOT}" NO_DEFAULT_PATH REQUIRED)

add_nuke_plugin(ShiftloomMotionAlignNuke17_1
  nuke/Plugin.cpp
  nuke/MotionAlignNuke.cpp)
target_include_directories(ShiftloomMotionAlignNuke17_1 PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
# Engine TUs come only from the shared PIC static target (compiled once, hidden visibility, OpenCV private). Loading the module
# runs no fast-policy initialization and sets no OpenCV or host setting; only an explicit initializeFastPolicy() call does.
# The Analyze solve runs on a helper thread (std::thread) so the Analyze thread can drive host progress and cancel.
find_package(Threads REQUIRED)
target_link_libraries(ShiftloomMotionAlignNuke17_1 PRIVATE shiftloom_ma_engine "${SHIFTLOOM_MA_DDIMAGE}" Threads::Threads)
shiftloom_ma_apply_policy(ShiftloomMotionAlignNuke17_1)
if(UNIX AND NOT APPLE)
  # Private shared OpenCV bundle beside the module: literal $ORIGIN runpath (module-relative loader recipe) and the three
  # private libraries copied next to the module under their sonames. Nothing is installed outside the build/package folder.
  set_target_properties(ShiftloomMotionAlignNuke17_1 PROPERTIES
    BUILD_WITH_INSTALL_RPATH ON
    INSTALL_RPATH "$ORIGIN"
    INSTALL_RPATH_USE_LINK_PATH OFF)
  target_link_options(ShiftloomMotionAlignNuke17_1 PRIVATE -Wl,--enable-new-dtags)
  foreach(_cvlib opencv_core opencv_imgproc opencv_video)
    add_custom_command(TARGET ShiftloomMotionAlignNuke17_1 POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_SONAME_FILE:${_cvlib}>" "$<TARGET_FILE_DIR:ShiftloomMotionAlignNuke17_1>/"
      VERBATIM)
  endforeach()
  unset(_cvlib)
  target_compile_definitions(ShiftloomMotionAlignNuke17_1 PRIVATE _GLIBCXX_USE_CXX11_ABI=1)
  target_compile_options(ShiftloomMotionAlignNuke17_1 PRIVATE -Wno-deprecated-declarations)
  target_link_options(ShiftloomMotionAlignNuke17_1 PRIVATE -Wl,--no-undefined)
endif()
if(MSVC)
  # Nuke SDK headers (fnVC.h) require C++ exception handling; scoped to this target only.
  target_compile_options(ShiftloomMotionAlignNuke17_1 PRIVATE /EHsc)
endif()

# Both classes share this module and one capture permit. Fast-only builds
# have no Rust or Frame Repair dependencies.
if(SHIFTLOOM_BUILD_FR_CORE)
  target_sources(ShiftloomMotionAlignNuke17_1 PRIVATE nuke/RepairSource.cpp nuke/FrameRepairNuke.cpp)
  target_link_libraries(ShiftloomMotionAlignNuke17_1 PRIVATE shiftloom_fr_core)
endif()

if(TARGET shiftloom_fr_core AND TARGET shiftloom_store)
  target_sources(ShiftloomMotionAlignNuke17_1 PRIVATE nuke/RepairResults.cpp nuke/Retime.cpp)
  target_compile_definitions(ShiftloomMotionAlignNuke17_1 PRIVATE SHIFTLOOM_NUKE_REPAIR_RESULTS)
  if(UNIX AND NOT APPLE)
    set_property(TARGET ShiftloomMotionAlignNuke17_1 APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/nuke/menu.py")
    foreach(_node ShiftloomMotionAlign ShiftloomFrameRepairNDK ShiftloomRetime)
      add_custom_command(TARGET ShiftloomMotionAlignNuke17_1 POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E create_symlink "$<TARGET_FILE_NAME:ShiftloomMotionAlignNuke17_1>"
          "$<TARGET_FILE_DIR:ShiftloomMotionAlignNuke17_1>/${_node}.so" VERBATIM)
    endforeach()
    add_custom_command(TARGET ShiftloomMotionAlignNuke17_1 POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/nuke/menu.py"
        "$<TARGET_FILE_DIR:ShiftloomMotionAlignNuke17_1>/menu.py" VERBATIM)
  endif()
  target_link_libraries(ShiftloomMotionAlignNuke17_1 PRIVATE shiftloom_store)
  add_custom_command(TARGET ShiftloomMotionAlignNuke17_1 POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:ShiftloomMotionAlignNuke17_1>/tools"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/framerepair/rife_worker.py"
      "$<TARGET_FILE_DIR:ShiftloomMotionAlignNuke17_1>/tools/rife_worker.py"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/framerepair/vfi_worker.py"
      "$<TARGET_FILE_DIR:ShiftloomMotionAlignNuke17_1>/tools/vfi_worker.py" VERBATIM)
endif()

if(TARGET shiftloom_ma_perf AND TARGET shiftloom_fr_core)
  target_sources(ShiftloomMotionAlignNuke17_1 PRIVATE nuke/FollowNuke.cpp)
  target_link_libraries(ShiftloomMotionAlignNuke17_1 PRIVATE shiftloom_ma_perf)
  target_compile_definitions(ShiftloomMotionAlignNuke17_1 PRIVATE SHIFTLOOM_NUKE_FOLLOW)
  set_property(TARGET ShiftloomMotionAlignNuke17_1 APPEND PROPERTY LINK_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/runtime/motion_align_face.py"
    "${CMAKE_CURRENT_SOURCE_DIR}/runtime/motion_align_pose.py")
  add_custom_command(TARGET ShiftloomMotionAlignNuke17_1 POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:ShiftloomMotionAlignNuke17_1>/tools"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "${CMAKE_CURRENT_SOURCE_DIR}/runtime/motion_align_face.py"
      "${CMAKE_CURRENT_SOURCE_DIR}/runtime/motion-align-face-lock.txt"
      "${CMAKE_CURRENT_SOURCE_DIR}/runtime/motion_align_pose.py"
      "${CMAKE_CURRENT_SOURCE_DIR}/runtime/motion-align-pose-provenance.txt"
      "$<TARGET_FILE_DIR:ShiftloomMotionAlignNuke17_1>/tools" VERBATIM)
endif()

# Ship the native dock beside the module on NUKE_PATH. Keep its imports
# separate from the legacy OFX panel, which may be installed alongside it.
set(_panel_dir "$<TARGET_FILE_DIR:ShiftloomMotionAlignNuke17_1>/shiftloom_native")
foreach(_panel_file native.py widgets.py results.py)
  set(_source "${CMAKE_CURRENT_SOURCE_DIR}/nuke/Shiftloom/${_panel_file}")
  set_property(TARGET ShiftloomMotionAlignNuke17_1 APPEND PROPERTY LINK_DEPENDS "${_source}")
  add_custom_command(TARGET ShiftloomMotionAlignNuke17_1 POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${_panel_dir}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_source}" "${_panel_dir}/${_panel_file}" VERBATIM)
endforeach()
