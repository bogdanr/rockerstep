# First flash and first start

Motors and angle sensors have not been proven on real hardware yet (see the status in the
[README](../README.md)). Do the bench checklist below before the board goes into the telescope.

## Before you flash

Back up what is on the board now, so you can always go back:

```sh
esptool --chip esp32 -p /dev/ttyUSB0 -b 460800 read-flash 0 0x1000000 e4-backup.bin
```

## Install from the browser

Open **<https://bogdanr.github.io/rockerstep/>** in Chrome, Edge or Firefox on a computer, or in Chrome
on an Android phone with a USB adapter. Press **Choose the board** and pick the USB serial port. For
the first install leave **Erase the board first** ticked: OnStepX and Marlin leave their own data where
this firmware keeps its WiFi calibration and settings. An update does not erase and keeps your settings.

The same page can then join your home WiFi and set your location, telescope and hotspot password.

## Or with esptool

Close anything that uses the serial port, such as a serial monitor. With the four
files from the page's `firmware/` folder or your own build:

```sh
esptool --chip esp32 -p /dev/ttyUSB0 erase-flash     # first time only
esptool --chip esp32 -p /dev/ttyUSB0 -b 460800 write-flash --flash-mode dio --flash-size 16MB \
  0x1000 bootloader.bin 0x8000 partition-table.bin 0xf000 ota_data_initial.bin 0x20000 rockerstep.bin
```

esptool 4.x spells the commands `erase_flash`, `write_flash` and `read_flash`.

From source, `idf.py -p /dev/ttyUSB0 erase-flash` and `idf.py -p /dev/ttyUSB0 flash` do the same:
see [platform/esp32/README.md](../platform/esp32/README.md).

To go back to the old firmware: `erase-flash`, then write your backup at `0x0`.

## First start

1. Power the board. Join the WiFi hotspot **Rockerstep-XXXX** (password `telescope`) with the phone.
2. Android may say the network has no internet: choose **Stay connected**. Open
   **http://192.168.4.1**. The first time, the setup page usually opens by itself.
3. The setup wizard asks for your location and, if you like, your home WiFi. Then it checks the
   angle sensors, measures how far the tube can swing, and lets each motor make a few short moves
   to measure its direction and gear ratio.

At home, once the telescope knows your home WiFi, it is also reachable as
**http://rockerstep.local** (or at the address your router gives it) and takes the time from the
internet. In the field it takes the time from the phone.

Change the hotspot password in More → Settings → WiFi.

## Bench checklist

Do these in order, before the board goes into the telescope. Stop at the first one that fails and
look at More → Settings → Diagnostics, which also has the log.

1. **USB power only, nothing connected.** The hotspot appears and the page loads. Diagnostics shows
   the firmware version and "reset: power-on". One minute after start, the log shows the loop
   timings: the motion loop average should be well under 1000 µs.
2. **Angle sensors**, if fitted (USB power is enough). Diagnostics shows both as "ok" with no CRC errors. Turn
   each magnet by hand and watch the angle follow. "Weak magnet" must not show.
3. **Sensors.** In More → Settings → Sensors: air temperature and humidity are plausible (the
   AM2302 needs about 2 s after power-up); the mirror temperature is near room temperature with
   the NTC and "no sensor" without it; the battery voltage is within 0.2 V of a multimeter (adjust
   the calibration on the same page if not).
4. **LED radar.** More → Settings → LED radar → Show the test pattern. Seen from the eyepiece side,
   two LEDs light at the right edge and two at the top. If the picture is rotated or mirrored, fix
   it on the same page. If nothing lights, check the 5 V jumper and the 470 Ω resistor.
5. **Fan and heater** (battery connected). More → Fan and dew heater: fan On, then heater On at a
   low level. The fan spins and the heater warms. Set both back to Auto.
6. **Motors** (battery connected, belts off or motors free to turn). Standby power is about 2 W.
   Run the wizard's Motors step: each motor turns briefly and smoothly. The measured gear ratio
   only means something on the telescope, so don't apply it on the bench.
7. **Update path.** More → Settings → Backup and update: upload the same `rockerstep.bin` again.
   The board restarts and the version shows "confirmed" after 30 s.

What only the real board can show, and so is still unproven: step pulse timing on the drivers, the
encoder bus over real cables, the driver settings line through the E4's filter, the LED timing
through the fan transistor, the analogue inputs' offsets, WiFi range, and the motion loop's timing
on the real processor.

## On the telescope

1. Run the whole setup wizard (More → Settings → Setup wizard): sensor directions and level, safe
   range, motors.
2. Align on two stars.
3. Run More → Sky calibration once. It takes 12 to 20 stars and fits the mount's mechanical errors,
   which makes every later GoTo more precise.
