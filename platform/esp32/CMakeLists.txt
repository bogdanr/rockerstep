# ESP-IDF 6.1 project: firmware for the FYSETC E4 board, or (with sdkconfig.qemu) the QEMU test build.
# See README.md in this directory.
cmake_minimum_required(VERSION 3.22)
set(PROJECT_VER "0.1.1")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# The QEMU build (sdkconfig.qemu) is a different program: its own name keeps a QEMU image from passing
# the board's firmware-update check (the update checks the project name).
if(SDKCONFIG_DEFAULTS MATCHES "sdkconfig.qemu")
  project(rockerstep-qemu)
else()
  project(rockerstep)
endif()
