# Motion Align performance port (plan R3.1 T9 stub; body owned by T13).
#
# Included from CMakeLists.txt only when SHIFTLOOM_BUILD_ENGINE_PERF=ON (default OFF).
# T13 replaces this placeholder with the real target `shiftloom_ma_perf` (port of the
# Follow Performance engine files into engine/perf/; engine/*.{h,cpp} outside engine/perf/
# stay frozen). No sources, targets, artifacts or host discovery live here.

if(NOT SHIFTLOOM_BUILD_ENGINE_PERF)
  message(WARNING "cmake/EngineFollowPerformance.cmake was included while SHIFTLOOM_BUILD_ENGINE_PERF is OFF")
  return()
endif()

message(STATUS "Motion Align perf port: T9 placeholder; T13 defines shiftloom_ma_perf in this file")