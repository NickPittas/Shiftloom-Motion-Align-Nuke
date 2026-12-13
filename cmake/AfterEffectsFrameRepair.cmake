# After Effects Frame Repair .aex (plan R3.1 T9 stub; body owned by T16).
#
# Included from CMakeLists.txt only when SHIFTLOOM_BUILD_AE_FRAME_REPAIR=ON (default OFF).
# Windows-only target (T16): it will link shiftloom_fr_core and shiftloom_store and consume
# SHIFTLOOM_AE_SDK_DIR. No sources, targets, artifacts, SDK discovery or macOS behavior here.

if(NOT SHIFTLOOM_BUILD_AE_FRAME_REPAIR)
  message(WARNING "cmake/AfterEffectsFrameRepair.cmake was included while SHIFTLOOM_BUILD_AE_FRAME_REPAIR is OFF")
  return()
endif()

message(STATUS "AE Frame Repair: T9 placeholder; T16 fills after_effects_fr/ in this file")