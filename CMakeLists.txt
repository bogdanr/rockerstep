# Host build: unit tests and the Linux simulator. The ESP32 build lives in platform/esp32.
cmake_minimum_required(VERSION 3.16)
project(rockerstep_host CXX C ASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(DOB_SANITIZE "Build with address/undefined sanitizers" OFF)

set(DOB_WARN -Wall -Wextra -Wshadow -Wno-unused-parameter -Werror)
add_compile_options(-fno-exceptions)
if(DOB_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()

include(core/sources.cmake)

add_library(dobcore STATIC ${DOB_CORE_SOURCES})
target_include_directories(dobcore PUBLIC core)
target_compile_options(dobcore PRIVATE ${DOB_WARN})
target_compile_definitions(dobcore PUBLIC DOB_HOST=1)

add_library(dobsimworld STATIC platform/sim/sim_world.cpp platform/sim/sim_hal.cpp platform/sim/sim_rpc.cpp)
target_link_libraries(dobsimworld PUBLIC dobcore)
target_include_directories(dobsimworld PUBLIC platform/sim)
target_compile_options(dobsimworld PRIVATE ${DOB_WARN})

file(GLOB DOB_TEST_SOURCES tests/unit/*.cpp)
add_executable(unit_tests ${DOB_TEST_SOURCES})
target_link_libraries(unit_tests PRIVATE dobcore dobsimworld)
target_compile_options(unit_tests PRIVATE ${DOB_WARN})

if(EXISTS ${CMAKE_SOURCE_DIR}/platform/sim/CMakeLists.txt)
  add_subdirectory(platform/sim)
endif()
