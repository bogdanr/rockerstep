// Prepares a running simulator (or the QEMU firmware) for ASCOM ConformU: phone time, encoder zero like
// the setup wizard, and a two-star alignment done by "pushing" the scope onto two bright stars.
//
//   node tests/e2e/prepare-sim.mjs [host] [httpPort]      (default 127.0.0.1 8080)
//
// Then, for example on the dev box:
//   conformu conformance http://<host>:11111/api/v1/telescope/0 -p <logdir> -r <results.json>
import zlib from 'node:zlib';

import * as L from './lib.mjs';

const host = process.argv[2] || '127.0.0.1';
const port = Number(process.argv[3] || 8080);

const rpc = await L.Rpc.open(host, port);
await rpc.ok('time.set', { utcMs: Date.now(), tzMin: -new Date().getTimezoneOffset() });
await rpc.ok('mount.stop');
await rpc.ok('mount.unpark');
await rpc.ok('mount.drives', { on: true });
await rpc.ok('align.clear');
const s0 = await rpc.ok('sim.state');
await rpc.ok('wizard.setZero', { axis: 0, angle: s0.axes[0].angle });
await rpc.ok('wizard.setZero', { axis: 1, angle: s0.axes[1].angle });
const site = (await rpc.ok('settings.get')).site;
const catalog = JSON.parse(zlib.gunzipSync((await L.httpGet(host, port, '/cat/stars.json')).body).toString());
const up = L.brightStars(catalog, site, Date.now()).filter((s) => s.alt > 25 && s.alt < 70);
const s1 = up[0];
const s2 = up.find((s) => { const d = L.separation(s.ra, s.dec, s1.ra, s1.dec); return d > 40 && d < 140; });
const s3 = up.find((s) => s !== s1 && s !== s2 && L.separation(s.ra, s.dec, s1.ra, s1.dec) > 30 &&
  L.separation(s.ra, s.dec, s2.ra, s2.dec) > 30);
for (const star of [s1, s2, s3].filter(Boolean)) {
  process.stdout.write(`pushing onto ${star.name}... `);
  await rpc.ok('sim.pushTo', { ra: star.ra, dec: star.dec });
  await L.waitFor('the hand', async () => (await rpc.ok('sim.state')).hand === 'idle', L.t(120000), 200);
  await L.delay(L.t(3000));
  const st = await rpc.ok('align.add', { ra: star.ra, dec: star.dec, name: star.name });
  console.log(`aligned, ${st.points} point(s), rms ${st.rms.toFixed(2)}'`);
}
rpc.close();
console.log('ready for ConformU');
process.exit(0);
