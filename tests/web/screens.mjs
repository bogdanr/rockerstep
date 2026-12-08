#!/usr/bin/env node
// Render every screen in headless Chromium and save screenshots; report console errors.
//   node tests/web/screens.mjs --url http://localhost:8080/ --out <dir> [--at ISO] [--only name,name]
//        [--themes night,day] [--sizes phone,desktop]
// Start the mock first (node tests/web/mock-server.mjs --port 8080 --at <same ISO>), or the simulator.
import { mkdirSync } from 'node:fs';
import { join } from 'node:path';
import { launch, sleep } from './cdp.mjs';
import { nightAudit } from './png.mjs';

const args = process.argv.slice(2);
const opt = (n, d) => (args.includes(`--${n}`) ? args[args.indexOf(`--${n}`) + 1] : d);
const BASE = opt('url', 'http://localhost:8080/');
const OUT = opt('out', join(process.env.SCRATCH || '/tmp', 'screens'));
const AT = opt('at', null);
const ONLY = opt('only', null)?.split(',');
const THEMES = opt('themes', 'night,day').split(',');
const SIZES = opt('sizes', 'phone,desktop').split(',');
mkdirSync(OUT, { recursive: true });

const SIZE = { phone: { width: 412, height: 915, dpr: 2.625, mobile: true }, desktop: { width: 1280, height: 800, dpr: 1, mobile: false } };

// [name, hash, setup (async page => void)]
const SCREENS = [
  ['tonight', '#/find', null, 2500],
  ['search', '#/find', async (p) => p.eval(`(() => { const i = document.querySelector('.search input'); i.value = 'ring'; i.dispatchEvent(new Event('input', {bubbles:true})); })()`), 1500],
  ['card-m13', '#/find?o=dso:NGC 6205', null, 1500],
  ['card-saturn', '#/find?o=planet:Saturn', null, 1200],
  ['lists', '#/find', async (p) => p.click('.chip', 'My list'), 1000],
  ['chart', '#/chart', null, 2500],
  ['chart-zoom', '#/chart?c=dso:NGC 224', null, 2500],
  ['pad', '#/find?pad=1', null, 800],
  ['status', '#/find?status=1', null, 800],
  ['align', '#/align', async (p) => p.eval(`dobSim.call('align.clear')`), 1000],
  ['align-two', '#/align/two', null, 800],
  ['align-known', '#/align/known', null, 1500],
  ['radar', '#/find?radar=1', async (p) => {
    // Needs an alignment: the saved one, or a one-star sync on Vega (fresh simulator).
    await p.eval(`dobSim.call('align.sameSpot').catch(() => dobSim.call('align.add', {ra: 279.2346, dec: 38.7837, name: 'Vega'}))
      .then(() => dobSim.call('mount.target', {ra: 250.42, dec: 36.46, name: 'M13 Hercules', radar: true}))`);
  }, 1500],
  ['more', '#/more', null, 600],
  ['comfort', '#/more/comfort', null, 800],
  ['calib', '#/more/calib', null, 1200],
  ['horizon', '#/more/horizon', null, 1000],
  ['settings', '#/more/settings', null, 800],
  ['settings-mount', '#/more/settings/mount', null, 800],
  ['settings-optics', '#/more/settings/optics', null, 800],
  ['settings-site', '#/more/settings/site', null, 800],
  ['apps', '#/more/apps', null, 600],
  ['update', '#/more/update', null, 600],
  ['diag', '#/more/diag', null, 1500],
  ['about', '#/more/about', null, 600],
  ['wizard-welcome', '#/setup/welcome', null, 600],
  ['wizard-encoders', '#/setup/encoders', null, 1200],
  ['wizard-motors', '#/setup/motors', null, 800],
  ['wizard-leds', '#/setup/leds', null, 800],
];

const browser = await launch({ port: Number(opt('port', 9333)) });
const report = [];
try {
  for (const size of SIZES) {
    for (const theme of THEMES) {
      const page = await browser.newPage({ ...SIZE[size], clockMs: AT ? Date.parse(AT) : null });
      await page.goto(BASE);
      await page.eval(`localStorage.setItem('dob.prefs', JSON.stringify({theme: '${theme}', dim: 0.85})); sessionStorage.setItem('dob.setupLater','1')`);
      for (const [name, hash, setup, wait] of SCREENS) {
        if (ONLY && !ONLY.includes(name)) continue;
        const before = page.errors.length;
        await page.eval(`sessionStorage.removeItem('dob.q'); sessionStorage.removeItem('dob.view')`).catch(() => {});
        await page.goto(`${BASE}${hash}`);
        await page.waitFor(`document.querySelector('.status') && window.dobSim`, 8000).catch(() => {});
        await page.waitFor(`document.querySelector('.link-dot:not(.off)')`, 4000).catch(() => {});
        if (setup) {
          try {
            await setup(page);
          } catch (e) {
            page.errors.push(`setup ${name}: ${e.message}`);
          }
        }
        await sleep(wait || 800);
        const file = join(OUT, `${name}-${theme}-${size}.png`);
        await page.screenshot(file);
        const errs = page.errors.slice(before);
        // Night mode must not emit green or blue light anywhere on screen.
        if (theme === 'night') {
          const a = nightAudit(file);
          if (a.bad) errs.push(`night mode: ${a.bad} pixels with green/blue light (worst ${a.worst} at ${a.sample.slice(0, 2).join(',')} rgb ${a.sample.slice(2).join(',')})`);
        }
        report.push({ name, theme, size, file, errors: errs });
        if (errs.length) console.log(`${name}/${theme}/${size}: ${errs.length} error(s): ${errs.slice(0, 3).join(' | ')}`);
      }
      await page.close();
    }
  }
} finally {
  await browser.close();
}
const total = report.reduce((n, r) => n + r.errors.length, 0);
console.log(`${report.length} screenshots in ${OUT}, ${total} problems (console errors, night-mode light)`);
process.exit(total ? 1 : 0);
