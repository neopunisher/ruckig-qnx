# ruckig-qnx: QNX 8.0 port of Ruckig + a 1 kHz real-time demo.
# Builds upstream Ruckig (third_party/ruckig, pinned, patched by scripts/apply-patches.sh)
# with its examples, test suite and benchmark, and the QNX-specific demo/ programs.
cmake_minimum_required(VERSION 3.15)
project(ruckig_qnx LANGUAGES C CXX)

set(BUILD_EXAMPLES ON CACHE BOOL "")
set(BUILD_TESTS ON CACHE BOOL "")
set(BUILD_BENCHMARK ON CACHE BOOL "")
set(BUILD_CLOUD_CLIENT ON CACHE BOOL "")
add_subdirectory(third_party/ruckig)

add_subdirectory(demo)
