#!/usr/bin/env bash
# Puts the public web site together: installer page, firmware images, demo.
#
#   tools/build-site.sh OUT_DIR
#
# Needs, already built:
#   the web interface    tools/build-web.sh        -> web/dist
#   the board image      idf.py build              -> FIRMWARE_BUILD (default platform/esp32/build)
#   the demo             platform/web/build.sh DIR -> DEMO_BUILD     (default build/demo)
# ESP Web Tools comes from the npm registry, pinned by version and checksum.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:?usage: tools/build-site.sh OUT_DIR}
FW=${FIRMWARE_BUILD:-$ROOT/platform/esp32/build}
DEMO=${DEMO_BUILD:-$ROOT/build/demo}
EWT=10.5.2
EWT_SHA512=i5qsHv1bnrb/9gmKEN7qIaDTMOMy6OctrgFVXStrU2s79erY2Z7IKydveNk0eDhQTarfwyR4eXspOUIF6kYawg==

VERSION=$(sed -n 's/.*kFirmwareVersion.*"\(.*\)".*/\1/p' "$ROOT/core/app/app.h")
if ! grep -aqF "$VERSION" "$FW/rockerstep.bin"; then
  echo "$FW/rockerstep.bin is not version $VERSION: rebuild it" >&2
  exit 1
fi
if [[ -e "$OUT" && ! -e "$OUT/.nojekyll" ]]; then
  echo "$OUT exists and is not a built site" >&2
  exit 1
fi
rm -rf "$OUT"
mkdir -p "$OUT/firmware" "$OUT/vendor/esp-web-tools"
touch "$OUT/.nojekyll"
cp -r "$ROOT"/site/* "$OUT/"
rm "$OUT/README.md"
cp "$ROOT/docs/img/logo.svg" "$ROOT/docs/img/push-to.webp" "$OUT/"

# Separate parts, not one image: an update then leaves the settings (nvs, store) alone.
cp "$FW/bootloader/bootloader.bin" "$FW/partition_table/partition-table.bin" "$FW/ota_data_initial.bin" "$FW/rockerstep.bin" "$OUT/firmware/"
cat > "$OUT/firmware/manifest.json" <<JSON
{
  "name": "Rockerstep",
  "version": "$VERSION",
  "new_install_prompt_erase": true,
  "new_install_improv_wait_time": 15,
  "builds": [
    {
      "chipFamily": "ESP32",
      "parts": [
        { "path": "bootloader.bin?v=$VERSION", "offset": 4096 },
        { "path": "partition-table.bin?v=$VERSION", "offset": 32768 },
        { "path": "ota_data_initial.bin?v=$VERSION", "offset": 61440 },
        { "path": "rockerstep.bin?v=$VERSION", "offset": 131072 }
      ]
    }
  ]
}
JSON

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
curl -fsS -o "$tmp/ewt.tgz" "https://registry.npmjs.org/esp-web-tools/-/esp-web-tools-$EWT.tgz"
[[ "$(openssl dgst -sha512 -binary "$tmp/ewt.tgz" | base64 -w0)" == "$EWT_SHA512" ]] || { echo "ESP Web Tools: wrong checksum" >&2; exit 1; }
mkdir "$tmp/x"
tar -C "$tmp/x" -xzf "$tmp/ewt.tgz"
cp "$tmp"/x/package/dist/web/*.js "$tmp/x/package/LICENSE" "$OUT/vendor/esp-web-tools/"
# A fixed name for the WebUSB drivers (Chrome on Android), used by settings.js.
usb=$(cd "$OUT/vendor/esp-web-tools" && grep -l 'requestUsbSerialPort:' index-*.js)
echo "import { i } from './$usb'; export const requestUsbSerialPort = i.requestUsbSerialPort;" > "$OUT/vendor/esp-web-tools/usb-serial.js"

# The demo: the interface as built for the board, with the firmware in place of the network.
cp "$ROOT"/web/dist/app.* "$DEMO/firmware.js" "$DEMO/firmware.wasm" "$OUT/demo/"
mkdir -p "$OUT/demo/cat"
cp "$ROOT"/data/catalog/*.json "$OUT/demo/cat/"
python3 -I - "$ROOT/web/dist/index.html" "$OUT/demo/index.html" <<'PY'
import sys
html = open(sys.argv[1], encoding='utf-8').read()
def put(old, new):
    global html
    if html.count(old) != 1:
        sys.exit(f'web/dist/index.html: expected one {old!r}')
    html = html.replace(old, new)
put('<title>Rockerstep</title>', '<title>Rockerstep demo</title>')
put('<script defer src="app.', '<link rel="stylesheet" href="demo.css">\n<script defer src="firmware.js"></script>\n<script defer src="telescope.js"></script>\n<script defer src="app.')
put('<div id="app">', '<div class="demo-bar"><span>Demo with a simulated telescope</span><button id="push" type="button" hidden>Push the tube there</button><a href="../">Install</a></div><div id="app">')
open(sys.argv[2], 'w', encoding='utf-8').write(html)
PY
echo "Rockerstep $VERSION: $OUT ($(du -sh "$OUT" | cut -f1))"
