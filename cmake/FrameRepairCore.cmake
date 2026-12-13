# Frame Repair core library (plan R3.1 T9 stub; body owned by T11).
#
# Included from CMakeLists.txt only when SHIFTLOOM_BUILD_FR_CORE=ON (default OFF).
# T11 replaces this placeholder with the real host-agnostic analyse/generate target
# `shiftloom_fr_core` (FFmpeg + RIFE worker engines, no fallback). No sources, targets,
# artifacts or host discovery live here; nothing links this yet.

if(NOT SHIFTLOOM_BUILD_FR_CORE)
  message(WARNING "cmake/FrameRepairCore.cmake was included while SHIFTLOOM_BUILD_FR_CORE is OFF")
  return()
endif()

message(STATUS "Frame Repair core: T9 placeholder; T11 defines shiftloom_fr_core in this file")