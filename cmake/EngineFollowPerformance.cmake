# Motion Align performance, reconstruction and worker clients shared by the OFX and AEX adapters (plan R3.1 T13).
# Included by the top CMakeLists after the frozen shiftloom_ma_engine target.
if(NOT SHIFTLOOM_BUILD_ENGINE_PERF)
  return()
endif()

find_package(Threads REQUIRED)

add_library(shiftloom_ma_perf STATIC
  engine/perf/Analysis.cpp
  engine/perf/Coverage.cpp
  engine/perf/Dispatch.cpp
  engine/perf/Face.cpp
  engine/perf/Features.cpp
  engine/perf/Images.cpp
  engine/perf/Json.cpp
  engine/perf/Process.cpp
  engine/perf/Reconstruction.cpp
  engine/perf/Sampling.cpp
  engine/perf/Shots.cpp
  engine/perf/Timing.cpp)
set_target_properties(shiftloom_ma_perf PROPERTIES
  POSITION_INDEPENDENT_CODE ON
  CXX_VISIBILITY_PRESET hidden
  VISIBILITY_INLINES_HIDDEN ON)
target_include_directories(shiftloom_ma_perf PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(shiftloom_ma_perf PUBLIC shiftloom_ma_engine Threads::Threads shiftloom_memory shiftloom_bridge)
shiftloom_ma_apply_policy(shiftloom_ma_perf)

# Fractional sampling uses the shared strict RIFE client (included before this file when enabled).
if(SHIFTLOOM_BUILD_FR_CORE)
  target_sources(shiftloom_ma_perf PRIVATE engine/perf/RifeBinding.cpp)
  target_link_libraries(shiftloom_ma_perf PUBLIC shiftloom_fr_core)
endif()
