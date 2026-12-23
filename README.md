<div align="center">

<img src="docs/img/logo.svg" alt="" width="112">

# Rockerstep

### Tap a star and your telescope turns to it.

Rockerstep is free software for a Dobsonian with two motors.<br>
It finds the object you choose on your phone and keeps it in the eyepiece as the sky turns.

<a href="https://bogdanr.github.io/rockerstep/demo/">Demo</a> ·
<a href="https://bogdanr.github.io/rockerstep/">Install</a> ·
<a href="docs/hardware.md">Hardware and wiring</a> ·
<a href="docs/first-flash.md">First flash</a> ·
<a href="docs/design.md">Design</a> ·
<a href="docs/api.md">Web API</a>

<br>

<a href="docs/img/push-to.webp"><img src="docs/img/push-to.webp" alt="The push-to radar: a dot moves to the centre as the tube is pushed towards M33, then the screen says In the field" width="24%"></a>
<a href="docs/img/tonight.webp"><img src="docs/img/tonight.webp" alt="Tonight's list, ranked for the current sky: Saturn, M31, the Owl Cluster" width="24%"></a>
<a href="docs/img/chart.webp"><img src="docs/img/chart.webp" alt="The sky chart with the telescope's reticle on the Andromeda Galaxy" width="24%"></a>
<a href="docs/img/range.webp"><img src="docs/img/range.webp" alt="The setup wizard: a drawing of the telescope with the measured safe range of the tube" width="24%"></a>

<sub>The push-to radar guiding the tube to M33, tonight's list, and the sky chart, in the red night theme. Right: the setup wizard measuring how far the tube can swing.</sub>

</div>

Rockerstep runs on one FYSETC E4 board, which drives the two motors and reads an angle sensor on each axis. You do not install an app. The telescope makes its own WiFi and your phone opens its page. You can also drive it from SkySafari, Stellarium, KStars, NINA and other ASCOM apps.

## Try it without a telescope

**[Open the demo](https://bogdanr.github.io/rockerstep/demo/).** This is the software that runs on the telescope. Here it drives a simulated one, in your browser. It works on a phone too.

The simulator also builds for Linux, with the network side included, so other apps can connect to it. Its mount has belt stretch, drives that slip and sensors with noise, so the firmware has to cope with the same faults as outdoors.

```sh
git clone https://github.com/bogdanr/rockerstep && cd rockerstep
cmake -G Ninja -B build && ninja -C build rockerstep-sim
build/platform/sim/rockerstep-sim --web web
```

Open <http://localhost:8080>. The setup wizard starts, as it would on a new board. Add `?sim=1` to the address for a small panel that moves the simulated telescope by hand. You need a C++20 compiler, CMake and Ninja; nothing else is downloaded.

## What you need

Besides the telescope, you need the board and two motors. You make the drive that turns the telescope, because it has to fit your mount.

| Part | |
|---|---|
| Board | FYSETC E4. It is made for 3D printers and has an ESP32 with WiFi and four TMC2209 motor drivers. |
| Motors | Two NEMA 17 steppers, one for each axis. |
| Drive | A belt or a friction wheel on each axis. The author's is a single belt, about 44:1. |
| Power | 12 to 24 V. The author uses a USB-C power bank with a 20 V trigger. |
| Angle sensors | Two MT6835 boards, one on each axis. With them you can push the tube by hand and the telescope still knows where it points. You can add them later. |
| Optional | A mirror fan, a dew heater, air and mirror temperature sensors, and an 8×8 LED panel that shows which way to push. |

You do not have to work out the gear ratio. With angle sensors fitted, the telescope measures it when you set it up. What you add to the board is plugs, a micro-SD breakout card and a few resistors: see [parts and wiring](docs/hardware.md).

## Install

1. If you may want the board's old firmware back, [save a copy](docs/first-flash.md#before-you-flash).
2. Connect the board to a computer with a USB cable and open **[bogdanr.github.io/rockerstep](https://bogdanr.github.io/rockerstep/)** in Chrome, Edge or Firefox. The page installs the firmware, joins your home WiFi and sets your location and telescope.
3. On your phone, join the WiFi **Rockerstep-XXXX** (password `telescope`) and open **http://192.168.4.1**. Change the password there.
4. Go through the [bench checklist](docs/first-flash.md#bench-checklist) before you put the board in the telescope.

An update keeps your settings. You can do it from the same page, or without the cable from the telescope's own page. The guide also covers [installing with esptool](docs/first-flash.md#or-with-esptool).

## An evening with it

1. **Power on.** The phone joins the telescope's hotspot and the page opens. The telescope takes the time from the phone; no internet is needed.
2. **Align on two stars.** Centre any two bright stars and tap. You don't need to know their names: the phone works out which two they were. If the telescope stands on the same spot as last time, skip this.
3. **Pick something.** Tonight's list ranks what is worth seeing now from where you stand. Or search: "M13", "ring nebula", "saturn".
4. **Go, or be guided.** *Go* slews there and tracks. *Guide me* shows a radar and you push the tube yourself until the dot reaches the centre.
5. **Push the tube whenever you like.** The sensors notice, the drives let go, and tracking carries on from the new place.

<p align="center">
  <a href="docs/img/align.webp"><img src="docs/img/align.webp" alt="The alignment screen: aligned on two stars, pointing accuracy about 3.7 arcminutes" width="24%"></a>
  <a href="docs/img/card.webp"><img src="docs/img/card.webp" alt="The object card of M31 with Go, Guide me, On the chart" width="24%"></a>
  <a href="docs/img/pad.webp"><img src="docs/img/pad.webp" alt="The control pad: four arrows around STOP, four speeds, tracking, park" width="24%"></a>
  <a href="docs/img/motors.webp"><img src="docs/img/motors.webp" alt="The setup wizard's motor step: the telescope drawing above a pad with STOP in the centre" width="24%"></a>
</p>

## What it does

**A setup wizard that measures instead of asking.** Move the telescope by hand and a drawing of it follows on the screen; that checks both angle sensors and which way they count. Swing the tube to both ends and the wizard records the range, then keeps the motors 5 % inside it. Each motor makes a few short, guarded moves while the sensor watches: that gives its direction and the real gear ratio.

**Alignment without star names.** Two bright stars, any two. The phone compares the angle between your two pointings with every pair of bright stars and planets that are up. In simulation it names the pair by itself nearly nine times out of ten; otherwise it shows the few candidates and you pick, rather than guess. Every later sync improves the model.

**The sensors are in charge.** The encoders are absolute, so the telescope knows where it points from the moment it is switched on, with no homing. The steppers give smooth motion and the encoders correct it. A slipping belt or a hand on the tube shows up as motion the motor did not command, and the drive stops instead of fighting it.

**It also runs without the sensors.** Then it counts motor steps, like most GoTo controllers. GoTo and tracking work, but every time you switch it on you set the tube level and align again, and it cannot notice a push or a slipping belt. You can start this way and add the sensors later.

**Push-to with a radar.** With angle sensors and the drives free, the phone shows how far and which way to push, down to the eyepiece field. An optional 8×8 LED panel on the rocker box shows the same without the phone. It stays dark unless you ask for it.

**The sky on board.** 8,920 stars and 13,371 deep-sky objects: all of NGC and IC, with the Messier, Caldwell and Herschel 400 lists, plus the Sun, Moon and planets. Search forgives typos. Tonight's list accounts for altitude, brightness, the Moon, twilight and the trees and roofs of a horizon you record once. Your observing lists and logbook are stored on the telescope.

**A sky chart.** Fast, simple, with the telescope's reticle and your eyepiece's field drawn to scale.

**Sky calibration.** Once per telescope: the firmware visits 12 to 20 stars, you centre each, and it fits the mount's mechanical errors. After that every GoTo is corrected for them.

**It looks after the telescope.** The mirror fan runs from the difference between mirror and air temperature and estimates when the mirror will have cooled. The dew heater follows the dew point. A battery gauge warns when the battery runs low, and switches the heater and fan off when it is nearly empty.

**Dark, and darker.** Two themes: a red-only night theme on pure black for observing, and a neutral dark one for setup. Every screenshot the tests take in the night theme is checked pixel by pixel for green or blue light.

**Updates with a way back.** New firmware uploads from the browser into a second slot. It has to run for 30 seconds and serve the page before it is kept; if it doesn't, the board returns to the previous version by itself. Settings, alignment and lists download as one backup file.

## Works with the apps you already use

| App | Connects as | Port |
|---|---|---|
| SkySafari | Meade LX200 Classic for GoTo, or Basic Encoder System for push-to | 4030 |
| Stellarium | LX200 over TCP | 4030 or 9999 |
| KStars / Ekos (INDI) | LX200 Basic or LX200 OnStep | 9999 |
| NINA, SharpCap, other ASCOM apps | ASCOM Alpaca telescope, found automatically | 11111 |

The web page keeps working alongside them. The telescope shows the exact settings for each app under More → Connect other apps.

## Safety

- **The Sun.** GoTo and push-to targets within 15° of the Sun are refused while the Sun is up, and tracking stops if it drifts to within 10°. This is a backstop, not a solar filter: never point a telescope near the Sun without a proper filter over the front.
- **The base.** The motors stay inside the range you measured by hand, so they cannot drive the tube into the rocker box.
- **STOP** is on screen wherever the telescope can move, and acts when your finger touches it.
- **A lost connection stops motion.** A held arrow has to be repeated ten times a second; the telescope stops 450 ms after the last one, and when the page disconnects.
- **A stalled program stops motion.** The step generator stops a motor that has had no new command from the control loop for half a second.

## How it is tested

The installer, updates, WiFi and the web page run on a real E4 board. Motors and angle sensors have been tested only in the simulator so far.

| What | Result |
|---|---|
| C++ unit tests | 76 tests, 1,729 checks, also clean under the address and undefined-behaviour sanitizers |
| Astronomy against astropy | apparent place within 0.30″, altitude and azimuth within 0.70″ |
| Pointing in simulation, on a mount with tilt, index and mechanical errors | 2 stars: about 30′. 3 stars: 2–4′. After sky calibration: under 1′. Tracking over 20 minutes: 0.4″ RMS |
| Network tests over real sockets | 13 of 13 against the simulator, 12 of 12 against the ESP32 image in QEMU |
| Web interface | 48 logic tests; a 17-step click-through in headless Chromium, from the first-run wizard to a backup and restore; 160 screenshots checked |
| ASCOM ConformU | no errors, warnings or issues |
| Installer page | 16 click-through runs with a simulated board. On a real E4, installing 0.2.1 again took 39 s and kept every setting |
| Firmware update in QEMU | wrong image refused, unconfirmed image rolled back, confirmed image kept |

The pointing figures and the install-and-rollback run of the firmware update date from before the setup wizard was reworked and the project renamed; the other rows were run again on the current code. Details, and what only a real board can show, are in [docs/design.md](docs/design.md#6-verification-checked-before-flashing).

## Rockerstep or OnStepX?

[OnStepX](https://github.com/hjd1964/OnStepX) is the established open firmware for telescope mounts. It is mature and widely used, and it covers equatorial and fork mounts, many controller boards, focusers and rotators. If you have an equatorial mount, or want something proven tonight, use OnStepX.

Rockerstep started as a replacement for OnStepX on one Dobsonian and stays narrow on purpose: alt-azimuth only, one board, built around absolute encoders and a phone. In return, setup is a wizard that measures the mount, alignment needs no star names, and you can push the tube by hand at any time.

## Build from source

```sh
ninja -C build unit_tests && build/unit_tests       # C++ tests
node --test tests/web/                              # web logic tests
ROCKERSTEP_SIM=build/platform/sim/rockerstep-sim node --test tests/e2e/   # network tests
```

The board firmware needs ESP-IDF 6.1: see [platform/esp32/README.md](platform/esp32/README.md), which also covers the QEMU build. The web interface is plain ES modules with no `node_modules`; `tools/build-web.sh` bundles it with esbuild for the firmware: see [web/README.md](web/README.md).

| Directory | Contents |
|---|---|
| `core/` | portable C++20: astronomy, pointing model, motion control, devices, network, protocols |
| `platform/esp32/` | ESP-IDF project for the E4 board, and the QEMU test build |
| `platform/sim/` | the simulator: mount physics, sky, sensors |
| `platform/web/` | the same simulator for the browser demo (WebAssembly) |
| `site/` | the installer page and the demo |
| `web/` | the phone interface (Preact and htm) |
| `data/` | star and deep-sky catalogues, with the script that builds them |
| `tests/` | unit tests, web tests, end-to-end tests |

## Documentation

- [Hardware and wiring](docs/hardware.md): parts, pin map, every plug
- [First flash and first start](docs/first-flash.md): backup, flashing, the bench checklist
- [Design](docs/design.md): architecture, algorithms, verification, risks
- [Web API](docs/api.md): the WebSocket and HTTP contract, and how other apps connect
- [ESP32 build](platform/esp32/README.md): build, partitions, tasks, QEMU
- [Web interface](web/README.md): structure, development, build
- [Installer page and demo](site/README.md): how the web site is built
- [Catalogue data](data/tools/README.md): sources and how the files are built

## Status

Version 0.2.1. The next step is the author's 16-inch Dobsonian. Pins and drivers are reserved for a focuser and a field derotator.

If you build one, [tell us how it went](https://github.com/bogdanr/rockerstep/issues), good or bad. Pull requests are welcome.

## Licence

GPL-3.0-or-later; see [LICENSE](LICENSE). The catalogue files keep the licences of their sources: HYG (stars) and OpenNGC (deep sky) under CC BY-SA 4.0, d3-celestial (constellation lines) under BSD-3-Clause; details in [data/LICENSES.md](data/LICENSES.md). The web interface bundles Preact (MIT), htm (Apache-2.0) and Astronomy Engine (MIT). The installer page bundles esptool-js (Apache-2.0) and others listed in [site/vendor/LICENSES.txt](site/vendor/LICENSES.txt), and the fonts Jost and Hanken Grotesk (OFL).
