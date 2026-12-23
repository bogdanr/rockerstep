# ESP32 firmware (FYSETC E4)

ESP-IDF **6.1** project. The portable code is in `../../core`; this directory adds the board drivers
(`board_e4.cpp`), WiFi (`net_wifi.cpp`), the settings store, firmware updates and the tasks (`main.cpp`).

## Build

```sh
. $IDF_PATH/export.sh            # ESP-IDF v6.1.x
cd platform/esp32
idf.py set-target esp32          # once
idf.py build                     # -> build/rockerstep.bin (+ bootloader, partition table)
```

The build embeds the web interface from `web/dist/` (build it first with `tools/build-web.sh`; without
it a placeholder page is served) and the catalogues from `data/catalog/`. The mDNS component is fetched
by the IDF component manager on the first build.

## Flash (first time, over USB)

The [installer page](../../site/README.md) does this from the browser. For your own builds: close anything that uses the serial port (e.g. a serial monitor), then:

```sh
idf.py -p /dev/ttyUSB0 erase-flash    # first time only: removes the old firmware's settings areas
idf.py -p /dev/ttyUSB0 flash          # bootloader + partition table + firmware
```

or with esptool alone (what `idf.py flash` runs; offsets from `partitions.csv`):

```sh
esptool --chip esp32 -p /dev/ttyUSB0 -b 460800 write-flash --flash-mode dio --flash-size 16MB \
  0x1000 bootloader/bootloader.bin 0x8000 partition_table/partition-table.bin \
  0xf000 ota_data_initial.bin 0x20000 rockerstep.bin
```

The first flash replaces the old firmware completely (new partition table). Later updates go through the web
interface (More > Settings > Backup and update). A new firmware confirms itself once it has run for 30 s and
the web page has connected to it; if it crashes, hangs or cannot be reached before that, the board
goes back to the previous version at the next restart. (Updates are refused until the running
firmware has confirmed itself.) The QEMU build is named `rockerstep-qemu` and is refused by the board.

`idf.py -p /dev/ttyUSB0 monitor` shows the log (115200 baud).

## Partitions (16 MB flash)

| Name | Offset | Size | Use |
|---|---|---|---|
| nvs | 0x9000 | 24 KB | WiFi calibration data |
| otadata | 0xf000 | 8 KB | which firmware slot boots |
| phy_init | 0x11000 | 4 KB | |
| ota_0 / ota_1 | 0x20000 / 0x420000 | 4 MB each | firmware (two slots for safe updates) |
| store | 0x820000 | 512 KB | settings, alignment, horizon, observing lists, logbook |
| coredump | 0x8A0000 | 64 KB | crash record (`idf.py coredump-info`) |

## Tasks and timing

| Core | Task | Rate | Work |
|---|---|---|---|
| 1 | step ISRs (GPTimer, IRAM) | per step | step pulses; keep running while the flash is busy |
| 1 | motion (prio 20) | 500 Hz | read both encoders (SPI), axis control |
| 1 | planner (prio 12) | 20 Hz | sky maths, GoTo/tracking state machine |
| 1 | aux (prio 6) | 10 Hz | sensors, fan/heater, LEDs, driver registers (every 1 s), saving |
| 0 | net (prio 5) | event driven | HTTP/WebSocket, Alpaca, LX200, Basic Encoder, DNS, discovery |
| 0 | wifimgr (prio 3) | 2 Hz | hotspot and home WiFi |

One minute after start-up the log shows the average and longest duration of each loop.

## QEMU build (testing without hardware)

`sdkconfig.qemu` swaps the board for the simulated telescope of `platform/sim` and WiFi for the
emulated Ethernet. Everything else is the real firmware: FreeRTOS tasks, lwIP sockets, the NVS store,
firmware updates with rollback.

```sh
tools/qemu.sh build     # idf.py -B build-qemu with sdkconfig.defaults + sdkconfig.qemu -> rockerstep-qemu.bin
tools/qemu.sh run       # QEMU with HTTP on localhost:18080, Alpaca 11111, LX200 4030 / 9999
DOB_TARGET=127.0.0.1:http=18080,alpaca=11111,lx200=4030,lx200b=9999 DOB_TIME_SCALE=10 node --test tests/e2e/
```

Never flash the QEMU build onto the board.
