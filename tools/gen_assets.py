#!/usr/bin/env python3
"""Embeds the web interface and the sky catalogues into the firmware (and the simulator).

    gen_assets.py --web web/dist --catalog data/catalog --out BUILD_DIR/assets

Writes into the output directory:
  assets_data.S      the files, gzip-compressed (gzip -9, mtime 0), included with .incbin into .rodata
                     (GNU assembler; works for x86-64 and xtensa)
  assets_table.cpp   dob::net::assets() and dob::net::findAsset() (see core/net/assets.h)
  blobs/N.bin        the compressed files referenced by assets_data.S

The web directory may be missing (web interface not built yet): a placeholder index.html saying so
is embedded instead. Catalogues are served as /cat/<name>.json. Files whose name carries a content
hash (app.3f2a1c.js, chunk-5XJQ3K2L.js) are marked immutable (cached for a year by the browser).
Source maps (*.map) and hidden files are skipped. The output only changes when the inputs change
(sorted order, fixed gzip header), so rebuilds are reproducible.
"""
import argparse
import gzip
import hashlib
import os
import re
import sys

MIME = {
    "html": "text/html; charset=utf-8",
    "htm": "text/html; charset=utf-8",
    "js": "text/javascript; charset=utf-8",
    "mjs": "text/javascript; charset=utf-8",
    "css": "text/css; charset=utf-8",
    "json": "application/json",
    "webmanifest": "application/manifest+json",
    "svg": "image/svg+xml",
    "png": "image/png",
    "jpg": "image/jpeg",
    "jpeg": "image/jpeg",
    "gif": "image/gif",
    "webp": "image/webp",
    "ico": "image/x-icon",
    "woff2": "font/woff2",
    "woff": "font/woff",
    "txt": "text/plain; charset=utf-8",
    "csv": "text/csv; charset=utf-8",
    "wasm": "application/wasm",
}

CATALOGS = ["stars.json", "dso.json", "lines.json", "dso_alias.json"]

PLACEHOLDER = b"""<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width">
<title>Rockerstep</title></head>
<body style="font-family:sans-serif;max-width:32em;margin:2em auto;padding:0 1em">
<h1>Telescope</h1>
<p>The web interface was not built into this firmware (web/dist was missing when it was compiled).</p>
<p>The telescope still works with SkySafari, Stellarium and other LX200 apps (port 4030),
ASCOM Alpaca (port 11111) and SkySafari push-to (Basic Encoder, port 4030).</p>
<p>Developers: build the web interface, then rebuild the firmware.</p>
</body></html>
"""

# A content hash in a file name: the last "-" or "." separated part before the extension,
# 6 to 32 letters/digits with at least one digit (so "index-module.js" is not taken for hashed).
HASHED = re.compile(r"[.-]([0-9A-Za-z]{6,32})\.[0-9A-Za-z]+$")


def is_hashed(name):
    m = HASHED.search(name)
    return bool(m) and any(ch.isdigit() for ch in m.group(1))


def mime_for(name):
    ext = name.rsplit(".", 1)[-1].lower() if "." in name else ""
    return MIME.get(ext, "application/octet-stream")


def c_string(s):
    out = []
    for ch in s:
        if ch in '\\"':
            out.append("\\" + ch)
        elif 32 <= ord(ch) < 127:
            out.append(ch)
        else:
            for b in ch.encode("utf-8"):
                out.append("\\%03o" % b)
    return '"' + "".join(out) + '"'


def collect(web_dir, catalog_dir):
    files = []  # (url path, bytes)
    if web_dir and os.path.isdir(web_dir):
        for root, dirs, names in os.walk(web_dir):
            dirs[:] = sorted(d for d in dirs if not d.startswith("."))
            for n in sorted(names):
                if n.startswith(".") or n.endswith(".map"):
                    continue
                full = os.path.join(root, n)
                rel = os.path.relpath(full, web_dir).replace(os.sep, "/")
                with open(full, "rb") as f:
                    files.append(("/" + rel, f.read()))
    if not any(p == "/index.html" for p, _ in files):
        if files:
            print("gen_assets: warning: %s has no index.html; embedding a placeholder" % web_dir, file=sys.stderr)
        files.append(("/index.html", PLACEHOLDER))
    if catalog_dir and os.path.isdir(catalog_dir):
        for n in CATALOGS:
            full = os.path.join(catalog_dir, n)
            if os.path.isfile(full):
                with open(full, "rb") as f:
                    files.append(("/cat/" + n, f.read()))
            else:
                print("gen_assets: warning: catalogue %s is missing" % full, file=sys.stderr)
    else:
        print("gen_assets: warning: catalogue directory %s is missing" % catalog_dir, file=sys.stderr)
    paths = [p for p, _ in files]
    if len(paths) != len(set(paths)):
        sys.exit("gen_assets: duplicate paths: %s" % paths)
    return sorted(files)


def write_if_changed(path, data):
    if isinstance(data, str):
        data = data.encode("utf-8")
    try:
        with open(path, "rb") as f:
            if f.read() == data:
                return
    except OSError:
        pass
    tmp = path + ".tmp"
    with open(tmp, "wb") as f:
        f.write(data)
    os.replace(tmp, path)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--web", default="", help="built web interface (web/dist); may be missing")
    ap.add_argument("--catalog", default="", help="catalogue directory (data/catalog)")
    ap.add_argument("--out", required=True, help="output directory")
    args = ap.parse_args()

    out = os.path.abspath(args.out)
    blobs = os.path.join(out, "blobs")
    os.makedirs(blobs, exist_ok=True)

    entries = []
    total_raw = total_stored = 0
    for i, (path, data) in enumerate(collect(args.web, args.catalog)):
        gz = gzip.compress(data, compresslevel=9, mtime=0)
        use_gzip = len(gz) < len(data)
        stored = gz if use_gzip else data
        blob = os.path.join(blobs, "%d.bin" % i)
        write_if_changed(blob, stored)
        etag = '"%s"' % hashlib.sha256(data).hexdigest()[:12]
        name = path.rsplit("/", 1)[-1]
        entries.append({
            "path": path, "mime": mime_for(name), "sym": "dob_asset_%d" % i, "blob": blob,
            "size": len(stored), "gzip": use_gzip, "etag": etag, "immutable": is_hashed(name),
        })
        total_raw += len(data)
        total_stored += len(stored)

    s = ["/* Generated by tools/gen_assets.py. Do not edit. */",
         "\t.section .rodata.dob_assets,\"a\""]
    for e in entries:
        blob = e["blob"].replace("\\", "/").replace('"', '\\"')
        s += ["\t.balign 4",
              "\t.global %s" % e["sym"],
              "\t.type %s, @object" % e["sym"],
              "\t.size %s, %d" % (e["sym"], e["size"]),
              "%s:" % e["sym"],
              '\t.incbin "%s"' % blob]
    s += ["#if defined(__linux__) && defined(__ELF__)",
          "\t.section .note.GNU-stack,\"\",@progbits",
          "#endif", ""]
    write_if_changed(os.path.join(out, "assets_data.S"), "\n".join(s))

    c = ["// Generated by tools/gen_assets.py. Do not edit.",
         "#include <algorithm>",
         "#include <cstring>",
         "",
         "#include \"net/assets.h\"",
         "",
         "extern \"C\" {"]
    c += ["extern const uint8_t %s[];" % e["sym"] for e in entries]
    c += ["}",
          "",
          "namespace dob::net {",
          "",
          "namespace {",
          "// Sorted by path (byte order) for the binary search in findAsset().",
          "const Asset kAssets[] = {"]
    for e in sorted(entries, key=lambda e: e["path"].encode("utf-8")):
        c.append("    {%s, %s, %s, %du, %s, %s, %s}," % (
            c_string(e["path"]), c_string(e["mime"]), e["sym"], e["size"],
            "true" if e["gzip"] else "false", c_string(e["etag"]), "true" if e["immutable"] else "false"))
    c += ["};",
          "constexpr size_t kCount = sizeof(kAssets) / sizeof(kAssets[0]);",
          "}  // namespace",
          "",
          "const Asset* assets(size_t& count) {",
          "  count = kCount;",
          "  return kAssets;",
          "}",
          "",
          "const Asset* findAsset(std::string_view path) {",
          "  const Asset* end = kAssets + kCount;",
          "  auto less = [](const Asset& a, std::string_view p) { return std::string_view(a.path) < p; };",
          "  const Asset* it = std::lower_bound(kAssets, end, path, less);",
          "  return (it != end && std::string_view(it->path) == path) ? it : nullptr;",
          "}",
          "",
          "}  // namespace dob::net",
          ""]
    write_if_changed(os.path.join(out, "assets_table.cpp"), "\n".join(c))
    print("gen_assets: %d files, %d bytes -> %d bytes embedded" % (len(entries), total_raw, total_stored))


if __name__ == "__main__":
    main()
