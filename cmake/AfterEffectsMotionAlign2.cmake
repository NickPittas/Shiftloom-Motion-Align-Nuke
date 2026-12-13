# After Effects Motion Align 2 .aex (plan R3.1 T9 stub; body owned by T17).
#
# Included from CMakeLists.txt only when SHIFTLOOM_BUILD_AE_MOTION_ALIGN2=ON (default OFF).
# Windows-only target (T17): it will link shiftloom_ma_perf and shiftloom_store and consume
# SHIFTLOOM_AE_SDK_DIR. No sources, targets, artifacts, SDK discovery or macOS behavior here.

if(NOT SHIFTLOOM_BUILD_AE_MOTION_ALIGN2)
  message(WARNING "cmake/AfterEffectsMotionAlign2.cmake was included while SHIFTLOOM_BUILD_AE_MOTION_ALIGN2 is OFF")
  return()
endif()

message(STATUS "AE Motion Align 2: T9 placeholder; T17 fills after_effects_ma2/ in this file")