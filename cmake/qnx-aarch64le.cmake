# QNX SDP 8.0 toolchain, aarch64le target (Raspberry Pi 4/5, aarch64 QEMU, ARM boards).
# usage: cmake -B build/aarch64le -DCMAKE_TOOLCHAIN_FILE=cmake/qnx-aarch64le.cmake ...
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(QNX_ARCH aarch64le)       # qcc -Vgcc_ntoaarch64le
set(QNX_NTOARCH aarch64)      # ntoaarch64-ar
set(QNX_TARGET_DIR aarch64le) # $QNX_TARGET/aarch64le/{lib,usr/lib}
include(${CMAKE_CURRENT_LIST_DIR}/qnx-common.cmake)
