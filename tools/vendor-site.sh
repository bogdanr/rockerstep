#!/usr/bin/env bash
# Rebuilds site/vendor/*.js from pinned npm packages (checked by sha512). Needs esbuild on PATH, or
# ESBUILD. Only to update a version: the results are in the repository.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
get() { # name version sha512
  curl -fsS -o "$tmp/p.tgz" "https://registry.npmjs.org/$1/-/$1-$2.tgz"
  [[ "$(openssl dgst -sha512 -binary "$tmp/p.tgz" | base64 -w0)" == "$3" ]] || { echo "$1: wrong checksum" >&2; exit 1; }
  mkdir -p "$tmp/node_modules/$1"
  tar -C "$tmp/node_modules/$1" --strip-components=1 -xzf "$tmp/p.tgz"
}
get esptool-js 0.7.1 'vw1isT5ROHgpRmMG3y6B81dceeZ7O1WhF1x05qFbAlH8N0N/pOQqODzJLA+36lCbOXCw06iA4CWctyrQQ7VeSA=='
get pako 2.1.0 'w+eufiZ1WuJYgPXbV/PO3NCMEc3xqylkKHzp8bxp1uW4qaSNQUkwmLLEc3kKsfz8lpV1F8Ht3U1Cm+9Srog2ug=='
get atob-lite 2.0.0 'LEeSAWeh2Gfa2FtlQE1shxQ8zi5F9GHarrGKz08TMdODD5T4eH6BMsvtnhbWZ+XQn+Gb6om/917ucvRu7l7ukw=='
get uqr 0.1.3 '0rjE8iEJe4YmT9TOhwsZtqCMRLc5DXZUI2UEYUUg63ikBkqqE5EYWaI0etFe/5KUcmcYwLih2RND1kq+hrUJXA=='
get esp-web-tools 10.5.2 'i5qsHv1bnrb/9gmKEN7qIaDTMOMy6OctrgFVXStrU2s79erY2Z7IKydveNk0eDhQTarfwyR4eXspOUIF6kYawg=='
cd "$tmp"
echo "export { ESPLoader, Transport } from 'esptool-js'; export { encode as qrEncode } from 'uqr';" > flash.js
echo "export { requestUsbSerialPort } from './node_modules/esp-web-tools/dist/util/usb-serial/index.js';" > usb.js
"${ESBUILD:-esbuild}" flash.js usb.js --bundle --minify --format=esm --target=chrome100 --legal-comments=none --outdir="$ROOT/site/vendor"
