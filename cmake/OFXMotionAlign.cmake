# Nuke OFX Motion Align (plan R3.1 T9 stub; body owned by T19).
#
# Included from CMakeLists.txt only when SHIFTLOOM_BUILD_OFX_MOTION_ALIGN=ON (default OFF).
# Linux and Windows OFX module (T19): it will link shiftloom_ma_perf, shiftloom_store and
# the shared OFX plumbing from cmake/OFX.cmake (T14). No sources, targets, artifacts or
# host discovery live here.

if(NOT SHIFTLOOM_BUILD_OFX_MOTION_ALIGN)
  message(WARNING "cmake/OFXMotionAlign.cmake was included while SHIFTLOOM_BUILD_OFX_MOTION_ALIGN is OFF")
  return()
endif()

message(STATUS "OFX Motion Align: T9 placeholder; T19 fills ofx/MotionAlign* in this file")