# Shared part of the QNX SDP 8.0 CMake toolchain files.
# Requires the SDP environment: `source ~/qnx800/qnxsdp-env.sh` (sets QNX_HOST, QNX_TARGET).
#
# CMake knows QNX natively (Platform/QNX.cmake, compiler id "QCC"): we drive the
# SDP's qcc/q++ front end and select the GCC 12.2 back end with
# CMAKE_<LANG>_COMPILER_TARGET (passed to qcc as -V<target>).
set(CMAKE_SYSTEM_NAME QNX)
set(CMAKE_SYSTEM_VERSION 8.0.0)

if(NOT DEFINED ENV{QNX_HOST} OR NOT DEFINED ENV{QNX_TARGET})
  message(FATAL_ERROR "QNX_HOST/QNX_TARGET not set: source qnxsdp-env.sh from QNX SDP 8.0 first")
endif()
set(QNX_HOST   "$ENV{QNX_HOST}")
set(QNX_TARGET "$ENV{QNX_TARGET}")

set(CMAKE_C_COMPILER   "${QNX_HOST}/usr/bin/qcc")
set(CMAKE_CXX_COMPILER "${QNX_HOST}/usr/bin/q++")
set(CMAKE_C_COMPILER_TARGET   "gcc_nto${QNX_ARCH}")
set(CMAKE_CXX_COMPILER_TARGET "gcc_nto${QNX_ARCH}")
set(CMAKE_AR     "${QNX_HOST}/usr/bin/nto${QNX_NTOARCH}-ar"     CACHE FILEPATH "")
set(CMAKE_RANLIB "${QNX_HOST}/usr/bin/nto${QNX_NTOARCH}-ranlib" CACHE FILEPATH "")
set(CMAKE_STRIP  "${QNX_HOST}/usr/bin/nto${QNX_NTOARCH}-strip"  CACHE FILEPATH "")

set(CMAKE_SYSROOT "${QNX_TARGET}")
set(CMAKE_FIND_ROOT_PATH "${QNX_TARGET}" "${QNX_TARGET}/${QNX_TARGET_DIR}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
