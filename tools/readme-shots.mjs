#!/usr/bin/env node
// Regenerate the README images from a running simulator with a fresh store: a staged evening (setup
// measured, two stars aligned, tracking M31, then guided by hand to M33).
//   build/platform/sim/rockerstep-sim --http 8097 --alpaca 11197 --lx200 4097 --lx200b 9997 --discovery 0 \
//     --bind-local --store /tmp/readme-store.json &
//   node tools/readme-shots.mjs --url http://localhost:8097/ --out /tmp/readme-shots [--img docs/img]
// Writes PNG files (and the frames of the push-to animation) into --out. With --img it also writes
// the WebP files the README uses; that needs cwebp, img2webp and ImageMagick's magick on PATH.
import { execFileSync } from 'node:child_process';
import { mkdirSync, readdirSync } from 'node:fs';
import { join } from 'node:path';
import { launch, sleep } from '../tests/web/cdp.mjs';

const args = process.argv.slice(2);
const opt = (n, d) => (args.includes(`--${n}`) ? args[args.indexOf(`--${n}`) + 1] : d);
const BASE = opt('url', 'http://localhost:8097/');
const OUT = opt('out', '/tmp/readme-shots');
const IMG = opt('img', null);
const AT = opt('at', '2026-12-08T19:30:00Z'); // an early winter evening: M31 high, Saturn still up
mkdirSync(join(OUT, 'frames'), { recursive: true });

const PHONE = { width: 400, height: 860, dpr: 2, mobile: true };
// J2000 positions (degrees).
const CAPELLA = { ra: 79.1723, dec: 45.998, name: 'Capella' };
const DENEB = { ra: 310.358, dec: 45.2803, name: 'Deneb' };
const M31 = { ra: 10.6847, dec: 41.2687, name: 'M31 Andromeda Galaxy' };
const M33 = { ra: 23.4621, dec: 30.6599, name: 'M33 Triangulum Galaxy' };

const browser = await launch({ port: Number(opt('port', 9337)) });
async function open(theme) {
  const p = await browser.newPage({ ...PHONE, clockMs: Date.parse(AT) });
  await p.goto(BASE);
  await p.eval(`localStorage.setItem('dob.prefs', JSON.stringify({theme: '${theme}', dim: 1})); sessionStorage.setItem('dob.setupLater','1')`);
  return p;
}
async function show(p, hash, wait = 1200) {
  await p.goto(`${BASE}${hash}`);
  await p.waitFor(`document.querySelector('.status') && window.dobSim && dobSim.store.conn.status === 'open'`, 10000);
  await sleep(wait);
}
const shot = (p, name) => p.screenshot(join(OUT, `${name}.png`));
const rpc = (p, m, a = {}) => p.eval(`dobSim.call(${JSON.stringify(m)}, ${JSON.stringify(a)})`);

try {
  // ---- setup wizard (always in the Dark theme)
  let p = await open('dark');
  await show(p, '#/setup/welcome');
  await rpc(p, 'settings.set', { site: { lat: 45.798, lon: 24.152, elev: 430, name: 'Sibiu', tz: 120 } });
  // Level the tube (the simulator knows the true altitude), then set the altitude zero there.
  for (let k = 0; k < 4; k++) {
    const alt = await p.eval(`dobSim.state().then((s) => s.optical.alt)`);
    if (Math.abs(alt) < 0.05) break;
    const ms = Math.min(20000, Math.max(300, Math.round((Math.abs(alt) / 4) * 1000)));
    await p.eval(`dobSim.push(0, ${-alt / (ms / 1000)}, ${ms})`);
  }
  await rpc(p, 'wizard.setZero', { axis: 1, angle: 0 });
  // Safe range: the hand moves the tube to both ends; captured half-way and after "Use this range".
  await show(p, '#/setup/range');
  await p.click('button.btn', 'Start');
  const handAlt = (t) => p.eval(`(async () => { const a = (await dobSim.call('wizard.encoders'))[1].angle; const d = ${t} - a;
    if (Math.abs(d) > 0.2) await dobSim.push(0, Math.sign(d) * 25, Math.round(Math.abs(d) / 25 * 1000)); })()`);
  await handAlt(-3);
  await p.eval(`dobSim.push(4, 0, 3000)`);
  await handAlt(97);
  await handAlt(52);
  await sleep(600);
  await shot(p, 'range-measuring');
  await p.click('button.btn', 'Use this range');
  await p.waitFor(`document.querySelector('.dob .safe')`, 6000);
  await sleep(600);
  await shot(p, 'range');
  // Motors: one guarded move up.
  await show(p, '#/setup/motors');
  await p.click('button.btn', 'Ready to move');
  await p.waitFor(`document.querySelector('.pad.tap .a-up:not([disabled])')`, 5000);
  await p.eval(`document.querySelector('.pad.tap .a-up').click()`);
  await p.waitFor(`document.body.innerText.includes('Moving…')`, 3000);
  await p.waitFor(`!document.body.innerText.includes('Moving…')`, 20000);
  await p.eval(`document.querySelector('.pad.tap .a-right').click()`);
  await p.waitFor(`document.body.innerText.includes('Moving…')`, 3000);
  await p.waitFor(`!document.body.innerText.includes('Moving…')`, 20000);
  await p.eval(`document.querySelector('.pad.tap').scrollIntoView({ block: 'center' })`);
  await sleep(500);
  await shot(p, 'motors');
  await rpc(p, 'settings.set', { setupDone: true });
  await p.close();

  // ---- an evening under the sky (Night theme)
  p = await open('night');
  await show(p, '#/find');
  await rpc(p, 'mount.stop');
  await rpc(p, 'mount.drives', { on: false });
  await rpc(p, 'align.clear');
  for (const s of [CAPELLA, DENEB]) {
    await p.eval(`dobSim.pushTo(${s.ra}, ${s.dec})`);
    await sleep(800);
    await rpc(p, 'align.add', s);
  }
  await show(p, '#/align');
  await shot(p, 'align');
  await rpc(p, 'mount.drives', { on: true });
  await rpc(p, 'mount.goto', M31);
  await p.waitFor(`dobSim.store.st.mount.state === 'tracking'`, 120000);
  await show(p, '#/find', 2500);
  await shot(p, 'tonight');
  await show(p, '#/find?o=dso:NGC 224', 1500);
  await shot(p, 'card');
  await show(p, '#/chart?c=dso:NGC 224', 2500);
  await shot(p, 'chart');
  await show(p, '#/find?pad=1', 800);
  await shot(p, 'pad');

  // ---- push-to: the drives are free, the radar guides the hand to M33 (15° away)
  await rpc(p, 'mount.drives', { on: false });
  await rpc(p, 'mount.target', { ra: M33.ra, dec: M33.dec, name: M33.name, radar: true });
  await show(p, '#/find?radar=1', 1500);
  let n = 0;
  const frame = () => p.screenshot(join(OUT, 'frames', `f${String(n++).padStart(3, '0')}.png`));
  for (let k = 0; k < 6; k++) await frame();
  await rpc(p, 'sim.pushTo', { ra: M33.ra, dec: M33.dec });
  let idle = 0;
  while (idle < 12 && n < 400) {
    await frame();
    idle = (await rpc(p, 'sim.state')).hand === 'idle' ? idle + 1 : 0;
  }
  console.log(`${n} animation frames`);
  await p.close();
} finally {
  await browser.close();
}

if (IMG) {
  mkdirSync(IMG, { recursive: true });
  for (const name of ['tonight', 'card', 'chart', 'pad', 'align', 'range', 'motors']) {
    execFileSync('cwebp', ['-quiet', '-q', '90', join(OUT, `${name}.png`), '-o', join(IMG, `${name}.webp`)]);
  }
  // The animation: every frame at half size, 110 ms apart, with a pause on the last one.
  const frames = readdirSync(join(OUT, 'frames')).filter((f) => f.endsWith('.png')).sort();
  const small = join(OUT, 'frames-small');
  mkdirSync(small, { recursive: true });
  const list = [];
  for (const f of frames) {
    execFileSync('magick', [join(OUT, 'frames', f), '-resize', '400x', join(small, f)]);
    list.push('-d', '110', join(small, f));
  }
  list.push('-d', '3000', join(small, frames[frames.length - 1]));
  execFileSync('img2webp', ['-loop', '0', '-lossy', '-q', '80', '-m', '6', ...list, '-o', join(IMG, 'push-to.webp')]);
}
