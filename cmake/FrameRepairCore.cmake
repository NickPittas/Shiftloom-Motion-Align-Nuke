# Frame Repair core library (plan R3.1 T11).
#
# Included from CMakeLists.txt only when SHIFTLOOM_BUILD_FR_CORE=ON (default OFF).
# Host-agnostic analyse/generate (framerepair/FrameRepair.h) and the strict RIFE
# client (framerepair/Rife.h). Engines: FFmpeg from PATH and the app's pinned
# RIFE worker; NVML is loaded at run time, nothing links the CUDA toolkit.

if(NOT SHIFTLOOM_BUILD_FR_CORE)
  message(WARNING "cmake/FrameRepairCore.cmake was included while SHIFTLOOM_BUILD_FR_CORE is OFF")
  return()
endif()

set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)

add_library(shiftloom_fr_core STATIC
  framerepair/Analysis.cpp
  framerepair/Composite.cpp
  framerepair/Ffmpeg.cpp
  framerepair/Generate.cpp
  framerepair/Process.cpp
  framerepair/Raster.cpp
  framerepair/Requests.cpp
  framerepair/Rife.cpp
  cli/RawManifest.cpp)  # the repo's strict JSON value (profile and worker events)
set_target_properties(shiftloom_fr_core PROPERTIES
  POSITION_INDEPENDENT_CODE ON
  CXX_VISIBILITY_PRESET hidden
  VISIBILITY_INLINES_HIDDEN ON)
target_include_directories(shiftloom_fr_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(shiftloom_fr_core PUBLIC shiftloom_ma_engine Threads::Threads shiftloom_memory shiftloom_bridge PRIVATE ${CMAKE_DL_LIBS})
shiftloom_ma_apply_policy(shiftloom_fr_core)
