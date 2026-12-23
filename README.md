<div align="center">

<img src="docs/img/logo.svg" alt="" width="112">

# Rockerstep

### GoTo and push-to for your Dobsonian, from your phone.

Two stepper motors, two angle sensors and one small controller board turn a<br>
Dobsonian into a telescope that finds objects and follows them across the sky.<br>
It makes its own WiFi and you drive it from a web page. Free and open source.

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

> [!WARNING]
> **Rockerstep has not moved a real telescope yet.** It runs on the author's E4 board: installing, updating, WiFi and the web interface are tested there. Motors and angle sensors have only been tested against a full simulator of the mount and the sky. If you install it now you are an early tester: follow the [bench checklist](docs/first-flash.md#bench-checklist), and expect to find things only real hardware can show.

Rockerstep is firmware for an alt-azimuth Dobsonian with a stepper drive and an absolute angle sensor on each axis, all wired to one FYSETC E4 board. There is no app to install and no hand controller: the telescope serves its own interface to any phone on its WiFi. SkySafari, Stellarium, KStars, NINA and other ASCOM apps can drive the same telescope.

## Try it without a telescope

**[Open the demo](https://bogdanr.github.io/rockerstep/demo/).** It is the real firmware, compiled for the browser and attached to a simulated telescope. Nothing to install, and it works on a phone.

The simulator also builds for Linux, with the network side included, so other apps can connect to it. Its mount has belt stretch, drives that slip and sensors with noise, so the firmware has to cope with the same faults as outdoors.

```sh
git clone https://github.com/bogdanr/rockerstep && cd rockerstep
cmake -G Ninja -B build && ninja -C build rockerstep-sim
build/platform/sim/rockerstep-sim --web web
```

Open <http://localhost:8080>. The setup wizard starts, as it would on a new board. Add `?sim=1` to the address for a small panel that moves the simulated telescope by hand. You need a C++20 compiler, CMake and Ninja; nothing else is downloaded.

## What you need

| Part | |
|---|---|
| Controller | FYSETC E4: an ESP32 with four TMC2209 stepper drivers, sold as a 3D-printer board. |
| Motors | Two NEMA 17 steppers, one per axis, each through a belt or friction reduction of your own design. |
| Angle sensors | Two MT6835 magnetic encoder boards, one on each axis. Recommended, not required: see below. |
| Power | 12–24 V, from a battery or a supply. |
| Optional | Air and mirror temperature sensors, a mirror fan, a dew heater, an 8×8 LED panel that shows which way to push. |

Everything added to the board is passive: plugs, a micro-SD breakout card and a few resistors. Parts, pin map and wiring are in [docs/hardware.md](docs/hardware.md). The mechanical drive is yours to build; the setup wizard measures its real gear ratio, so it does not have to match a number in a config file.

## Install

Connect the board to a computer with a USB cable and open **[bogdanr.github.io/rockerstep](https://bogdanr.github.io/rockerstep/)** in Chrome, Edge or Firefox. The page installs or updates the firmware, puts the telescope on your home WiFi, and can fill in a few settings such as your location. Updates keep your settings.

Then join the WiFi **Rockerstep-XXXX** with your phone (password `telescope`) and open **http://192.168.4.1**. Back up the board's old firmware first, and do the bench checklist before the board goes into the telescope: both are in [docs/first-flash.md](docs/first-flash.md), which also covers installing with esptool. Later updates also go through the telescope's own web page, without a cable.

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

The motors and sensors have not met real hardware yet, so everything that can be checked without it is.

| What | Result |
|---|---|
| C++ unit tests | 76 tests, 1,729 checks, also clean under the address and undefined-behaviour sanitizers |
| Astronomy against astropy | apparent place within 0.30″, altitude and azimuth within 0.70″ |
| Pointing in simulation, on a mount with tilt, index and mechanical errors | 2 stars: about 30′. 3 stars: 2–4′. After sky calibration: under 1′. Tracking over 20 minutes: 0.4″ RMS |
| Network tests over real sockets | 13 of 13 against the simulator, 12 of 12 against the ESP32 image in QEMU |
| Web interface | 48 logic tests; a 17-step click-through in headless Chromium, from the first-run wizard to a backup and restore; 160 screenshots checked |
| ASCOM ConformU | no errors, warnings or issues |
| Installer page with a real E4 | update from 0.1.1 kept every setting; network list, wrong WiFi password and the settings form checked over USB |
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

Version 0.2.1. Complete in simulation and running on the real board; motors, angle sensors and the telescope itself come next. Pins and drivers are reserved for a focuser and a field derotator.

Reports from real hardware are the most useful contribution right now, good or bad. Issues and pull requests are welcome.

## Licence

GPL-3.0-or-later; see [LICENSE](LICENSE). The catalogue files keep the licences of their sources: HYG (stars) and OpenNGC (deep sky) under CC BY-SA 4.0, d3-celestial (constellation lines) under BSD-3-Clause; details in [data/LICENSES.md](data/LICENSES.md). The web interface bundles Preact (MIT), htm (Apache-2.0) and Astronomy Engine (MIT).
