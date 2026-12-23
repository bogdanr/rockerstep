# Web site: installer and demo

Published at <https://bogdanr.github.io/rockerstep/>.

- `index.html`, `site.css`: the page. `sky.js` draws the sky and the telescope at the top, with the same drawing as the setup wizard (`web/src/lib/dob.js`).
- `install.js`: the Install panel, one screen per step. `board.js`: the USB port. It writes the firmware with [esptool-js](https://github.com/espressif/esptool-js), joins WiFi with [Improv Serial](https://www.improv-wifi.com/serial/), and reads and saves settings as described in [docs/api.md](../docs/api.md#9-usb-port).
- `vendor/`: esptool-js, the QR code maker and the Android USB drivers of ESP Web Tools, bundled by `tools/vendor-site.sh`. `fonts/`: Jost and Hanken Grotesk (OFL).
- `demo/`: the unchanged web interface with `telescope.js` in place of the network. The telescope is the firmware core and the simulator compiled to WebAssembly (`platform/web`).

## Build

```sh
tools/build-web.sh                                # web interface -> web/dist
(cd platform/esp32 && idf.py build)               # board image
platform/web/build.sh build/demo                  # demo; needs em++ (Emscripten) on PATH
tools/build-site.sh build/site                    # everything together
python3 -m http.server -d build/site 8000         # try it: http://localhost:8000 may use USB too
node tests/web/site.mjs --site build/site         # clicks through the installer with a pretend board
tools/publish-site.sh build/site                  # replaces the gh-pages branch
```

The firmware is served as separate parts, not as one image, so an update leaves the settings in flash alone. Before it erases a board, the installer looks in the flash for a Rockerstep and asks.
