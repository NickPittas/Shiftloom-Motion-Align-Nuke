cmake_minimum_required(VERSION 3.20)
project(ShiftloomMotionAlign LANGUAGES CXX)

option(SHIFTLOOM_MA_BUILD_CLI "Build the shiftloom_motion_align import CLI" ON)
option(SHIFTLOOM_MA_BUILD_NUKE "Build the Nuke plug-in (needs the NDK; T13)" OFF)
option(SHIFTLOOM_BUILD_AE "Build the After Effects .aex plug-in (Windows x64, needs the Adobe SDK; T22)" OFF)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()
if(MSVC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")
endif()

include(cmake/Dependencies.cmake)

# One position-independent static engine target: every engine TU is compiled once with the strict flags. It links core/imgproc/video
# privately (OpenCV is never part of its interface) and keeps its symbols hidden; hosts link it and pick up the API they use.
add_library(shiftloom_ma_engine STATIC
  engine/Analysis.cpp
  engine/Calibration.cpp
  engine/ContentIdentity.cpp
  engine/FastSolve.cpp
  engine/NativeInput.cpp
  engine/Persistence.cpp
  engine/Proxy.cpp
  engine/Reconstruction.cpp)
set_target_properties(shiftloom_ma_engine PROPERTIES
  POSITION_INDEPENDENT_CODE ON
  CXX_VISIBILITY_PRESET hidden
  VISIBILITY_INLINES_HIDDEN ON)
target_include_directories(shiftloom_ma_engine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(shiftloom_ma_engine SYSTEM PRIVATE ${OpenCV_INCLUDE_DIRS})
target_link_libraries(shiftloom_ma_engine PRIVATE ${OpenCV_LIBS} ${CMAKE_DL_LIBS})
shiftloom_ma_apply_policy(shiftloom_ma_engine)

if(SHIFTLOOM_MA_BUILD_CLI)
  add_executable(shiftloom_motion_align
    cli/MotionAlignCli.cpp
    cli/RawManifest.cpp)
  target_include_directories(shiftloom_motion_align PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_include_directories(shiftloom_motion_align SYSTEM PRIVATE ${OpenCV_INCLUDE_DIRS})
  target_link_libraries(shiftloom_motion_align PRIVATE shiftloom_ma_engine ${OpenCV_LIBS})
  shiftloom_ma_apply_policy(shiftloom_motion_align)
  # Build record keys recorded in the import environment (compiler id/version come from compiler macros).
  target_compile_definitions(shiftloom_motion_align PRIVATE "SHIFTLOOM_MA_BUILD_CONFIG=\"$<CONFIG>\"")
  # bin/shiftloom_motion_align[.exe] under the build tree for every config.
  set_target_properties(shiftloom_motion_align PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
  foreach(_cfg DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
    set_target_properties(shiftloom_motion_align PROPERTIES RUNTIME_OUTPUT_DIRECTORY_${_cfg} "${CMAKE_BINARY_DIR}/bin")
  endforeach()
endif()

if(SHIFTLOOM_MA_BUILD_NUKE)
  include(cmake/Nuke.cmake)
endif()

if(SHIFTLOOM_BUILD_AE)
  include(cmake/AfterEffects.cmake)
endif()
