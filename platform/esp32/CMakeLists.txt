# ESP-IDF 6.1 project: firmware for the FYSETC E4 board, or (with sdkconfig.qemu) the QEMU test build.
# See README.md in this directory.
cmake_minimum_required(VERSION 3.22)
set(PROJECT_VER "0.1.0")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(dobctl)
