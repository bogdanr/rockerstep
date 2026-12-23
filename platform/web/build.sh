#!/bin/sh
# Compiles the demo to WebAssembly: build.sh OUT_DIR   (needs em++ on PATH)
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1
mkdir -p "$out"
cd "$root"
em++ -std=c++20 -O2 -flto -fno-exceptions -DDOB_HOST=1 -Wall -Wextra -Wno-unused-parameter \
  -Icore -Iplatform/sim \
  core/util/*.cpp core/astro/*.cpp core/model/*.cpp core/motion/*.cpp core/hw/*.cpp core/app/*.cpp \
  platform/sim/sim_world.cpp platform/sim/sim_hal.cpp platform/sim/sim_rpc.cpp platform/web/demo.cpp \
  -sMODULARIZE=1 -sEXPORT_NAME=createTelescope -sENVIRONMENT=web -sALLOW_MEMORY_GROWTH=1 -sFILESYSTEM=0 \
  -sSTACK_SIZE=262144 -sEXPORTED_RUNTIME_METHODS=ccall -o "$out/firmware.js"
ls -l "$out"/firmware.*
