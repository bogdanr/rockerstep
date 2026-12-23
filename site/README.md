# Web site: installer and demo

Published at <https://bogdanr.github.io/rockerstep/>.

- `index.html`, `site.css`: the page. Installing and WiFi use [ESP Web Tools](https://esphome.github.io/esp-web-tools/) and [Improv Serial](https://www.improv-wifi.com/serial/).
- `settings.js`: the optional settings, over the same cable. The protocol is in [docs/api.md](../docs/api.md#9-usb-port).
- `demo/`: the unchanged web interface with `telescope.js` in place of the network. The telescope is the firmware core and the simulator compiled to WebAssembly (`platform/web`).

## Build

```sh
tools/build-web.sh                                # web interface -> web/dist
(cd platform/esp32 && idf.py build)               # board image
platform/web/build.sh build/demo                  # demo; needs em++ (Emscripten) on PATH
tools/build-site.sh build/site                    # everything together
python3 -m http.server -d build/site 8000         # try it: http://localhost:8000 may use USB too
tools/publish-site.sh build/site                  # replaces the gh-pages branch
```

The firmware is served as separate parts, not as one image, so an update leaves the settings in flash alone. The manifest's name must stay `Rockerstep`, the name the firmware gives over Improv: that is how the page tells an update from a first install.
