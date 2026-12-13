# Shared result store (plan R3.1 T12): manifest, staging, atomic publication, digest verification.
#
# Included from CMakeLists.txt only when SHIFTLOOM_BUILD_STORE=ON (default OFF).
# Host targets (T16-T19) link `shiftloom_store`.

if(NOT SHIFTLOOM_BUILD_STORE)
  message(WARNING "cmake/ResultStore.cmake was included while SHIFTLOOM_BUILD_STORE is OFF")
  return()
endif()

add_library(shiftloom_store STATIC
  store/Manifest.cpp
  store/Platform.cpp
  store/ResultStore.cpp)
set_target_properties(shiftloom_store PROPERTIES
  POSITION_INDEPENDENT_CODE ON
  CXX_VISIBILITY_PRESET hidden
  VISIBILITY_INLINES_HIDDEN ON)
target_include_directories(shiftloom_store PUBLIC ${PROJECT_SOURCE_DIR})
# PUBLIC: the store API exposes the engine's Digest, FrameMeta and Rational types.
target_link_libraries(shiftloom_store PUBLIC shiftloom_ma_engine)
shiftloom_ma_apply_policy(shiftloom_store)
