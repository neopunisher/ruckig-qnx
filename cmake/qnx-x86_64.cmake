# QNX SDP 8.0 toolchain, x86_64 target (QEMU/KVM, x86 hardware).
# usage: cmake -B build/x86_64 -DCMAKE_TOOLCHAIN_FILE=cmake/qnx-x86_64.cmake ...
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(QNX_ARCH x86_64)          # qcc -Vgcc_ntox86_64
set(QNX_NTOARCH x86_64)       # ntox86_64-ar
set(QNX_TARGET_DIR x86_64)    # $QNX_TARGET/x86_64/{lib,usr/lib}
include(${CMAKE_CURRENT_LIST_DIR}/qnx-common.cmake)
