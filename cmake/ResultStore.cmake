# Shared result store (plan R3.1 T9 stub; body owned by T12).
#
# Included from CMakeLists.txt only when SHIFTLOOM_BUILD_STORE=ON (default OFF).
# T12 replaces this placeholder with the real target `shiftloom_store` (manifest,
# staging, atomic publish, digest verification). No sources, targets, artifacts or
# host discovery live here; nothing links this yet.

if(NOT SHIFTLOOM_BUILD_STORE)
  message(WARNING "cmake/ResultStore.cmake was included while SHIFTLOOM_BUILD_STORE is OFF")
  return()
endif()

message(STATUS "Result store: T9 placeholder; T12 defines shiftloom_store in this file")