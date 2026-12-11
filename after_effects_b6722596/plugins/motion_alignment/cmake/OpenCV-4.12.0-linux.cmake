# Initial cache for the Linux OpenCV 4.12.0 build used by the motion-alignment
# node (plan R6 §8.3 / T05; build policy r2 §2-§5, §7.1).
#
# Use only as an initial cache:
#   cmake -S <opencv-4.12.0 source> -B build/opencv-4.12.0-linux \
#         -C plugins/motion_alignment/cmake/OpenCV-4.12.0-linux.cmake \
#         -DCMAKE_CXX_COMPILER="$NUKE_CXX" ...
# The compiler is deliberately not set here: the caller names the one qualified
# compiler explicitly (same compiler for OpenCV and the engine).
#
# Frozen arithmetic: Release, SSE2 baseline, no dispatch, no FMA contraction,
# no fast-math, no IPP/OpenCL/TBB/OpenMP. Shared libraries with a literal
# $ORIGIN runpath so the private bundle resolves beside the plug-in.

set(CMAKE_BUILD_TYPE "Release" CACHE STRING "" FORCE)

# Strict floating point for C and C++ (library objects and bundled C code).
set(CMAKE_CXX_FLAGS "-fno-fast-math -ffp-contract=off" CACHE STRING "" FORCE)
set(CMAKE_C_FLAGS "-fno-fast-math -ffp-contract=off" CACHE STRING "" FORCE)
set(ENABLE_FAST_MATH OFF CACHE BOOL "" FORCE)

# Modules: only core, imgproc, video.
set(BUILD_LIST "core,imgproc,video" CACHE STRING "" FORCE)

# Fixed instruction set, no runtime dispatch.
set(CPU_BASELINE "SSE2" CACHE STRING "" FORCE)
set(CPU_DISPATCH "" CACHE STRING "" FORCE)

# Private shared libraries; literal $ORIGIN (no shell expansion, no escaping).
set(BUILD_SHARED_LIBS ON CACHE BOOL "" FORCE)
set(CMAKE_INSTALL_RPATH "$ORIGIN" CACHE STRING "" FORCE)
set(CMAKE_BUILD_WITH_INSTALL_RPATH ON CACHE BOOL "" FORCE)
set(CMAKE_INSTALL_RPATH_USE_LINK_PATH OFF CACHE BOOL "" FORCE)

# No parallel/accelerator backends or optional third-party inputs.
foreach(_opt WITH_OPENCL WITH_IPP WITH_ITT WITH_TBB WITH_OPENMP WITH_EIGEN
             WITH_OPENEXR WITH_JPEG WITH_PNG WITH_WEBP WITH_FFMPEG
             WITH_GSTREAMER WITH_V4L WITH_1394 WITH_WIN32UI WITH_GTK
             WITH_QT WITH_TIFF WITH_JASPER WITH_OPENJPEG WITH_LAPACK
             WITH_CUDA WITH_VTK WITH_PROTOBUF WITH_OPENCLAMDFFT
             WITH_OPENCLAMDBLAS WITH_OPENVX WITH_CAROTENE WITH_HAL_RVV
             WITH_ADE WITH_GDAL WITH_GDCM WITH_IMGCODEC_HDR
             WITH_AVIF WITH_VA WITH_VA_INTEL WITH_GIF WITH_IMGCODEC_GIF
             WITH_IMGCODEC_SUNRASTER WITH_IMGCODEC_PXM WITH_IMGCODEC_PFM)
  set(${_opt} OFF CACHE BOOL "" FORCE)
endforeach()
unset(_opt)

# No tests, examples, apps, docs, bindings.
foreach(_opt BUILD_TESTS BUILD_PERF_TESTS BUILD_EXAMPLES BUILD_APPS
             BUILD_opencv_apps BUILD_DOCS BUILD_JAVA BUILD_opencv_java
             BUILD_opencv_python3 BUILD_opencv_python2 BUILD_opencv_world
             BUILD_PACKAGE BUILD_TIFF BUILD_JPEG BUILD_PNG BUILD_WEBP
             BUILD_OPENJPEG BUILD_JASPER BUILD_OPENEXR BUILD_ITT
             BUILD_PROTOBUF)
  set(${_opt} OFF CACHE BOOL "" FORCE)
endforeach()
unset(_opt)

# CMake 4.x removed compatibility with cmake_minimum_required < 3.5; OpenCV
# 4.12.0 sub-projects may still declare older minimums. Policy compatibility
# only; no effect on generated code.
set(CMAKE_POLICY_VERSION_MINIMUM "3.5" CACHE STRING "" FORCE)

# The OpenCV source tree is read-only: keep its download cache and any
# compiler launcher out of it / out of the effective flags.
set(OPENCV_DOWNLOAD_PATH "${CMAKE_BINARY_DIR}/.opencv-download-cache" CACHE PATH "" FORCE)
set(ENABLE_CCACHE OFF CACHE BOOL "" FORCE)
