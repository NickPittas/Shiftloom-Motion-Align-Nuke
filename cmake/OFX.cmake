# Shared OpenFX plumbing (plan R3.1 T9 stub; body owned by T14).
#
# Included from CMakeLists.txt only when SHIFTLOOM_BUILD_OFX=ON (default OFF).
# T14 replaces this placeholder with the real describe/instance/params/progress helpers
# under ofx/common/. The OpenFX SDK location (-DSHIFTLOOM_OFX_SDK_DIR) is consumed only
# here once T14 fills this body; no SDK discovery, sources, targets or artifacts exist yet.

if(NOT SHIFTLOOM_BUILD_OFX)
  message(WARNING "cmake/OFX.cmake was included while SHIFTLOOM_BUILD_OFX is OFF")
  return()
endif()

message(STATUS "OFX common: T9 placeholder; T14 fills ofx/common/ in this file")