# Nuke OFX Frame Repair (plan R3.1 T9 stub; body owned by T18).
#
# Included from CMakeLists.txt only when SHIFTLOOM_BUILD_OFX_FRAME_REPAIR=ON (default OFF).
# Linux and Windows OFX module (T18): it will link shiftloom_fr_core, shiftloom_store and
# the shared OFX plumbing from cmake/OFX.cmake (T14). No sources, targets, artifacts or
# host discovery live here.

if(NOT SHIFTLOOM_BUILD_OFX_FRAME_REPAIR)
  message(WARNING "cmake/OFXFrameRepair.cmake was included while SHIFTLOOM_BUILD_OFX_FRAME_REPAIR is OFF")
  return()
endif()

message(STATUS "OFX Frame Repair: T9 placeholder; T18 fills ofx/FrameRepair* in this file")