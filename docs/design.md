# Rockerstep: design

Open firmware for a GoTo and push-to Dobsonian on one FYSETC E4 board (ESP32-WROOM-32, 16 MB flash,
4× TMC2209). It was written for a 16-inch truss Dobsonian, to replace OnStepX on it.

Status: see the checklist at the end. Wiring is in [hardware.md](hardware.md), the first flash and the
bench checklist in [first-flash.md](first-flash.md), the web API in [api.md](api.md).

## 1. Goals

1. Alignment, calibration and the sky catalogue must be **easy, precise and fast**.
2. A **great web interface** on the phone (Android Chrome). No app to install.
3. **One board.** Only passive parts are added (adapter, resistors, a diode-free LED plug).
4. Works with **all the usual apps**: SkySafari, Stellarium, KStars/INDI, NINA, SharpCap, ASCOM apps.
5. Every feature is **checked before the first flash**: unit tests, a full simulator, end-to-end tests,
   and the real firmware image running in QEMU.

## 2. Features

| Area | Feature |
|---|---|
| Position | Absolute MT6835 encoders on both axes. Position known at power-on, no homing. |
| Drive | Steppers give smooth motion; the encoders are the truth (dual loop). Slip and hand pushes are detected: the scope never fights you, and tracking continues from the new position. |
| Push-to | Phone radar (dot moves to the centre) + 8×8 LED radar on the rocker box (dark unless asked, off once the target is in the eyepiece field). |
| GoTo / tracking | Alt-az tracking with encoder correction; joystick with 4 speeds; park; guide pulses. |
| Alignment | Same floor spot: 0 stars. New spot: point at any 2 bright stars, no names needed. Every later sync improves the model. Location only needs to be roughly right. |
| Calibration | Setup wizard (sensor and motor directions and the real gear ratio measured by the encoders; the safe range measured by moving the tube by hand to both ends, with a 5 % margin); sky calibration (12-20 stars, fits the mechanical errors once). |
| Catalogue | ~9,000 stars, all NGC/IC, Messier, Caldwell, Herschel 400, Sun/Moon/planets. Search, Tonight list, your horizon, observing lists and logbook stored on the board. |
| Sky chart | Simple fast chart with the scope reticle and eyepiece field circles. |
| Thermal | Mirror fan (auto from mirror vs air temperature, cool-down ETA, pause button); dew heater (auto from the dew point). |
| Power | Battery gauge, low-battery warnings, heater and fan cut at critical level. |
| Apps | LX200 (OnStep/Meade dialect), ASCOM Alpaca (with discovery), Basic Encoder (SkySafari push-to). |
| Network | Own hotspot `Rockerstep-XXXX` away from home; joins home WiFi when in range; time from the phone; internet time at home. |
| Updates | Firmware update from the browser; automatic rollback if the new version doesn't come up. Settings backup/restore as a file. |
| Diagnostics | Live plots (encoder vs motor, tracking error), self-tests per device, log download. |

Later (pins reserved): focuser on the E0 driver, field derotator on the Z driver.

## 3. Hardware

### Pin map (FYSETC E4 V1.0, from the schematic)

| Function | ESP32 pin | Where on the E4 |
|---|---|---|
| Az motor step / dir | 27 / 26 | X driver (UART address 1) |
| Alt motor step / dir | 33 / 32 | Y driver (address 3) |
| Spare drivers | 14/12 (Z, addr 0), 16/17 (E0, addr 2) | focuser / derotator later |
| Motor enable (all) | 25 | shared |
| Driver settings (send only) | 15 | existing wire Z-MIN DIAG pin -> M-TX |
| Encoder bus SCK / MISO / MOSI | 18 / 19 / 23 | micro-SD slot (passive breakout adapter) |
| Az encoder select | 5 | micro-SD slot CS |
| Alt encoder select | 21 | I2C header P17 (SDA) |
| Air temperature + humidity (AM2302) | 22 | I2C header P17 (SCL); sensor powered from 3.3 V |
| LED radar (WS2812) | 13 | fan output P2 (fan-voltage jumper on 5 V, 470 Ω pull-up to 5 V in the plug) |
| Mirror fan | 4 | big output HEAT_BED (battery voltage) |
| Dew heater(s) | 2 | big output HEAT_E0 (battery voltage) |
| Mirror temperature (10 k NTC + 10 k in parallel) | 36 | TE thermistor input |
| Battery voltage (22 k top, 2.2 k bottom) | 39 | TB thermistor input |
| Drive switches (optional) | 34 / 35 | X-MIN / Y-MIN |

Notes:
- Y-MIN carries a 100 nF filter and the driver line has a 10 kΩ series resistor: with that 1 ms RC,
  reading the drivers back does not work. We stay send-only and re-send all driver settings every second.
- The fan output inverts (the transistor pulls the line low), so the firmware sends an inverted LED signal.
- 3.3 V for the encoders and the AM2302 comes from the SD slot (pin 4). Never feed 5 V to an ESP32 pin.
- The fan: a 24 V fan runs straight from the big output (PWM speed). A 12 V fan behind a small DC
  converter works too, then set the fan to on/off mode (no PWM).

### Mechanics assumed
The reference telescope has a single belt stage on both axes: a 16-tooth pulley on a Ø450 mm disc,
44.4:1 (the wizard measures the real ratio). Bench motor 1.8° (17HE19-2004S); 0.9° motors are also
supported. Tension screws engage and free the drives; optional switches tell the firmware which.

## 4. Architecture

```
 phone (web app) ──WebSocket JSON-RPC + HTTP──┐
 SkySafari / Stellarium / INDI ──LX200 TCP────┤
 NINA / SharpCap / ASCOM ──Alpaca HTTP + UDP──┤      core (portable C++20, no ESP-IDF code)
 SkySafari push-to ──Basic Encoder TCP────────┤  ┌───────────────────────────────────────────┐
                                              └─►│ net: HTTP/WS server, DNS, discovery       │
                                                 │ proto: lx200, alpaca, basicenc            │
                                                 │ app: settings, rpc, telemetry, assets     │
                                                 │ motion: mount, axis controller, limits    │
                                                 │ model: alignment (Wahba), LM calibration  │
                                                 │ astro: time, precession, nutation, refr.  │
                                                 │ hw: TMC2209, MT6835, AM2302, NTC, battery,│
                                                 │     LED radar, thermal logic               │
                                                 └───────────────┬───────────────────────────┘
                                                   HAL interfaces │
                                   ┌──────────────────────────────┴───────────────┐
                                   │ platform/esp32 (ESP-IDF 6.1)  │ platform/sim │
                                   │ GPTimer step ISRs, SPI, UART, │ physics, sky,│
                                   │ RMT, LEDC, ADC, WiFi, NVS, OTA│ POSIX sockets│
                                   └───────────────────────────────┴──────────────┘
```

Tasks on the ESP32: step ISRs (one GPTimer per axis, core 1); motion 500 Hz (encoders, control, core 1);
planner 20 Hz (sky maths, state machine); net (one select() loop, core 0); aux 10 Hz (sensors, thermal,
LEDs, driver refresh, persistence). The same `tick()` code runs in the simulator, threaded in real time
or single-threaded with a simulated clock for fast tests. `platform/web` compiles the core and the simulator
to WebAssembly for the browser demo.

Ports: HTTP 80 (sim 8080), Alpaca 11111 + UDP discovery 32227, LX200 / Basic Encoder 4030 and 9999
(protocol detected from the first byte), DNS 53 on the hotspot.

## 5. Key algorithms

- **Axis control:** angle estimate = motor steps / K + offset; the offset follows the encoder with a
  4 s time constant (0.2 s after a jump). Velocity command = target rate + smooth square-root law on the
  error (no overshoot), clamped to max speed and acceleration. Slip / hand push: encoder motion that the
  motor didn't command -> axis goes FREE (motor stops), resumes from the new position when still.
- **Without angle sensors** (`axes[i].encoder` false): the estimate is the step count alone. Altitude counts
  from the level tube, azimuth from anywhere (the alignment finds it). Freeing a drive or changing the step
  scale loses the position and the alignment; parked motors keep their holding current. The altitude zero is
  refitted from three stars on, even on top of a sky calibration, because it is set by hand every night.
- **Sky pipeline:** J2000 -> apparent (precession IAU 2006, nutation main terms, aberration) -> hour
  angle -> alt/az -> refraction (site temperature/pressure) -> mount frame via rotation R -> mechanical
  terms -> encoder angles. Inverse by fixed-point iteration.
- **Alignment:** R (base direction + tilt, also absorbs location errors) by Wahba's problem (Davenport
  q-method) from all session points; 1 point = azimuth only, keeping the last tilt. Star identification
  (2 unnamed stars) in the web app: pair angle + altitudes + handedness against bright stars and planets.
- **Sky calibration:** Levenberg-Marquardt over R + IE, CA, NPAE, az encoder harmonics (1x, 2x), alt
  encoder/flexure terms; reports RMS before/after and per-point residuals.
- **Thermal:** fan full when mirror-air > 1.0 °C, quiet 0.3-1.0, off below (hysteresis); cool-down ETA
  from an exponential fit. Heater power ramps as air-dew point spread falls from 5 °C to 1 °C, capped
  by the heater's safe duty.

## 6. Verification ("checked before flashing")

| Level | What | Where |
|---|---|---|
| Unit (C++) | astro vs astropy reference data; model fits recover known errors; axis control; TMC/MT6835/AM2302 encoding with known vectors; LX200/Alpaca/HTTP/WS parsers; settings; thermal; LED radar | local gcc |
| Simulator | Full firmware on Linux with simulated mount (belt creep, drum eccentricity, slip, encoder errors and noise, true sky with tilt and mechanical errors), sensors and network | local |
| End-to-end (node) | Web RPC session (time, 2-star alignment with identification, GoTo accuracy against the true sky, push-to, tracking), LX200 as Stellarium/SkySafari send it, Alpaca, Basic Encoder, OTA upload, settings backup/restore | local, against sim and QEMU |
| Alpaca conformance | ASCOM ConformU against the simulator | build machine |
| Target build | ESP-IDF 6.1.1, -Wall -Werror, size and stack checks | build machine |
| QEMU | The real ESP32 image with simulated hardware and emulated Ethernet; e2e suite runs against it | build machine |
| Bench (needs the board) | The bench checklist: encoders, motor directions, LEDs, fan, heater, sensors | on the board |

## 7. Phases and status

- [x] P0 Plan, toolchain (ESP-IDF 6.1.1, QEMU, esbuild, astropy), catalogue data
- [x] P1 Core: astro, model, motion, hw logic, settings, with unit tests
- [x] P2 Protocols and network: HTTP/WS, RPC, LX200, Alpaca, Basic Encoder, DNS, discovery
- [x] P3 Simulator and end-to-end tests
- [x] P4 Web interface
- [x] P5 ESP32 platform layer, target build, QEMU run, e2e on QEMU
- [x] P6 Review, bug hunt, docs (wiring, first flash, bench checklist)
- [x] P7 First flash on the real board, installer page and browser demo
- [ ] P8 Bench checklist: motors, angle sensors ([first-flash.md](first-flash.md))

### Verification results (2026-12-08)

| Check | Result |
|---|---|
| C++ unit tests (host) | 75 tests, 1719 checks, 0 failures; also clean under ASan/UBSan |
| astro vs astropy (48 random cases) | GMST exact, GAST 0.21″, apparent place 0.30″, alt/az 0.70″, refraction < 0.01″ above 15° |
| Pointing in simulation (true mount with 21′ index error, tilt, mechanical errors) | 2 stars ~30′; 3 stars 2–4′; after sky calibration 0.1–0.8′; tracking 20 min 0.4″ RMS |
| Web logic tests (node) | 48/48; star identification 88.5 % automatic, 0 % confidently wrong (level base, 0.2° noise) |
| Network e2e (node, real sockets) against the simulator | 13/13, also with ASan/UBSan |
| Network e2e against the real ESP32 image in QEMU | 12/12 (+1 simulator-only), restore with restart included |
| Web click-through (headless Chromium) against the simulator | 17/17; 160 screenshots, no console errors, red-only night mode, readable contrast in the Dark theme |
| ASCOM ConformU 4.5.3 (conformance + Alpaca protocol) against the simulator | "no errors, warnings or issues" (`tests/e2e/conformu-report.txt`) |
| Installer page with the real E4 (2026-12-23, over USB) | 0.1.1 to 0.2.0 in 140 s, settings, alignment and user data unchanged; Improv: device information, network list, wrong password reported and the old network rejoined; settings form read and saved |
| Installer page, own install flow | 16 click-through runs with a simulated board; real E4: 0.2.1 installed again in 39 s, settings unchanged, 8 networks listed |
| Browser demo (WebAssembly) | GoTo and push-to reach the target in headless Chromium |
| Firmware update in QEMU | wrong image refused; valid image installed; unconfirmed image rolled back; confirmed image kept |
| ESP32 target build (-Werror) | board image 1.95 MB (4 MB slot), QEMU image 1.57 MB |
| Independent review of the board layer against the IDF 6.1.1 sources | no blocking issue; 13 improvements applied |

All rows were run again on the current code, after the setup wizard was reworked and the project was
renamed, except three that date from before: the pointing measurements, the install-and-rollback run
of the firmware update in QEMU (the refused-image cases are part of the network tests and were run
again), and the board-layer review. The web click-through also passed against the QEMU image before
the wizard was reworked; it has not been repeated there.

Only the real board can show: step pulse timing on the drivers, encoder SPI over the real cables, the
driver UART through the E4's filter, WS2812 timing through the fan transistor, ADC offsets, the AM2302
on 3.3 V, WiFi range and the Android captive-portal prompt, keep-screen-on over plain http, and the
motion-loop timing on the real CPU (logged one minute after start).

## 8. Risks

| Risk | Mitigation |
|---|---|
| Android keeps the phone on mobile data when the hotspot has no internet | DNS answers everything locally; docs explain the "Stay connected" prompt; to verify on the phone |
| Keep-screen-on needs https in Chrome | video fallback; to verify on the phone |
| WS2812 through the fan transistor | inverted RMT output, timing margins; LED test pattern in the self-test |
| AM2302 accuracy near 100 % RH | good enough for dew warnings; heater has a manual mode |
| ESP32 ADC is non-linear above 2.45 V | 10 k parallel resistor keeps the NTC input below 2.3 V; battery divider below 2.35 V at 21 V |
| Things only the board can show (real SPI/UART timing, ADC offsets) | bench checklist, conservative defaults, motors never move without a command |

## 9. Licences
Firmware: GPL-3.0-or-later. Catalogue data keeps its own licences
(OpenNGC CC-BY-SA-4.0, HYG CC-BY-SA-4.0, d3-celestial constellation lines BSD-3-Clause), listed in
`data/LICENSES.md`. Bundled web libraries (Preact, htm, astronomy-engine) are MIT.
