#!/bin/sh
# Build or run the QEMU variant of the firmware (simulated telescope, emulated Ethernet).
# Needs ESP-IDF 6.1 in the environment (. $IDF_PATH/export.sh) and QEMU for Xtensa
# (python $IDF_PATH/tools/idf_tools.py install qemu-xtensa).
#   tools/qemu.sh build
#   tools/qemu.sh run          # serial log on stdout; ports on 127.0.0.1 (DOB_QEMU_HOST to change)
set -e
cd "$(dirname "$0")/../platform/esp32"
B=build-qemu
case "$1" in
  build)
    idf.py -B "$B" -DSDKCONFIG="$B/sdkconfig" -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.qemu" build
    ;;
  run)
    H=${DOB_QEMU_HOST:-127.0.0.1}
    NIC="user,model=open_eth"
    NIC="$NIC,hostfwd=tcp:$H:${DOB_QEMU_HTTP:-18080}-:80"
    NIC="$NIC,hostfwd=tcp:$H:${DOB_QEMU_ALPACA:-11111}-:11111"
    NIC="$NIC,hostfwd=tcp:$H:${DOB_QEMU_LX200:-4030}-:4030"
    NIC="$NIC,hostfwd=tcp:$H:${DOB_QEMU_LX200B:-9999}-:9999"
    exec idf.py -B "$B" -DSDKCONFIG="$B/sdkconfig" qemu --qemu-extra-args "-nic $NIC"
    ;;
  *)
    echo "usage: $0 build|run" >&2
    exit 2
    ;;
esac
