#!/usr/bin/env node
// Render every screen in headless Chromium and save screenshots; report console errors.
//   node tests/web/screens.mjs --url http://localhost:8080/ --out <dir> [--at ISO] [--only name,name]
//        [--themes night,dark] [--sizes phone,desktop]
// Checks on every shot, by the theme actually on screen (the setup wizard is always Dark): the red night
// theme must emit no green or blue light (pixel check); the Dark theme must keep text readable
// (computed contrast at least 4.5:1, 3:1 for large text).
// Start the mock first (node tests/web/mock-server.mjs --port 8080 --at <same ISO>), or the simulator.
import { mkdirSync } from 'node:fs';
import { join } from 'node:path';
import { launch, sleep } from './cdp.mjs';
import { nightAudit } from './png.mjs';
import { lib } from './helpers.mjs';

const { bodyInfo } = await lib('sky.js');

const args = process.argv.slice(2);
const opt = (n, d) => (args.includes(`--${n}`) ? args[args.indexOf(`--${n}`) + 1] : d);
const BASE = opt('url', 'http://localhost:8080/');
const OUT = opt('out', join(process.env.SCRATCH || '/tmp', 'screens'));
const AT = opt('at', null);
const ONLY = opt('only', null)?.split(',');
const THEMES = opt('themes', 'night,dark').split(',');
const SIZES = opt('sizes', 'phone,desktop').split(',');
mkdirSync(OUT, { recursive: true });

const SIZE = { phone: { width: 412, height: 915, dpr: 2.625, mobile: true }, desktop: { width: 1280, height: 800, dpr: 1, mobile: false } };

// Click a button once it is there (settings arrive just after the page connects).
async function clickWhen(p, text) {
  await p.waitFor(`[...document.querySelectorAll('button.btn')].some((b) => b.textContent.includes(${JSON.stringify(text)}) && !b.disabled)`, 8000);
  await p.click('button.btn', text);
}

// Open the chart with a given view (set while another screen is shown: the chart saves its own).
const chartView = (view) => async (p) => {
  await p.eval(`sessionStorage.setItem('dob.view', ${JSON.stringify(JSON.stringify(view))})`);
  await p.goto(`${BASE}#/chart`);
  await p.waitFor(`document.querySelector('.status') && window.dobSim`, 8000);
};
const TREES = [[0, 6], [40, 14], [75, 9], [110, 3], [150, 0], [200, 4], [230, 18], [260, 22], [290, 8], [330, 4]];
// The SUN alert: GoTo at night where the Sun will be on a spring noon, then move the telescope's clock there.
const SPRING_NOON = Date.parse('2027-04-01T10:00:00Z');
async function sunAlert(p) {
  const sun = bodyInfo('Sun', SPRING_NOON, await p.eval(`dobSim.call('settings.get').then((s) => s.site)`));
  await p.eval(`dobSim.call('align.sameSpot').catch(() => dobSim.call('align.add', {ra: 279.2346, dec: 38.7837, name: 'Vega'}))
    .then(() => dobSim.call('mount.drives', {on: true}))
    .then(() => dobSim.call('mount.goto', {ra: ${sun.ra}, dec: ${sun.dec + 3}, name: 'Sun test'}))
    .then(() => dobSim.call('time.set', {utcMs: ${SPRING_NOON}, tzMin: 180}))`);
  await p.waitFor(`(dobSim.store.st.alerts || []).some((a) => a.code === 'SUN')`, 6000);
}

// [name, hash, setup (async page => void), wait ms, {at: page clock, after: teardown, last: run after
// all the others (they change the telescope's clock or leave a 2-minute alert)}]
const SCREENS = [
  ['tonight', '#/find', null, 2500],
  ['search', '#/find', async (p) => p.eval(`(() => { const i = document.querySelector('.search input'); i.value = 'ring'; i.dispatchEvent(new Event('input', {bubbles:true})); })()`), 1500],
  ['card-m13', '#/find?o=dso:NGC 6205', null, 1500],
  ['card-saturn', '#/find?o=planet:Saturn', null, 1200],
  ['card-canopus', '#/find?o=hip:30438', null, 1200],
  ['lists', '#/find', async (p) => p.click('.chip', 'My list'), 1000],
  ['chart', '#/chart', null, 2500],
  ['chart-zoom', '#/chart?c=dso:NGC 224', null, 2500],
  ['chart-up', '#/find', chartView({ az: 0, alt: 90, fov: 200 }), 2000],
  ['chart-level', '#/find', chartView({ az: 200, alt: 0, fov: 60 }), 2000],
  ['chart-trees', '#/find', async (p) => {
    await p.eval(`dobSim.call('user.get', {key: 'horizon'}).then((h) => { sessionStorage.setItem('hz.before', JSON.stringify(h)); return dobSim.call('user.set', {key: 'horizon', value: ${JSON.stringify(TREES)}}); })`);
    await chartView({ az: 200, alt: 25, fov: 120 })(p);
  }, 2000, { after: (p) => p.eval(`(() => { const h = JSON.parse(sessionStorage.getItem('hz.before') || 'null');
    return h ? dobSim.call('user.set', {key: 'horizon', value: h}) : dobSim.call('user.delete', {key: 'horizon'}); })()`) }],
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
  ['settings-wifi', '#/more/settings/wifi', async (p) => {
    await clickWhen(p, 'Scan for networks');
    await p.waitFor(`document.querySelectorAll('.chips .chip').length > 0 && !document.body.innerText.includes('Scanning…')`, 14000);
  }, 600],
  ['apps', '#/more/apps', null, 600],
  ['update', '#/more/update', null, 600],
  ['diag', '#/more/diag', null, 1500],
  ['about', '#/more/about', null, 600],
  ['wizard-welcome', '#/setup/welcome', null, 600],
  ['wizard-wifi', '#/setup/wifi', null, 2200],
  ['wizard-encoders', '#/setup/encoders', async (p) => { await p.eval(`dobSim.push(4, 4, 1500)`); }, 1200],
  ['wizard-range', '#/setup/range', async (p) => {
    // Measure a range by hand (the simulator's hand), then apply it.
    await p.eval(`(async () => {
      const alt = async () => (await dobSim.call('wizard.encoders'))[1].angle;
      const to = async (t) => { const d = t - await alt(); if (Math.abs(d) > 0.2) await dobSim.push(0, Math.sign(d) * 25, Math.round(Math.abs(d) / 25 * 1000)); };
      await dobSim.call('wizard.range', {action: 'start'});
      await to(-3); await dobSim.push(4, 0, 3000); await to(92); await to(48);
      await dobSim.call('wizard.rangeApply', {margin: 0.05});
    })()`);
    await p.goto(`${BASE}#/setup/range`);
    await p.waitFor(`document.querySelector('.dob .safe')`, 6000);
  }, 800],
  ['wizard-motors', '#/setup/motors', async (p) => {
    await clickWhen(p, 'Ready to move');
    await p.waitFor(`document.querySelector('.pad.tap .a-up:not([disabled])')`, 4000);
    await p.eval(`document.querySelector('.pad.tap .a-up').click()`);
    await p.waitFor(`document.body.innerText.includes('Moving…')`, 3000);
    await p.waitFor(`!document.body.innerText.includes('Moving…')`, 20000);
  }, 600],
  ['wizard-done', '#/setup/done', null, 600],
  ['settings-sensors', '#/more/settings/sensors', null, 800],
  ['settings-leds', '#/more/settings/leds', null, 800],
  ['settings-limits', '#/more/settings/limits', null, 800],
  ['card-near-sun', '#/find?o=hip:80763', null, 1500, { at: '2026-12-09T10:00:00Z', last: true }], // Antares at noon
  ['sun-alert', '#/find?o=dso:NGC 224', sunAlert, 1000, { last: true, after: (p) => p.eval(`dobSim.call('time.set', {utcMs: Date.now(), tzMin: 120}).then(() => dobSim.call('mount.stop'))`) }],
];

// Text contrast of everything visible on screen (WCAG): text colour (with opacity) against the
// background it sits on. Disabled controls are exempt.
const CONTRAST = `(() => {
  const parse = (c) => { const m = /rgba?\(([^)]+)\)/.exec(c || ''); if (!m) return null;
    const p = m[1].split(/[\s,\/]+/).filter(Boolean).map(Number); return [p[0], p[1], p[2], p.length > 3 ? p[3] : 1]; };
  const lin = (v) => { v /= 255; return v <= 0.03928 ? v / 12.92 : Math.pow((v + 0.055) / 1.055, 2.4); };
  const lum = (c) => 0.2126 * lin(c[0]) + 0.7152 * lin(c[1]) + 0.0722 * lin(c[2]);
  const over = (top, under) => [0, 1, 2].map((i) => top[i] * top[3] + under[i] * (1 - top[3]));
  const bgOf = (el) => {
    const layers = [];
    for (let e = el; e; e = e.parentElement) {
      const c = parse(getComputedStyle(e).backgroundColor);
      if (c && c[3] > 0) { layers.push(c); if (c[3] >= 1) break; }
    }
    let bg = parse(getComputedStyle(document.documentElement).backgroundColor) || [0, 0, 0, 1];
    for (let i = layers.length - 1; i >= 0; i--) bg = over(layers[i], bg);
    return bg.slice(0, 3);
  };
  const opacity = (el) => { let a = 1; for (let e = el; e; e = e.parentElement) a *= Number(getComputedStyle(e).opacity); return a; };
  const bad = [], seen = new Set();
  const w = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT);
  for (let n = w.nextNode(); n; n = w.nextNode()) {
    const el = n.parentElement;
    if (!el || seen.has(el) || !n.textContent.trim()) continue;
    seen.add(el);
    const r = el.getBoundingClientRect();
    if (!r.width || !r.height || r.bottom < 0 || r.top > innerHeight || r.right < 0 || r.left > innerWidth) continue;
    if (el.closest('[disabled], [aria-hidden="true"], .sim-panel')) continue;
    const cs = getComputedStyle(el);
    if (cs.visibility === 'hidden') continue;
    const fg = parse(el instanceof SVGElement ? cs.fill : cs.color);
    if (!fg) continue;
    const bg = bgOf(el);
    const eff = over([fg[0], fg[1], fg[2], fg[3] * opacity(el)], bg);
    const L1 = lum(eff), L2 = lum(bg);
    const ratio = (Math.max(L1, L2) + 0.05) / (Math.min(L1, L2) + 0.05);
    const px = parseFloat(cs.fontSize), large = px >= 24 || (Number(cs.fontWeight) >= 700 && px >= 18.66);
    if (ratio < (large ? 3 : 4.5)) bad.push(JSON.stringify(n.textContent.trim().slice(0, 30)) + ' ' + ratio.toFixed(2));
  }
  return bad;
})()`;

const browser = await launch({ port: Number(opt('port', 9333)) });
const report = [];
async function openPage(size, theme, at) {
  const page = await browser.newPage({ ...SIZE[size], clockMs: at ? Date.parse(at) : null });
  await page.goto(BASE);
  await page.eval(`localStorage.setItem('dob.prefs', JSON.stringify({theme: '${theme}', dim: 0.85})); sessionStorage.setItem('dob.setupLater','1')`);
  return page;
}
async function shoot(page, size, theme, [name, hash, setup, wait, o = {}]) {
  const before = page.errors.length;
  await page.eval(`sessionStorage.removeItem('dob.q'); sessionStorage.removeItem('dob.view')`).catch(() => {});
  await page.goto(`${BASE}${hash}`);
  await page.waitFor(`document.querySelector('.status') && window.dobSim`, 8000).catch(() => {});
  await page.waitFor(`dobSim.store.conn.status === 'open'`, 4000).catch(() => {});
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
  const shown = await page.eval('document.documentElement.className').catch(() => theme);
  const audit = [];
  if (shown === 'night') {
    // The red night theme must not emit green or blue light anywhere on screen.
    const a = nightAudit(file);
    if (a.bad) audit.push(`night mode: ${a.bad} pixels with green/blue light (worst ${a.worst} at ${a.sample.slice(0, 2).join(',')} rgb ${a.sample.slice(2).join(',')})`);
  } else {
    const bad = await page.eval(CONTRAST).catch((e) => [`contrast check failed: ${e.message}`]);
    if (bad.length) audit.push(`low contrast: ${bad.slice(0, 4).join(' | ')}${bad.length > 4 ? ` (+${bad.length - 4})` : ''}`);
  }
  if (o.after) await o.after(page).catch((e) => page.errors.push(`after ${name}: ${e.message}`));
  const errs = [...page.errors.slice(before), ...audit];
  report.push({ name, theme, shown, size, file, errors: errs });
  if (errs.length) console.log(`${name}/${theme}/${size}: ${errs.length} error(s): ${errs.slice(0, 3).join(' | ')}`);
}
const wanted = SCREENS.filter(([name]) => !ONLY || ONLY.includes(name));
try {
  // A SUN alert left by an earlier run (the e2e's Sun step) stays up for two minutes: wait it out.
  const p0 = await openPage(SIZES[0], THEMES[0], AT);
  await p0.waitFor(`window.dobSim && dobSim.store.st`, 10000).catch(() => {});
  const sunUp = `(dobSim.store.st.alerts || []).some((a) => a.code === 'SUN')`;
  if (await p0.eval(sunUp).catch(() => false)) {
    console.log('waiting for the SUN alert of an earlier run to expire (up to 2 minutes)');
    await p0.waitFor(`!${sunUp}`, 130000).catch(() => {});
  }
  await p0.close();
  for (const last of [false, true]) {
    for (const size of SIZES) {
      for (const theme of THEMES) {
        const list = wanted.filter((sc) => !!sc[4]?.last === last);
        if (!list.length) continue;
        const page = await openPage(size, theme, AT);
        for (const sc of list) {
          if (sc[4]?.at) {
            const other = await openPage(size, theme, sc[4].at);
            await shoot(other, size, theme, sc);
            await other.close();
          } else await shoot(page, size, theme, sc);
        }
        await page.close();
      }
    }
  }
} finally {
  await browser.close();
}
const total = report.reduce((n, r) => n + r.errors.length, 0);
console.log(`${report.length} screenshots in ${OUT}, ${total} problems (console errors, night-mode light)`);
process.exit(total ? 1 : 0);
