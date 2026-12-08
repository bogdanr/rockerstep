# rockerstep — GoTo / push-to firmware for an alt-az Dobsonian on one FYSETC E4 board

Open firmware (GPL-3.0) for a home-built GoTo Dobsonian: absolute magnetic encoders on both axes,
stepper drives, mirror fan, dew heater, battery gauge and an 8×8 LED "radar", all on a single
FYSETC E4 board (ESP32 + 4× TMC2209). You control it from the phone's browser; SkySafari, Stellarium,
KStars/INDI, NINA, SharpCap and other ASCOM apps connect too.

- **No app to install.** The telescope makes its own WiFi hotspot; open the page and the setup
  wizard walks you through everything.
- **Alignment without knowing star names.** Centre any two bright stars; the phone works out which
  they were. Same floor spot as last time: no stars at all.
- **The encoders are the truth.** Push the tube by hand at any time: the drives let go, tracking
  continues from the new place. A slipping drive is noticed and stopped.
- **Sky catalogue on the telescope:** ~9,000 stars, all NGC/IC objects, Messier, Caldwell,
  Herschel 400, planets; a "Tonight" list ranked for your sky and your aperture; your own horizon.

Status: **not yet run on the real board.** Everything is tested in simulation (unit tests, a full
simulator of the telescope and sky, end-to-end tests over the network, ASCOM ConformU) and the real
firmware image runs in the QEMU ESP32 emulator. The first flash should follow the bench checklist below.

| Directory | Contents |
|---|---|
| `core/` | portable C++20: astronomy, pointing model, motion control, devices, app, network, protocols |
| `platform/esp32/` | ESP-IDF 6.1 project for the E4 (and the QEMU test build) — see its README |
| `platform/sim/` | Linux simulator of the whole telescope (`rockerstep-sim`) |
| `web/` | the phone interface (Preact + htm, bundled with esbuild) |
| `data/` | star and deep-sky catalogues (with their licences) |
| `tests/` | unit tests (C++), web logic tests and end-to-end tests (node) |
| `docs/api.md` | the web API, also the reference for the protocols |
| `PLAN.md` | design, pin map, verification plan |

## Wiring (FYSETC E4 V1.0)

All additions are passive: plugs, a micro-SD breakout and a few resistors. **Never connect 5 V or the
battery to an ESP32 pin**; the encoders and the air sensor run on 3.3 V.

### Board preparation (as for OnStepX)
- Factory UART jumper caps (GPIO21/22 → driver UART) and the DIAG jumper caps: **off**.
- The wire from the Z-MIN signal pin (GPIO15) to M-TX: **keep** (the drivers are programmed over it).
  Leave the Z-MIN connector (P12) itself **empty**: a probe or switch there would pull that line down.
- A wire from M-RX to Y-MIN, if you added one for read-back tests: **remove** (Y-MIN is the altitude
  drive-switch input).

### Motors
| Axis | Driver socket | Notes |
|---|---|---|
| Azimuth | X | coils on pins 1–2 and 3–4 of the socket (check your cable: StepperOnline 17HE19-2004S is black–blue and green–red) |
| Altitude | Y | same |
| (spare) | Z, E0 | held at zero current; reserved for a focuser / field derotator |

Directions and the real gear ratio are measured by the setup wizard; you don't have to get the motor
direction right.

### Encoders (MT6835 boards, SPI)
The SPI bus comes out of the micro-SD slot through a passive micro-SD breakout card.

| Signal | micro-SD pin | ESP32 | Az encoder | Alt encoder |
|---|---|---|---|---|
| 3.3 V | 4 (VDD) | — | VCC | VCC |
| GND | 6 (VSS) | — | GND | GND |
| SCK | 5 (CLK) | GPIO18 | SCK | SCK |
| MISO | 7 (DAT0) | GPIO19 | SDO/MISO | SDO/MISO |
| MOSI | 3 (CMD) | GPIO23 | SDI/MOSI | SDI/MOSI |
| CS az | 2 (CD/DAT3) | GPIO5 | CS | — |
| CS alt | I2C header P17 SDA | GPIO21 | — | CS |

(micro-SD pin numbers; the breakout's labels may use the SD names CLK, CMD, DAT0, CD/DAT3.)
Use short twisted or shielded cable; the bus runs at 2 MHz. Each encoder needs its magnet centred
on the axis, 0.5–1.5 mm from the chip; the web interface shows "weak magnet" if it is too far.

### Sensors
| Sensor | Where | ESP32 | Notes |
|---|---|---|---|
| AM2302 (air temperature + humidity) | I2C header P17 SCL | GPIO22 | power from 3.3 V (not 5 V) |
| Mirror temperature: 10 k NTC (B 3950) | TE thermistor input | GPIO36 | put a **10 kΩ resistor in parallel** with the NTC in the plug |
| Battery voltage | TB thermistor input | GPIO39 | 22 kΩ from battery + to the TB signal pin, 2.2 kΩ from TB signal to GND |
| Drive engaged switches (optional) | X-MIN / Y-MIN | GPIO34 / 35 | switch to GND, closed = drive engaged |

### Outputs
| Output | Where | ESP32 | Notes |
|---|---|---|---|
| Mirror fan | HEAT_BED | GPIO4 | runs at battery voltage (20 V with the USB-PD trigger): a 24 V fan directly (speed control), or a 12 V fan behind a small DC-DC converter (set the fan to on/off mode) |
| Dew heater(s) | HEAT_E0 | GPIO2 | battery voltage; for a 12 V heater on 20 V set "heater maximum" to 0.36 so it never gets more than its rated power |
| LED radar + tray light (WS2812) | fan plug P2 | GPIO13 | fan-voltage jumper on **5 V**; LED 5 V from P2 +, LED GND from any GND pin, LED DIN from P2 −, and a **470 Ω resistor between P2 + and P2 −** in the plug. The board's transistor inverts the signal; the firmware sends it inverted |

## First flash

Build (or take the released binaries), then flash over USB — see `platform/esp32/README.md`. The
first time, erase the whole flash: OnStepX/Marlin leave their own data where this firmware keeps its
WiFi calibration and settings.

```sh
cd platform/esp32
idf.py -p /dev/ttyUSB0 erase-flash     # first time only (keep your full-flash backup to go back)
idf.py -p /dev/ttyUSB0 flash
```

## First start

1. Power the board. Join the WiFi hotspot **Rockerstep-XXXX** (password `telescope`) with the phone.
2. Android may say "no internet": choose **Stay connected**. Open **http://192.168.4.1** (the setup page
   usually opens by itself the first time).
3. The setup wizard asks for your location and (optionally) your home WiFi, then checks the encoders,
   motors, LED radar and sensors one by one.

At home, once the telescope knows your home WiFi, it is also reachable as **http://rockerstep.local**
(or at the address your router gives it) and takes the time from the internet.

## Bench checklist (before the board goes into the telescope)

Do these in order; stop at the first one that fails and look at Settings → Diagnostics and the log.

1. **USB power only, nothing connected.** The hotspot appears; the page loads; Diagnostics shows the
   firmware version, "reset: power-on", and one minute after start the log shows the loop timings
   (motion loop average well under 1000 µs).
2. **Encoders** (USB power is enough). Diagnostics → encoders: both "ok", no CRC errors; turn each
   magnet by hand and watch the angle follow; "weak magnet" must not show.
3. **Sensors.** Air temperature/humidity plausible (AM2302 needs ~2 s after power-up); mirror
   temperature near room temperature with the NTC, "no sensor" without it; battery voltage within
   0.2 V of a multimeter (adjust the battery calibration in Settings if not).
4. **LED radar.** Setup wizard → LED test: the centre glows dim, a bright bar on the right (+azimuth)
   and a dot at the top (+altitude). If the image is rotated or mirrored, fix it in the same step.
   If nothing lights: check the 5 V jumper and the 470 Ω resistor. If the LEDs light in wrong colours
   or flicker, the line is too slow for the WS2812 timing: try 330 Ω instead of 470 Ω.
5. **Fan and heater** (battery connected). Comfort → fan On, then heater On at a low level: the fan
   spins, the heater warms. Back to Auto.
6. **Motors** (battery connected, belts off or motors free to turn). Standby power about 2 W. Setup
   wizard → motor test, one axis at a time: the motor turns briefly and smoothly. (The measured gear
   ratio is only meaningful on the telescope; don't apply it on the bench.)
7. **Firmware update path.** Settings → Firmware: upload the same `rockerstep.bin` again; the board
   restarts and the version shows "confirmed" after 30 s.

On the telescope, run the full setup wizard (encoder directions, motor test with "apply", altitude
zero with a level, limits), then a two-star alignment, then the sky calibration once.

## Licences
Firmware: GPL-3.0-or-later. Catalogue data keeps its own licences (`data/LICENSES.md`). Bundled web
libraries (Preact, htm, astronomy-engine): MIT.
