# QNX-specific programs. They use QNX APIs (<sys/neutrino.h>, resource manager)
# and only build for QNX.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "QNX")
  message(STATUS "demo/: skipped (QNX only)")
  return()
endif()

add_executable(rt_ruckig rt_ruckig.cpp devruckig.c)
target_compile_features(rt_ruckig PRIVATE cxx_std_20)
target_compile_options(rt_ruckig PRIVATE -Wall -Wextra)
target_link_libraries(rt_ruckig PRIVATE ruckig)

add_executable(cpu_hog cpu_hog.c)
target_compile_options(cpu_hog PRIVATE -Wall -Wextra)

add_executable(setpoint_follow setpoint_follow.c)
target_compile_options(setpoint_follow PRIVATE -Wall -Wextra)
