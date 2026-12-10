# Initial-cache policy for the private static OpenCV 4.12.0 used by the shared
# alignment engine and the native Nuke 17.1v2 plugin on Windows x64.
#
# Usage (PowerShell, from the repository root; OPENCV_4_12_0_SRC points at the
# immutable extracted source, e.g. build/ma-source-windows/opencv-4.12.0):
#   cmake -S "$env:OPENCV_4_12_0_SRC" -B build/opencv-4.12.0-windows `
#     -C plugins/motion_alignment/cmake/OpenCV-4.12.0-windows.cmake `
#     -G "Visual Studio 17 2022" -A x64
#   cmake --build build/opencv-4.12.0-windows --config Release --parallel 2
#   cmake --install build/opencv-4.12.0-windows --config Release `
#     --prefix "$PWD/build/opencv-4.12.0-install-windows"
#
# Policy: static libraries, dynamic CRT (/MD) to match the Nuke 17.1v2 plug-in
# ABI, strict floating point, SSE2 baseline with no CPU dispatch, and only the
# core/imgproc/video modules with no optional acceleration or I/O back ends.

set(BUILD_LIST "core;imgproc;video" CACHE STRING "")
set(BUILD_SHARED_LIBS OFF CACHE BOOL "")
set(BUILD_WITH_STATIC_CRT OFF CACHE BOOL "")
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreadedDLL" CACHE STRING "")
set(CMAKE_CXX_FLAGS "/fp:strict" CACHE STRING "")
set(ENABLE_FAST_MATH OFF CACHE BOOL "")

set(CPU_BASELINE "SSE2" CACHE STRING "")
set(CPU_DISPATCH "" CACHE STRING "")

set(WITH_OPENCL OFF CACHE BOOL "")
set(WITH_IPP OFF CACHE BOOL "")
set(WITH_ITT OFF CACHE BOOL "")
set(WITH_TBB OFF CACHE BOOL "")
set(WITH_OPENMP OFF CACHE BOOL "")
set(WITH_EIGEN OFF CACHE BOOL "")
set(WITH_OPENEXR OFF CACHE BOOL "")
set(WITH_JPEG OFF CACHE BOOL "")
set(WITH_PNG OFF CACHE BOOL "")
set(WITH_WEBP OFF CACHE BOOL "")
set(WITH_FFMPEG OFF CACHE BOOL "")
set(WITH_GSTREAMER OFF CACHE BOOL "")
set(WITH_V4L OFF CACHE BOOL "")
set(WITH_1394 OFF CACHE BOOL "")
set(WITH_WIN32UI OFF CACHE BOOL "")
set(WITH_GTK OFF CACHE BOOL "")

set(BUILD_TESTS OFF CACHE BOOL "")
set(BUILD_PERF_TESTS OFF CACHE BOOL "")
set(BUILD_EXAMPLES OFF CACHE BOOL "")
set(BUILD_APPS OFF CACHE BOOL "")
set(BUILD_opencv_apps OFF CACHE BOOL "")
set(BUILD_JAVA OFF CACHE BOOL "")
set(BUILD_opencv_python3 OFF CACHE BOOL "")
set(BUILD_opencv_python2 OFF CACHE BOOL "")

# Third-party codecs and helpers the three modules do not use. Without these the
# install exports libtiff/libopenjp2/libprotobuf/ade imported targets whose
# libraries are not installed, which breaks find_package(OpenCV).
set(WITH_TIFF OFF CACHE BOOL "")
set(WITH_OPENJPEG OFF CACHE BOOL "")
set(WITH_JASPER OFF CACHE BOOL "")
set(WITH_PROTOBUF OFF CACHE BOOL "")
set(WITH_ADE OFF CACHE BOOL "")
set(WITH_QUIRC OFF CACHE BOOL "")
set(WITH_OBSENSOR OFF CACHE BOOL "")
set(OPENCV_DNN_OPENCL OFF CACHE BOOL "")
