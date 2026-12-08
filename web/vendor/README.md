# Vendored libraries

Taken unmodified from the npm registry tarballs (except where noted). No `npm install` is needed.

| File | Package | Licence | Tarball sha256 |
|---|---|---|---|
| `preact.mjs` | preact 11.3.0, `dist/preact.mjs` | MIT (`LICENSE-preact.txt`) | `71d9220b2cab59f8c3a67dda7eca0329206a16b417cd50a1a06974a32bd09a71` |
| `hooks.mjs` | preact 11.3.0, `hooks/dist/hooks.mjs` (imports the bare name `preact`) | MIT | same |
| `htm.mjs` | htm 3.1.1, `dist/htm.mjs` | Apache-2.0 (`LICENSE-htm.txt`) | `2425b9bee11409177bcabc7f32e319926fc6690c1701c0b257c88bdff2d5ba90` |
| `astronomy.mjs` | astronomy-engine 2.1.19, `esm/astronomy.js` **minified** with esbuild 0.28.2 (`--minify --format=esm --target=es2020 --legal-comments=inline`); the licence header is kept | MIT (`LICENSE-astronomy-engine.txt`) | `605e9e9ebd0a364f1c5b556f10c1f163e4b8aa63b97ada1ab72e960d73189cdd` |

Bare imports (`preact`, `preact/hooks`, `htm`) are resolved by the import map in `web/index.html`
during development and by esbuild aliases in `tools/build-web.sh`.

To update: download `https://registry.npmjs.org/<pkg>/-/<pkg>-<version>.tgz`, check it, extract only
the files above, and update this table.
