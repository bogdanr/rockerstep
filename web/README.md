# Telescope web interface

The phone interface of Rockerstep: served by the telescope over its WiFi, talks to it over one
WebSocket (`docs/api.md` is the contract). Android Chrome first; works on any recent browser.
Two dark themes: Night (red), pure black with red light only, the default; and Dark, neutral greys
with one amber accent, one tap away in the status bar. The setup wizard always uses Dark.

No install step, no `node_modules`: Preact, htm and Astronomy Engine are vendored in `vendor/`
(see `vendor/README.md`), the source runs directly in the browser as ES modules during development,
and `tools/build-web.sh` bundles it with esbuild for the firmware.

## Structure

```
index.html          page shell: critical inline CSS (black before anything loads), dev import map
src/main.js         entry: theme, connection, render, wake lock, catalogues after first paint
src/app.css         all styles; night/dark tokens (--ink-*, --raise-*, --rule-*, --accent, --danger), --dim brightness
src/lib/            pure logic, no DOM (unit-tested with node):
  vec.js              angles, unit vectors, 3x3 rotations
  coords.js           time, sidereal time, precession, J2000 <-> alt/az frames, refraction, transits
  sky.js              Sun, Moon, planets, twilight, rise/set (Astronomy Engine)
  catalog.js          catalogue parsing (stars/dso/alias/lines), ids and names
  names.js            constellations, Greek letters, extra common names
  search.js           typo-tolerant search: Messier/NGC/IC/Caldwell/aliases/names/Bayer/planets
  describe.js         type words, curated notes and ratings for showpieces, double stars
  tonight.js          "Tonight" ranking for a 16-inch: altitude, brightness, Moon, twilight, horizon
  starid.js           2/3-star identification for the no-names alignment (docs/api.md section 6)
  radar.js            push-to radar geometry and words
  projection.js       sky chart: stereographic alt-az projection, pan/zoom, clipping on the sphere, the ground
  labels.js           sky chart labels by priority without overlaps (constellation names give way)
  horizon.js          the user's recorded horizon; when something next clears it
  calib.js            choosing sky-calibration stars spread over the sky
  cities.js           ~200 towns (55 in Romania and Moldova) for setting the location offline
  format.js           RA/Dec, angles, durations, times, "high in the south-west", typed coordinates
src/ui/             Preact components (htm tagged templates, no JSX):
  store.js            global store with selector subscriptions (state arrives at 10 Hz)
  conn.js             WebSocket, JSON-RPC, reconnects, time.set on connect, nothing queued offline
  data.js             settings/alignment/user data sync, catalogue loading, derived helpers
  router.js           hash routes; overlays (card, radar, pad) are history entries (Back closes)
  app.js shell.js     status bar, alerts, tabs, status sheet
  find.js card.js     Tonight, search, lists and logbook; the object card (Go, Guide me, ...)
  chart.js radar.js   sky chart, push-to radar
  control.js          jog pad (mount.jog every 100 ms while held), speeds, STOP, tracking, park, drives
  align.js            same spot, two unnamed stars, third star, "I know this star", point list
  calib.js wizard.js  sky calibration; setup wizard (location, WiFi, angle sensors + level, safe range, motors)
  dobview.js          the telescope drawn live (lib/dob.js): base and tube follow the sensors; range band and stops
  settings.js more.js settings pages, comfort, horizon, other apps, backup/update, diagnostics, about
  kit.js html.js      building blocks (buttons with inline errors, switches, sheets, SkyDot), icons
  wake.js simpanel.js keep-awake (Wake Lock or a 714-byte looping video), simulator dev panel
vendor/             preact, hooks, htm, astronomy-engine (minified ESM) + licences
dist/               build output (git-ignored)
```

## Develop

```sh
node tests/web/mock-server.mjs --port 8080            # mock telescope, serves web/ unbundled
node tests/web/mock-server.mjs --fresh                # first-run state (setup wizard)
node tests/web/mock-server.mjs --at 2026-12-08T20:00:00Z   # pretend it is night
```

Open http://localhost:8080/ (phone: the dev machine's address). With the simulator
(`rockerstep-sim --web web`) the same page runs against the real firmware. In the simulator,
`?sim=1` shows a small panel and `dobSim` in the console moves the simulated telescope
(`await dobSim.pushToName('Vega')`).

## Build

```sh
tools/build-web.sh        # esbuild from PATH; ESBUILD_LOCAL=/path/esbuild, or DEV_HOST=user@host ESBUILD=/path to build over ssh
```

Writes `web/dist/{index.html, app.<hash>.js, app.<hash>.css}` and prints raw and gzipped sizes
(budget: JS + CSS under 200 KB gzipped). Catalogues are not bundled: the telescope serves them at
`/cat/*.json` and the app loads them after the first paint.

## Test

```sh
node --test tests/web/                         # unit tests (coordinates vs astropy, search, star id, ...)
node tests/web/mock-server.mjs --port 8091 --at 2026-12-08T19:30:00Z &
node tests/web/screens.mjs --url http://localhost:8091/ --at 2026-12-08T19:30:00Z --out /tmp/shots
node tests/web/mock-server.mjs --port 8093 --fresh --at 2026-12-08T19:30:00Z &
node tests/web/e2e.mjs --url http://localhost:8093/ --at 2026-12-08T19:30:00Z
```

`screens.mjs` renders every screen in headless Chromium (412x915 and 1280x800, both themes) and
fails on console errors, on any green or blue pixel where the red theme is on screen, and on text
below 4.5:1 contrast (3:1 when large) where the Dark theme is. `e2e.mjs` clicks through the setup
wizard (background WiFi scan, safe range moved by hand, guarded motor moves with STOP and a reversed
motor stopping at the edge of the range), a two-star alignment, Tonight -> Go -> arrival, the push-to radar, the joystick, Sun
safety (the telescope's clock jumps to a spring noon: tracking stops with the SUN alert, GoTo next to
the Sun is refused with NEAR_SUN), a settings change and backup/restore. `perf.mjs` measures first
paint on a throttled phone profile. The mock follows `time.set` like the firmware.

Against the simulator (the page sends the phone's time with `time.set`, so `--at` moves the
simulated sky too):

```sh
tools/build-web.sh && cmake -S . -B build && ninja -C build rockerstep-sim    # embeds web/dist
build/platform/sim/rockerstep-sim --http 8097 --alpaca 11197 --lx200 4097 --lx200b 9997 --discovery 0 &
node tests/web/e2e.mjs --url http://127.0.0.1:8097/ --at 2026-12-08T19:30:00Z
node tests/web/screens.mjs --url http://127.0.0.1:8097/ --at 2026-12-08T19:30:00Z --out /tmp/shots
```

The mock implements the simulator's `sim.*` methods with the same arguments (`sim.pushTo` moves
gradually; wait for `hand: "idle"`, as `dobSim.pushTo()` does).

## Rules of the house

- The red theme emits red light only. Native controls that draw their own colours (range sliders,
  file pickers, select popups, alert/confirm dialogs) are restyled or not used.
- Show states that need attention, not normal ones (no "connected" dot, no "ready" badges); no
  decorative icons (the bottom bar and the arrows carry meaning); sections are separated by space
  and rules, not boxes.
- No external network requests: the hotspot has no internet. System fonts only.
- Every action shows its error next to itself, in the telescope's own words (`text` of the reply).
- Plain words first; a short explanation wherever a term is unavoidable.
