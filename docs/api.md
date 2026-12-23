# Rockerstep web API

The telescope serves the web interface and talks to it over one WebSocket. Everything here is the
contract between `core/app` (firmware) and `web/` (the phone interface).

Conventions:
- Angles in **degrees** (including RA, local sidereal time `lst` and the encoder angles `tAz`/`tAlt`), times in
  **milliseconds since 1970 UTC**, temperatures in °C.
- `epoch`: `"J2000"` (default; catalogue coordinates) or `"JNOW"` (apparent, equator/equinox of date).
- Azimuth is measured from North through East. Altitudes are true (refraction removed).
- `null` means unknown/not available.

## 1. HTTP routes (port 80; simulator: 8080)

| Method + path | Content |
|---|---|
| `GET /` | `index.html` (also any unknown path when it is a captive-portal check during first setup) |
| `GET /<asset>` | web assets, gzip-encoded, `ETag`; hashed file names are cached forever |
| `GET /cat/stars.json`, `/cat/dso.json`, `/cat/lines.json`, `/cat/dso_alias.json` | catalogues (section 5), gzip |
| `GET /ws` | WebSocket upgrade (section 2) |
| `GET /api/settings.json` | backup file (settings with passwords, alignment, user data), `Content-Disposition: attachment` |
| `POST /api/settings` | restore a backup (body = the backup JSON). Reply `{"ok":true}`; the telescope restarts after 1.5 s |
| `POST /api/ota` | firmware update: body = the raw `.bin` (`Content-Length` required). Reply `{"ok":true}` then restart, or `{"ok":false,"error":"..."}` |
| `GET /api/log.txt` | recent log lines |
| `GET /api/telemetry.csv` | last 60 s of axis errors/rates at 10 Hz |
| `GET /api/diag` | diagnostics JSON (same as RPC `diag.get`) |
| `GET /generate_204`, `/gen_204`, `/hotspot-detect.html`, `/connecttest.txt`, `/ncsi.txt` | captive-portal probes: redirect to `/` until setup is done, then the normal "internet OK" reply |

## 2. WebSocket `/ws`

Text frames with one JSON object each.

Client → telescope (request): `{"id": 17, "m": "mount.goto", "a": {"ra": 250.42, "dec": 36.46, "name": "M13"}}`

Telescope → client:
- reply: `{"t":"res","id":17,"ok":true,"r":<result>}` or
  `{"t":"res","id":17,"ok":false,"code":"BELOW_HORIZON","text":"That object is below your horizon limit."}`
  (`text` is plain words, ready to show to the user).
- on connect: `{"t":"hello","fw":"0.2.1","sim":false}` followed by a state message.
- state: `{"t":"state", ...}` about 10 times per second (section 4).

The client should send `time.set` right after connecting (phone clock), and send `mount.jog` every 100 ms
while a direction is held (the telescope stops 450 ms after the last one, and also when the socket closes).

Error codes: `NO_TIME`, `NOT_ALIGNED`, `BELOW_HORIZON`, `OUT_OF_LIMITS`, `PARKED`, `NO_ENCODER`, `NO_LEVEL`, `DRIVE_FREE`,
`BAD_PARAM`, `NO_TARGET`, `NEAR_SUN`, `NO_SAVED`, `FIT_FAILED`, `NO_SENSOR`, `TOO_BIG`, `STORE`, `UNKNOWN_METHOD`.

`NO_LEVEL`: the altitude axis has no sensor (`axes[1].encoder` false) and nobody has called
`wizard.setZero` since power-on, or the position was lost since.

## 3. Methods

### Time and place
| Method | Args | Result |
|---|---|---|
| `time.set` | `utcMs`, `tzMin` (minutes east of UTC, e.g. 120) | `{}` |
| `site.set` | `lat`, `lon` (east +), `elev`?, `name`? | site object |

### Mount
| Method | Args | Notes |
|---|---|---|
| `mount.goto` | `ra`, `dec`, `epoch`?, `pmra`?, `pmdec`? (mas/yr), `name`? | GoTo and track. Unparks automatically. Also becomes the shown target. |
| `mount.gotoAltAz` | `az`, `alt` | GoTo a horizon position, no tracking |
| `mount.target` | `ra`, `dec`, `epoch`?, `name`?, `radar`? (bool) | push-to target only (no motion); `radar:true` lights the LED radar |
| `mount.clearTarget` | | |
| `mount.stop` | | stops everything (GoTo, tracking, joystick) |
| `mount.track` | `on` | tracking on (from where it points now) / off |
| `mount.park`, `mount.unpark` | | |
| `mount.jog` | `az`, `alt` in -1..1 (fraction of the selected speed) | repeat every 100 ms while held; `0,0` stops |
| `mount.speed` | `index` 0..3 | 0 = 4x sidereal, 1 = 16x, 2 = 1°/s, 3 = maximum (configurable) |
| `mount.guide` | `dir` (`n`,`s`,`e`,`w`), `ms` | only while tracking |
| `mount.trackRate` | `rate`: `sidereal`,`lunar`,`solar` | |
| `mount.drives` | `on` (bool), `axis`? (0 az, 1 alt) | `on:true` re-engages both drives after a slip/free; `on:false` frees (push-to) |

### Alignment
| Method | Args | Result |
|---|---|---|
| `align.capture` | | `{id, t, mAz, mAlt, tAz, tAlt}`: the current position. `mAz`/`mAlt` are mount angles for star identification |
| `align.add` | `capture`? (id; omit = current position, i.e. a sync), `ra`, `dec`, `epoch`?, `pmra`?, `pmdec`?, `name` | alignment status + `id` |
| `align.remove` | `id` | status |
| `align.clear` | | status (start a new alignment) |
| `align.sameSpot` | | status (reuse the previous session's base orientation) |
| `align.status` | | status |

Alignment status: `{aligned, points, rms (arcmin), sameSpotAvailable, calibrated, tilt (deg),
list:[{id,name,t,ra,dec,resAz,resAlt (arcsec),enabled}], mech:{IE,CA,NPAE,ACEC,ACES,AC2C,AC2S,ECEC,ECES (arcmin)},
calib:{list:[...same as list...], last:{rmsBefore,rmsAfter (arcmin),terms:[names]}}}`

How the 2-star alignment without names works (web side): the user centres any bright star and taps; the app
calls `align.capture` (twice, for two stars). It then identifies the pair (section 6) and calls `align.add`
with `capture` and the identified coordinates for each.

### Sky calibration (once)
| Method | Args |
|---|---|
| `calib.add` | `ra`, `dec`, `epoch`?, `name` (records the current position: call after centring) |
| `calib.remove` | `id` |
| `calib.clear` | |
| `calib.fit` | `apply` (bool). Result: status + `rmsBefore`, `rmsAfter` (arcmin), `applied` |
| `calib.reset` | clears the mechanical terms |

### Settings and setup
| Method | Args | Result |
|---|---|---|
| `settings.get` | | settings (section 7); passwords shown as `"********"` |
| `settings.set` | a partial settings object (only the keys to change) | `{settings, warnings}` |
| `settings.reset` | `keepNetwork`? (default true) | settings |
| `wizard.encoders` | | `[{ok, fitted, known, raw, angle, crcErrors, status}, {...}]` (az, alt). `fitted` false: `angle` is counted from motor steps, and means nothing until `known` |
| `wizard.setZero` | `axis`, `angle` | the axis stands at `angle` now (alt: tube level = 0). Clears the alignment. With a sensor the zero is stored; without one it lasts until power-off or until the drives are freed |
| `wizard.move` | `axis`, `degrees` (signed axis degrees: + = up / clockwise, ≤ 90), `speed`: `"half"`/`"full"` of the axis maximum, or deg/s | one motor moves while the encoder measures it (direction, gear ratio). Altitude needs the measured range (`NO_LIMITS`), may not end outside it (`OUT_OF_LIMITS`), and stops at once if the encoder leaves it. Also stops if the axis moves > 1.5× the command, or the page disconnects. `BUSY` while a move runs. (`wizard.motorTest` = same, `speed` in deg/s) |
| `wizard.stop` | | hard stop: ends a wizard move at once (and stops the mount) |
| `wizard.motorTestResult` | | `{running, done, axis, sensor (false: nothing measured the move, no moved/directionOk/ratio), stopReason ("" or stopped/limit/runaway/encoder/timeout), encDelta, steps, expected, moved, directionOk?, ratio?}` |
| `wizard.range` | `action`? `start` / `stop` / (status) | range capture while the user moves the tube by hand to its ends: `{active, have, altMin, altMax, azSpan, alt}` (degrees; `alt` = now) |
| `wizard.rangeApply` | `margin`? (fraction of the range, default 0.05) | altitude limits = captured ends moved inward by the margin; sets `axes[1].rangeMeasured` |
| `wizard.setLimit` | `which`: `min`/`max` | sets the altitude limit to the current position |

Wizard recipe: `motorTest` axis 0 by +10° → if `moved` is false the drive is loose or the motor isn't
connected; if `directionOk` is false, flip `axes[i].motorReverse`; then set `axes[i].ratio` to `ratio`.
Encoder direction: the user moves the scope up / clockwise and the app checks the sign of the change in
`wizard.encoders` angle; if wrong, flip `axes[i].encReverse` (then re-do `setZero`).

### Thermal, power, LEDs
| Method | Args |
|---|---|
| `thermal.set` | `fanMode`/`heaterMode` (`off`,`on`,`auto`), `heaterManual`, `heaterMax`, `fanQuiet`, `fanHigh` (0..1), `fanOnOff` (bool), `pauseFanMin` (0 = resume) |
| `thermal.calibrateMirror` | (scope indoors for hours: mirror sensor := air sensor) |
| `power.calibrate` | `volts` (what a multimeter shows) |
| `leds.radar` | `on` |
| `leds.test` | `seconds` (orientation test pattern: bright pair at the right edge = +azimuth, top = +altitude) |

### Network and system
| Method | Result |
|---|---|
| `wifi.status` | `{mode, apOn, apSsid, apIp, apClients, staConnected, staSsid, staIp, staRssi}` |
| `wifi.scan` | args `start`? (default true). Returns at once: `{networks:[{ssid, rssi, secure}], scanning}` with the last results; `start` begins a background scan (~3 s). Call again with `start:false` about once a second while `scanning` is true |
| `system.info` | `{fw, build, idf, chip, reset, uptime, heapFree, simulator}` |
| `system.reboot` | |
| `system.factoryReset` | `confirm: true` |
| `diag.get` | encoders, drivers, sensors, sys, net |
| `diag.log` | string |

### User data (stored on the telescope)
| Method | Args |
|---|---|
| `user.get` | `key` → value or null |
| `user.set` | `key`, `value` (any JSON, ≤ 16 KB) |
| `user.delete` | `key` |
| `user.list` | → keys |

Keys: 1-12 characters `a-z 0-9 _`. Used by the web app: `lists` (observing lists), `log` (logbook),
`horizon` (array of `[az, alt]` points of the local horizon), `favorites`, `prefs`.

## 4. State message

```json
{"t":"state","seq":123,"utc":1765224000000,
 "time":{"valid":true,"src":"phone","tz":120},
 "mount":{"state":"tracking","tracking":true,"aligned":true,"parked":false,"slewing":false,"speed":2,
   "rate":"sidereal","guiding":false,
   "ra":250.5,"dec":36.4,"raJ":250.4,"decJ":36.46,"az":80.1,"alt":55.3,"lst":258.0,
   "axes":[{"enc":80.1,"err":1.2,"rate":0.003,"ok":true,"sensor":true,"known":true,"free":false,"userFree":false,"slip":false,"limit":false},{...}],
   "target":{"name":"M13","ra":..,"dec":..,"raJ":..,"decJ":..,"az":..,"alt":..,"dAz":-1.2,"dAlt":0.4,
             "dist":1.27,"inField":false,"reachable":true} | null},
 "align":{"aligned":true,"points":2,"rms":1.3,"sameSpot":true,"calibrated":false},
 "env":{"mirror":12.1,"air":9.4,"rh":71,"dew":4.3,"delta":2.7,"fan":1,"fanMode":"auto",
        "fanReason":"cooling the mirror","fanPaused":false,"heater":0,"heaterMode":"auto","eta":24,"dewRisk":false},
 "power":{"v":19.6,"pct":78,"src":"battery","eta":null,"level":0},
 "leds":{"radar":false,"mode":"auto"},
 "field":0.43,
 "test":{"running":false,"done":true,"axis":0},
 "alerts":[{"code":"SLIP_AZ","text":"Azimuth drive is slipping or loose...","level":1}],
 "sys":{"up":1234,"fw":"0.2.1","ota":false}}
```

- `mount.state`: `idle`, `slewing`, `tracking`, `jogging`, `parking`, `parked`.
- `ra/dec` (apparent) and `raJ/decJ` are `null` until aligned. `az/alt` are always present (mount angles
  until aligned).
- `target.dAz`/`dAlt`: how far to move each axis (degrees, signed: + = increase azimuth / raise the tube).
  `dist`: distance on the sky. `inField`: inside the current eyepiece's field (`field` = radius in degrees).
- `axes[i].free`: that drive is not driving (pushed, slipping or freed); `slip`: needs `mount.drives on`.
- `alerts[].level`: 0 info, 1 warning, 2 error.

## 5. Catalogue files (`/cat/*`, J2000 degrees)

- `stars.json`: `{"v":1,"src":..,"fields":["ra","dec","pmra","pmdec","mag","bv","name","desig","hip","con"],"rows":[[...]]}`
  8,920 stars to V 6.5, brightest first; `pmra` includes cos(dec), mas/yr; `name` = IAU proper name or "";
  `desig` like "α UMi" or "61 Cyg"; some companion rows sit within arcseconds of a bright star (merge < 1′).
- `dso.json`: `{"v":1,"fields":["id","m","c","type","ra","dec","mag","maj","min","pa","con","name","h400","sb"],"rows":[...]}`
  13,371 objects. `m` Messier no. (0 = none), `c` Caldwell no., `h400` 1/0, `type` OpenNGC code
  (G, GPair, GTrpl, GGroup, GCl, OCl, Cl+N, *Ass, PN, HII, EmN, RfN, Neb, SNR, DrkN, Nova, *, **, Other),
  `maj`/`min` arcmin, `sb` surface brightness.
- `dso_alias.json`: `{"v":1,"src":..,"alias":{"NGC 2244":"NGC 2239", ...}}` duplicates folded into another id
  (search must use it).
- `lines.json`: `{"v":1,"lines":[{"con":"UMa","pts":[[[ra,dec],...],...]}],"labels":[{"con","name","ra","dec"}]}`.
  Polylines may cross RA 0/360: draw on the sphere.
- Sun, Moon and planets are computed in the browser (astronomy-engine).

## 6. Star identification (web side)

Inputs: two captures `c1, c2` (`mAz, mAlt` in degrees, `t` in ms) of bright objects the user centred.
1. Candidates: stars with V ≤ 2.5 plus the bright planets (V ≤ 1.5) that are above the horizon at the capture
   times. Compute each candidate's true alt/az at `t1` and `t2` (site latitude/longitude from settings).
2. For each ordered pair (A at t1, B at t2), A ≠ B: compare the angle between the two mount vectors
   (from `mAz, mAlt`) with the angle between the two sky vectors (from the candidates' az/alt at their
   own times). Keep pairs within 0.6°.
3. Altitude check (base roughly level): |alt(A) − mAlt1| < 8° and the same for B.
4. Handedness: the sign of `(m1 × m2)·up` must equal the sign of `(s1 × s2)·up`.
5. Score = angle mismatch + 0.1 × altitude mismatch; best pair wins if it is clearly better than the second
   (score difference > 0.3°), otherwise ask the user to pick from the top 3 or add a third star.

The web app uses this as its `'spec'` model and by default a refined `'fit'` model (`web/src/lib/starid.js`):
the same candidate filters (steps 1-4), but each candidate pair also gets its own estimate of the altitude-zero
error `e` (the bubble-level zero is never perfect; a common altitude error changes the angle between two
pointings by up to ~1.2 e) and of the base tilt (a rotation fitted to the pair). Score =
(angle mismatch / 0.3°)² + (e / 0.7°)² + (tilt / 1.5°)² + 0.5 × magnitude (people pick bright stars). The best
pair is accepted when it beats the second by 4 score units and its fit alone scores below 9; otherwise the user
picks from the top 3 or adds a third star. In simulation (0.2° noise, random sites and times): level base 88.5 %
identified automatically, 11.5 % user pick, 0 % confidently wrong (the plain `'spec'` scoring: 62.5 / 31.8 / 2.8 %).

## 7. Settings object (`settings.get`)

```json
{"site":{"lat":44.43,"lon":26.1,"elev":80,"name":"Bucharest","tz":120},
 "axes":[{"motorSteps":200,"microsteps":32,"ratio":44.4,"motorReverse":false,"encoder":true,"encReverse":false,"encZero":0,
          "runMa":800,"holdMa":400,"slewMa":1200,"maxSpeed":10,"accel":4,"limits":false,"limitMin":-5,"limitMax":90,
          "switchEnabled":false,"switchEngagedLow":true,"harmCos":[],"harmSin":[],"stepsPerDeg":789.33},{...alt...}],
 "drivers":{"rsense":0.11,"stealthChop":false},
 "mount":{"parkAlt":89,"parkKeepAz":true,"parkAz":0,"horizonAlt":0,"guideRate":0.5,"jog":[4,16,240,0]},
 "optics":{"aperture":406,"focal":1829,"eyepieces":[{"name":"26 mm","focal":26,"afov":60}],"eyepiece":0,"fieldRadius":0.43},
 "wifi":{"apSsid":"Rockerstep-1A2B","apPass":"********","apChannel":6,"apAlways":true,"sta":[{"ssid":"Home","pass":"********"}],"hostname":"rockerstep"},
 "thermal":{"fanMode":"auto","fanHigh":1,"fanQuiet":0.5,"fanOnOff":false,"deltaHigh":1,"deltaOff":0.3,"noSensorMinutes":60,
            "heaterMode":"auto","heaterManual":0.3,"heaterMax":0.5,"spreadStart":5,"spreadFull":1,"mirrorOffset":0,
            "ntc":{"r25":10000,"beta":3950,"rParallel":10000}},
 "power":{"type":"makita18","customEmpty":15,"customFull":21,"rTop":22000,"rBottom":2200,"calib":1},
 "leds":{"rotation":0,"flipX":false,"flipY":false,"serpentine":false,"brightness":6,"trayCount":0,"trayLevel":0,"radar":"auto"},
 "proto":{"lx200J2000":false,"encoderCounts":36000},
 "setupDone":false}
```
Battery types: `makita18`, `usbpd20`, `lead12`, `lifepo4_12`, `custom`. `leds.radar`: `off`, `auto` (only when
asked), `always`. To send a password, set the plain text; `"********"` keeps the old one.

## 8. Other apps (same telescope)

| App | How to connect |
|---|---|
| SkySafari | Telescope type "Meade LX200 Classic" (GoTo) or "Basic Encoder System" (push-to); WiFi, IP of the telescope, port 4030 |
| Stellarium | Telescope control → LX200 over TCP, port 4030 (or 9999), JNow |
| KStars/INDI | "LX200 Basic" or "LX200 OnStep" over TCP port 9999 |
| NINA, SharpCap, ASCOM | ASCOM Alpaca: discovery on UDP 32227, HTTP port 11111, Telescope device 0 |

## 9. USB port

115200 baud, shared with the log. Used by the installer page (`site/`); code in `core/net/usb.*`.

- **Improv Serial** packets (<https://www.improv-wifi.com/serial/>): WiFi settings, current state, device
  information (`Rockerstep`, version, `ESP32`, host name), network list, host name, network state. A new
  network is tried first and saved only when the telescope has joined it (35 s at most); otherwise it
  goes back to the networks it knows.
- **RPC lines**: `RPC {"id":1,"m":"settings.get","a":{}}` and a newline. The answer is one line,
  `RPC {"id":1,"ok":true,"r":...}` or `RPC {"id":1,"ok":false,"code":"...","text":"..."}`. Allowed:
  `system.info`, `settings.get`, `settings.set`, `site.set`, `time.set`, `wifi.status`. Nothing on this port
  moves the telescope.
