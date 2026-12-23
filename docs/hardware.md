# Hardware and wiring

Everything electrical sits on one FYSETC E4 board. The additions are passive: plugs, a micro-SD
breakout card and a few resistors.

**Never connect 5 V or the battery to an ESP32 pin.** The angle sensors and the air sensor run on 3.3 V.

## Parts

| Part | Notes |
|---|---|
| FYSETC E4 V1.0 | ESP32-WROOM-32 with 16 MB flash and four TMC2209 drivers. Sold as a 3D-printer board. |
| 2 stepper motors, NEMA 17 | One per axis. 1.8° and 0.9° motors are both supported. The author uses StepperOnline 17HE19-2004S (1.8°). |
| A reduction on each axis | Belt or friction drive of your own design. The author's is a single belt stage of about 44:1 on both axes. The setup wizard measures the real ratio, so it does not have to be a round number. |
| 2 MT6835 magnetic encoder boards | One on each axis, with a diametrically magnetised magnet centred on the axis, 0.5–1.5 mm from the chip. |
| Passive micro-SD breakout card | Brings the SPI bus out of the board's micro-SD slot. |
| Power, 12–24 V | A battery or a supply. The author uses a USB-C power bank with a 20 V PD trigger. |

Optional:

| Part | What it adds |
|---|---|
| AM2302 air sensor | Air temperature and humidity: the dew point and the automatic dew heater. |
| 10 kΩ NTC (B 3950) on the mirror | Mirror temperature: automatic fan and a cool-down estimate. |
| Mirror fan | 24 V fan directly (speed control), or a 12 V fan behind a small DC-DC converter (on/off). |
| Dew heater | Driven from the battery voltage with a power cap. |
| 8×8 WS2812 panel | The "LED radar" on the rocker box: shows which way to push. Dark unless you ask for it. |
| Two switches | Tell the firmware whether each drive is engaged. |

## Pin map

| Function | ESP32 pin | Where on the E4 |
|---|---|---|
| Azimuth motor step / dir | 27 / 26 | X driver (UART address 1) |
| Altitude motor step / dir | 33 / 32 | Y driver (address 3) |
| Spare drivers | 14/12 (Z, address 0), 16/17 (E0, address 2) | reserved for a field derotator and a focuser |
| Motor enable (all) | 25 | shared |
| Driver settings (send only) | 15 | wire from the Z-MIN signal pin to M-TX |
| Encoder bus SCK / MISO / MOSI | 18 / 19 / 23 | micro-SD slot |
| Azimuth encoder select | 5 | micro-SD slot CS |
| Altitude encoder select | 21 | I2C header P17 (SDA) |
| Air sensor (AM2302) | 22 | I2C header P17 (SCL) |
| LED radar (WS2812) | 13 | fan output P2 |
| Mirror fan | 4 | HEAT_BED |
| Dew heater | 2 | HEAT_E0 |
| Mirror temperature | 36 | TE thermistor input |
| Battery voltage | 39 | TB thermistor input |
| Drive-engaged switches | 34 / 35 | X-MIN / Y-MIN |

## Board preparation

- Factory UART jumper caps (GPIO21/22 → driver UART) and the DIAG jumper caps: **off**.
- Add a wire from the Z-MIN signal pin (GPIO15) to M-TX: the drivers are programmed over it. If the
  board ran OnStepX before, that wire is already there: **keep** it.
- Leave the Z-MIN connector (P12) itself **empty**: a probe or switch there would pull that line down.
- A wire from M-RX to Y-MIN, if you added one for read-back tests: **remove** it (Y-MIN is the
  altitude drive-switch input).

The firmware only sends to the drivers and re-sends all their settings every second. Reading back is
not possible on this board: the line has a filter that is too slow for it.

## Motors

| Axis | Driver socket | Notes |
|---|---|---|
| Azimuth | X | coils on pins 1–2 and 3–4 of the socket (check your cable: the 17HE19-2004S is black–blue and green–red) |
| Altitude | Y | same |
| (spare) | Z, E0 | held at zero current |

You don't have to get the motor direction right: the setup wizard measures it, together with the
real gear ratio. (Without angle sensors you tell it which way the axis went, and you type the gear ratio.)

The default currents are 800 mA running, 1200 mA slewing and 400 mA holding (RMS), for 2 A motors. The
drivers need their heat sinks. If a motor gets too hot to touch or skips steps, change them in
More → Settings → Motor currents.

## Angle sensors (MT6835 boards, SPI)

| Signal | micro-SD pin | ESP32 | Azimuth encoder | Altitude encoder |
|---|---|---|---|---|
| 3.3 V | 4 (VDD) | — | VCC | VCC |
| GND | 6 (VSS) | — | GND | GND |
| SCK | 5 (CLK) | GPIO18 | SCK | SCK |
| MISO | 7 (DAT0) | GPIO19 | SDO/MISO | SDO/MISO |
| MOSI | 3 (CMD) | GPIO23 | SDI/MOSI | SDI/MOSI |
| CS azimuth | 2 (CD/DAT3) | GPIO5 | CS | — |
| CS altitude | I2C header P17 pin 2 (SDA) | GPIO21 | — | CS |

The P17 header is, from pin 1: SCL, SDA, GND, **+5 V**. Never connect its pin 4 to an encoder board
or a 3.3 V sensor; take 3.3 V from the micro-SD VDD pin.

These are micro-SD pin numbers; the breakout's labels may use the SD names CLK, CMD, DAT0, CD/DAT3.
Use short twisted or shielded cable: the bus runs at 2 MHz. The web interface shows "weak magnet"
if a magnet is too far from its chip.

The sensors can come later. Without them choose "Not fitted" in the setup wizard: the telescope counts
motor steps from the level tube.

## Sensors

| Sensor | Where | ESP32 | Notes |
|---|---|---|---|
| AM2302 (air temperature and humidity) | I2C header P17 SCL | GPIO22 | power from 3.3 V, not 5 V |
| Mirror temperature: 10 kΩ NTC (B 3950) | TE thermistor input | GPIO36 | put a **10 kΩ resistor in parallel** with the NTC in the plug |
| Battery voltage | TB thermistor input | GPIO39 | 22 kΩ from battery + to the TB signal pin, 2.2 kΩ from the TB signal pin to GND |
| Drive-engaged switches | X-MIN / Y-MIN | GPIO34 / 35 | switch to GND, closed = drive engaged |

The parallel resistor and the divider keep both inputs below 2.35 V, where the ESP32's converter
is still linear.

## Outputs

| Output | Where | ESP32 | Notes |
|---|---|---|---|
| Mirror fan | HEAT_BED | GPIO4 | Runs at battery voltage. A 24 V fan directly (speed control), or a 12 V fan behind a small DC-DC converter (set the fan to on/off mode). |
| Dew heater | HEAT_E0 | GPIO2 | Runs at battery voltage. For a 12 V heater on 20 V set "heater maximum" to 0.36, so it never gets more than its rated power. |
| LED radar (WS2812) | fan plug P2 | GPIO13 | Fan-voltage jumper on **5 V**. LED 5 V from P2 +, LED GND from any GND pin, LED DIN from P2 −, and a **470 Ω resistor between P2 + and P2 −** in the plug. |

The fan output's transistor inverts the signal, so the firmware sends the LED data inverted. If the
LEDs light in wrong colours or flicker, the line is too slow: try 330 Ω instead of 470 Ω.
