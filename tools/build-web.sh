#!/usr/bin/env bash
# Build the phone interface: bundle + minify web/ with esbuild on the dev box into web/dist/
# (app.<hash>.js, app.<hash>.css, index.html referencing them). Prints raw and gzipped sizes.
#
#   tools/build-web.sh                                   # esbuild from PATH (0.28 or newer)
#   ESBUILD_LOCAL=/path/to/esbuild tools/build-web.sh    # a specific local esbuild
#   DEV_HOST=user@host ESBUILD=/path/to/esbuild tools/build-web.sh   # run esbuild on another machine over ssh
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
DEV=${DEV_HOST:-}
if [[ -z "$DEV" && -z "${ESBUILD_LOCAL:-}" ]]; then
  ESBUILD_LOCAL=$(command -v esbuild || true)
  if [[ -z "$ESBUILD_LOCAL" ]]; then
    echo "esbuild not found: put it on PATH, or set ESBUILD_LOCAL, or DEV_HOST (+ ESBUILD) to build over ssh" >&2
    exit 1
  fi
fi
REMOTE=${REMOTE_DIR:-/tmp/dobctl-web-build}
ESBUILD=${ESBUILD:-esbuild}
SSH=(/usr/bin/ssh -o BatchMode=yes -o ConnectTimeout=10)
BUDGET_GZ=${BUDGET_GZ:-204800}   # JS + CSS, gzipped

BANNER='/*! Telescope (dobctl) web interface, GPL-3.0-or-later. Bundles Preact (MIT), htm (Apache-2.0) and Astronomy Engine (MIT); licence texts in web/vendor. */'
JS_ARGS="web/src/main.js --bundle --minify --format=iife --target=es2020,chrome100 --charset=utf8 \
 --alias:preact=./web/vendor/preact.mjs --alias:preact/hooks=./web/vendor/hooks.mjs --alias:htm=./web/vendor/htm.mjs \
 --legal-comments=eof --entry-names=app.[hash] --outdir=dist --log-level=warning"
CSS_ARGS="web/src/app.css --minify --target=chrome100 --entry-names=app.[hash] --outdir=dist --log-level=warning"

cd "$ROOT"
rm -rf web/dist
mkdir -p web/dist

if [[ -n "${ESBUILD_LOCAL:-}" ]]; then
  tmp=$(mktemp -d)
  trap 'rm -rf "$tmp"' EXIT
  tar --exclude=web/dist -cf - web | tar -C "$tmp" -xf -
  (cd "$tmp" && "$ESBUILD_LOCAL" $JS_ARGS --banner:js="$BANNER" && "$ESBUILD_LOCAL" $CSS_ARGS)
  cp "$tmp"/dist/* web/dist/
else
  tar --exclude=web/dist --exclude=web/node_modules -czf - web | "${SSH[@]}" "$DEV" "rm -rf '$REMOTE' && mkdir -p '$REMOTE' && tar -C '$REMOTE' -xzf -"
  "${SSH[@]}" "$DEV" "cd '$REMOTE' && '$ESBUILD' $JS_ARGS --banner:js='$BANNER' && '$ESBUILD' $CSS_ARGS && tar -C dist -czf - ." | tar -m -C web/dist -xzf -
fi

# Content-hashed names from SHA-256 (hex, always with a digit: tools/gen_assets.py marks a file
# immutable when its hash part contains one; esbuild's base32 hashes sometimes do not).
rename_hashed() {
  local f=$1 ext=$2 h
  h=$(sha256sum "web/dist/$f" | cut -c1-12)
  [[ "$h" =~ [0-9] ]] || h="${h}0"
  mv "web/dist/$f" "web/dist/app.$h.$ext"
  echo "app.$h.$ext"
}
JS=$(rename_hashed "$(cd web/dist && ls app.*.js)" js)
CSS=$(rename_hashed "$(cd web/dist && ls app.*.css)" css)

# index.html: the source page with the development block replaced by the hashed files.
python3 -I - "$ROOT/web/index.html" "$ROOT/web/dist/index.html" "$JS" "$CSS" <<'PY'
import re, sys
src, dst, js, css = sys.argv[1:5]
html = open(src, encoding='utf-8').read()
block = f'<link rel="stylesheet" href="{css}">\n<script defer src="{js}"></script>'
out, n = re.subn(r'<!--APP-->.*?<!--/APP-->', block, html, flags=re.S)
if n != 1:
    sys.exit('index.html: <!--APP--> block not found')
open(dst, 'w', encoding='utf-8').write(out)
PY

total_gz=0
printf '%-28s %10s %10s\n' file bytes gzip
for f in index.html "$CSS" "$JS"; do
  raw=$(wc -c < "web/dist/$f")
  gz=$(gzip -9 -c "web/dist/$f" | wc -c)
  printf '%-28s %10d %10d\n' "$f" "$raw" "$gz"
  [[ "$f" == index.html ]] || total_gz=$((total_gz + gz))
done
printf '%-28s %10s %10d (budget %d)\n' 'JS + CSS' '' "$total_gz" "$BUDGET_GZ"
if (( total_gz > BUDGET_GZ )); then
  echo "over budget" >&2
  exit 1
fi
