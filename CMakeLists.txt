cmake_minimum_required(VERSION 3.20)
project(ShiftloomMotionAlign LANGUAGES CXX)

option(SHIFTLOOM_MA_BUILD_CLI "Build the shiftloom_motion_align import CLI" ON)
option(SHIFTLOOM_MA_BUILD_NUKE "Build the Nuke plug-in (needs the NDK; T13)" OFF)
option(SHIFTLOOM_BUILD_AE "Build the After Effects .aex plug-in (Windows x64, needs the Adobe SDK; T22)" OFF)

# R3.1 T9 opt-in modules. All default OFF: the default (L-0) and legacy (L-1/L-2/F-0) builds are
# untouched. Each option includes exactly one placeholder module, owned by its later task.
option(SHIFTLOOM_BUILD_FR_CORE "Frame Repair core library (shiftloom_fr_core; T11)" OFF)
option(SHIFTLOOM_BUILD_STORE "Shared result store (shiftloom_store; T12)" OFF)
option(SHIFTLOOM_BUILD_ENGINE_PERF "Motion Align performance port (shiftloom_ma_perf; T13)" OFF)
option(SHIFTLOOM_BUILD_AE_FRAME_REPAIR "After Effects Frame Repair .aex (T16)" OFF)
option(SHIFTLOOM_BUILD_AE_MOTION_ALIGN2 "After Effects Motion Align 2 .aex (T17)" OFF)

if(SHIFTLOOM_BUILD_OFX OR SHIFTLOOM_BUILD_OFX_FRAME_REPAIR OR SHIFTLOOM_BUILD_OFX_MOTION_ALIGN)
  message(FATAL_ERROR "Shiftloom OFX is retired. Use a clean build directory with SHIFTLOOM_MA_BUILD_NUKE for native Motion Align development.")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()
if(MSVC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")
endif()

# Dependencies default to the copies committed under third_party/ (every one is still overridable with -D...).
set(SHIFTLOOM_THIRD_PARTY_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party")
if(NOT OpenCV_DIR)
  if(WIN32)
    set(OpenCV_DIR "${SHIFTLOOM_THIRD_PARTY_DIR}/opencv-4.12.0-windows/x64/vc17/staticlib" CACHE PATH "OpenCV 4.12.0 config dir")
  else()
    set(OpenCV_DIR "${SHIFTLOOM_THIRD_PARTY_DIR}/opencv-4.12.0-linux/lib/cmake/opencv4" CACHE PATH "OpenCV 4.12.0 config dir")
  endif()
endif()
if(NOT SHIFTLOOM_AE_SDK_DIR)
  set(SHIFTLOOM_AE_SDK_DIR "${SHIFTLOOM_THIRD_PARTY_DIR}/ae-sdk/AfterEffectsSDK" CACHE PATH "AfterEffectsSDK directory")
endif()
set(SHIFTLOOM_ENGINES_DIR "${SHIFTLOOM_THIRD_PARTY_DIR}/shiftloom-engines" CACHE PATH "Standalone shiftloom-engines sources")
set(SHIFTLOOM_CARGO_HOME "${SHIFTLOOM_THIRD_PARTY_DIR}/cargo-home" CACHE PATH "Offline Cargo home (vendored crates)")

include(cmake/Dependencies.cmake)

find_package(Threads REQUIRED)

# One position-independent static engine target: every engine TU is compiled once with the strict flags. It links core/imgproc/video
# privately (OpenCV is never part of its interface) and keeps its symbols hidden; hosts link it and pick up the API they use.
add_library(shiftloom_ma_engine STATIC
  engine/Analysis.cpp
  engine/Calibration.cpp
  engine/ContentIdentity.cpp
  engine/FastSolve.cpp
  engine/NativeInput.cpp
  engine/Persistence.cpp
  engine/Proxy.cpp
  engine/Reconstruction.cpp
  engine/twopass/Frames.cpp
  engine/twopass/Oc.cpp
  engine/twopass/Fft.cpp
  engine/twopass/Keys.cpp
  engine/twopass/FirstPass.cpp
  engine/twopass/LineUp.cpp
  engine/twopass/SecondPass.cpp
  engine/twopass/Run.cpp)
set_target_properties(shiftloom_ma_engine PROPERTIES
  POSITION_INDEPENDENT_CODE ON
  CXX_VISIBILITY_PRESET hidden
  VISIBILITY_INLINES_HIDDEN ON)
target_include_directories(shiftloom_ma_engine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(shiftloom_ma_engine SYSTEM PRIVATE ${OpenCV_INCLUDE_DIRS})
target_link_libraries(shiftloom_ma_engine PRIVATE ${OpenCV_LIBS} ${CMAKE_DL_LIBS})
target_link_libraries(shiftloom_ma_engine PRIVATE Threads::Threads)
shiftloom_ma_apply_policy(shiftloom_ma_engine)
# The tile correlation (plan r4 D2) is most of the analysis time. Its two files use 8-float registers. Every lane does the
# same single operations as before, without contraction, so the scores do not change.
if(MSVC)
  set_source_files_properties(engine/twopass/Fft.cpp engine/twopass/Oc.cpp PROPERTIES COMPILE_OPTIONS "/fp:precise;/arch:AVX")
else()
  set_source_files_properties(engine/twopass/Fft.cpp engine/twopass/Oc.cpp PROPERTIES COMPILE_OPTIONS "-mavx")
endif()

if(SHIFTLOOM_MA_BUILD_CLI)
  add_executable(shiftloom_motion_align
    cli/MotionAlignCli.cpp
    cli/RawManifest.cpp
    engine/perf/Json.cpp)
  target_include_directories(shiftloom_motion_align PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_include_directories(shiftloom_motion_align SYSTEM PRIVATE ${OpenCV_INCLUDE_DIRS})
  target_link_libraries(shiftloom_motion_align PRIVATE shiftloom_ma_engine ${OpenCV_LIBS})
  shiftloom_ma_apply_policy(shiftloom_motion_align)
  # Build record keys recorded in the import environment (compiler id/version come from compiler macros).
  target_compile_definitions(shiftloom_motion_align PRIVATE "SHIFTLOOM_MA_BUILD_CONFIG=\"$<CONFIG>\"")
  # bin/shiftloom_motion_align[.exe] under the build tree for every config.
  set_target_properties(shiftloom_motion_align PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
  foreach(_cfg DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
    set_target_properties(shiftloom_motion_align PROPERTIES RUNTIME_OUTPUT_DIRECTORY_${_cfg} "${CMAKE_BINARY_DIR}/bin")
  endforeach()
endif()

if(SHIFTLOOM_BUILD_AE)
  include(cmake/AfterEffects.cmake)
endif()

# R3.1 T9: guarded includes of the opt-in placeholder modules. Each stub file is owned and filled
# in by its own later task (T11-T14, T16-T19); with every option OFF (the default) this block is
# inert and the legacy behaviour is byte-identical.
if(SHIFTLOOM_BUILD_FR_CORE OR SHIFTLOOM_BUILD_ENGINE_PERF)
  include(cmake/SharedEngines.cmake)
endif()
if(SHIFTLOOM_BUILD_FR_CORE)
  include(cmake/FrameRepairCore.cmake)
endif()
if(SHIFTLOOM_BUILD_STORE)
  include(cmake/ResultStore.cmake)
endif()
if(SHIFTLOOM_BUILD_ENGINE_PERF)
  include(cmake/EngineFollowPerformance.cmake)
endif()
if(SHIFTLOOM_BUILD_AE_FRAME_REPAIR)
  include(cmake/AfterEffectsFrameRepair.cmake)
endif()
if(SHIFTLOOM_BUILD_AE_MOTION_ALIGN2)
  include(cmake/AfterEffectsMotionAlign2.cmake)
endif()

if(SHIFTLOOM_MA_BUILD_NUKE)
  include(cmake/Nuke.cmake)
endif()
