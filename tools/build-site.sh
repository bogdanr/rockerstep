#!/usr/bin/env bash
# Puts the public web site together: installer page, firmware images, demo.
#
#   tools/build-site.sh OUT_DIR
#
# Needs, already built:
#   the web interface    tools/build-web.sh        -> web/dist
#   the board image      idf.py build              -> FIRMWARE_BUILD (default platform/esp32/build)
#   the demo             platform/web/build.sh DIR -> DEMO_BUILD     (default build/demo)
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:?usage: tools/build-site.sh OUT_DIR}
FW=${FIRMWARE_BUILD:-$ROOT/platform/esp32/build}
DEMO=${DEMO_BUILD:-$ROOT/build/demo}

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
mkdir -p "$OUT/firmware"
touch "$OUT/.nojekyll"
cp -r "$ROOT"/site/* "$OUT/"
rm -f "$OUT"/*~ # editor backups
rm "$OUT/README.md"
cp "$ROOT/docs/img/logo.svg" "$ROOT/docs/img/tonight.webp" "$OUT/"

# Separate parts, not one image: an update then leaves the settings (nvs, store) alone.
cp "$FW/bootloader/bootloader.bin" "$FW/partition_table/partition-table.bin" "$FW/ota_data_initial.bin" "$FW/rockerstep.bin" "$OUT/firmware/"
cat > "$OUT/firmware/manifest.json" <<JSON
{
  "name": "Rockerstep",
  "version": "$VERSION",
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

# The drawing of the telescope is the one of the setup wizard. The sky: bright stars and constellation lines.
mkdir -p "$OUT/lib"
cp "$ROOT/web/src/lib/dob.js" "$OUT/lib/"
python3 -I - "$ROOT/data/catalog" "$OUT/sky.json" <<'PY'
import json, sys
src, dst = sys.argv[1:3]
# Which star the telescope picks first, when several are well placed.
order = ['Capella', 'Vega', 'Arcturus', 'Altair', 'Aldebaran', 'Pollux', 'Regulus', 'Spica', 'Procyon', 'Betelgeuse', 'Sirius', 'Antares', 'Rigel',
         'Deneb', 'Castor', 'Fomalhaut', 'Denebola', 'Alphecca', 'Rasalhague', 'Alpheratz', 'Hamal', 'Markab', 'Enif', 'Alphard', 'Mirach', 'Diphda']
rows = json.load(open(f'{src}/stars.json', encoding='utf-8'))['rows']
stars, found = [], set()
for r in rows:
    if r[4] > 4.7 or r[1] < -48:
        continue
    s = [round(r[0], 2), round(r[1], 2), r[4], r[5] if r[5] is not None else 0.6]
    if r[6] in order:
        s += [r[6], order.index(r[6])]
        found.add(r[6])
    stars.append(s)
missing = set(order) - found
if missing:
    sys.exit(f'stars not in the catalogue: {missing}')
lines = [[[round(a, 1), round(d, 1)] for a, d in pts] for c in json.load(open(f'{src}/lines.json', encoding='utf-8'))['lines'] for pts in c['pts'] if max(p[1] for p in pts) > -45]
json.dump({'stars': stars, 'lines': lines}, open(dst, 'w', encoding='utf-8'), separators=(',', ':'), ensure_ascii=False)
PY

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
put('<div id="app">', '<div class="demo-bar"><span>Demo with a simulated telescope</span><button id="push" type="button" hidden>Push the tube there</button><a href="../#install" target="_top">Install</a></div><div id="app">')
open(sys.argv[2], 'w', encoding='utf-8').write(html)
PY
echo "Rockerstep $VERSION: $OUT ($(du -sh "$OUT" | cut -f1))"
