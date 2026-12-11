# Pinned OpenCV 4.12.0 consumption (plan R6 sec. 8.3 / build policy r2). T08.
#
# OpenCV is consumed only from an explicit install-prefix config directory
# (-DOpenCV_DIR=<install>/.../opencv4 on Linux, <install>/x64/vc17/staticlib on
# Windows). No global/system search, no source-tree consumption.

if(NOT OpenCV_DIR)
  message(FATAL_ERROR "OpenCV_DIR must name the install-derived OpenCV 4.12.0 config directory "
                      "(no global OpenCV search is performed).")
endif()

if(WIN32)
  # Static primary on Windows (build policy 7.2); matches -DOpenCV_STATIC=ON.
  set(OpenCV_STATIC ON CACHE BOOL "" FORCE)
endif()

find_package(OpenCV 4.12.0 EXACT REQUIRED COMPONENTS core imgproc video
             CONFIG NO_DEFAULT_PATH)

if(NOT OpenCV_VERSION VERSION_EQUAL "4.12.0")
  message(FATAL_ERROR "OpenCV ${OpenCV_VERSION} found; exactly 4.12.0 is required.")
endif()
message(STATUS "motion_alignment: OpenCV ${OpenCV_VERSION} from ${OpenCV_DIR}")

# Strict, contraction-free floating point + dynamic CRT for every engine TU.
function(shiftloom_ma_apply_policy target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /fp:strict /W3)
    target_compile_definitions(${target} PRIVATE _ITERATOR_DEBUG_LEVEL=0 _CRT_SECURE_NO_WARNINGS NOMINMAX)
    set_property(TARGET ${target} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")
  else()
    target_compile_options(${target} PRIVATE -fno-fast-math -ffp-contract=off -Wall -Wextra)
  endif()
endfunction()
