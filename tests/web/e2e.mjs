#!/usr/bin/env node
// End-to-end click-through in headless Chromium against the mock or the simulator:
// first-run wizard, two-star alignment (stars put in the eyepiece with sim.pushTo), Tonight ->
// object -> Go -> arrival, push-to radar, joystick, Sun safety, a settings change, backup and restore.
//
//   node tests/web/mock-server.mjs --port 8093 --fresh --at 2026-12-08T19:30:00Z &
//   node tests/web/e2e.mjs --url http://localhost:8093/ --at 2026-12-08T19:30:00Z [--shots dir]
import { mkdirSync } from 'node:fs';
import { join } from 'node:path';
import { launch, sleep } from './cdp.mjs';
import { lib } from './helpers.mjs';

const { bodyInfo } = await lib('sky.js');

const args = process.argv.slice(2);
const opt = (n, d) => (args.includes(`--${n}`) ? args[args.indexOf(`--${n}`) + 1] : d);
const BASE = opt('url', 'http://localhost:8093/');
const AT = opt('at', null);
const SHOTS = opt('shots', null);
if (SHOTS) mkdirSync(SHOTS, { recursive: true });

const results = [];
let page;
async function step(name, fn) {
  const t0 = Date.now();
  try {
    await fn();
    results.push([name, 'ok', Date.now() - t0]);
    console.log(`ok   ${name} (${Date.now() - t0} ms)`);
  } catch (e) {
    results.push([name, `FAIL: ${e.message}`]);
    console.log(`FAIL ${name}: ${e.message}`);
    if (SHOTS) await page.screenshot(join(SHOTS, `fail-${name.replace(/\W+/g, '_')}.png`)).catch(() => {});
  }
  if (SHOTS) await page.screenshot(join(SHOTS, `${String(results.length).padStart(2, '0')}-${name.replace(/\W+/g, '_')}.png`)).catch(() => {});
}
const rpc = (m, a = {}) => page.eval(`window.dobSim.call(${JSON.stringify(m)}, ${JSON.stringify(a)})`);
const text = () => page.eval('document.body.innerText');
async function expectText(re, timeout = 6000) {
  const t0 = Date.now();
  for (;;) {
    const t = await text();
    if (re.test(t)) return t;
    if (Date.now() - t0 > timeout) throw new Error(`text ${re} not found; page says: ${t.slice(0, 300).replace(/\s+/g, ' ')}`);
    await sleep(150);
  }
}
async function clickText(sel, t, timeout = 5000) {
  const t0 = Date.now();
  for (;;) {
    try {
      return await page.click(sel, t);
    } catch (e) {
      if (Date.now() - t0 > timeout) throw e;
      await sleep(150);
    }
  }
}
async function setInput(sel, value) {
  await page.eval(`(() => { const i = document.querySelector(${JSON.stringify(sel)}); i.focus(); i.value = ${JSON.stringify(value)};
    i.dispatchEvent(new Event('input', {bubbles: true})); })()`);
  await sleep(100);
}

const browser = await launch({ port: Number(opt('port', 9335)) });
try {
  page = await browser.newPage({ width: 412, height: 915, dpr: 2, mobile: true, clockMs: AT ? Date.parse(AT) : null });
  await page.goto(BASE);
  await page.eval(`localStorage.clear(); sessionStorage.clear()`);
  await page.goto(BASE);
  await page.waitFor(`window.dobSim && document.querySelector('.link-dot:not(.off)')`, 10000);

  await step('first run opens the setup wizard', async () => {
    await page.waitFor(`location.hash.startsWith('#/setup')`, 6000);
    await expectText(/Welcome/);
  });

  await step('wizard: location from the city list', async () => {
    await clickText('button.btn', 'Start');
    await expectText(/Where do you observe/);
    await setInput('.search input', 'sibiu');
    await clickText('button.city', 'Sibiu');
    await page.waitFor(`document.body.innerText.includes('Now: Sibiu')`, 5000);
    const s = await rpc('settings.get');
    if (Math.abs(s.site.lat - 45.798) > 0.01) throw new Error(`site not saved: ${JSON.stringify(s.site)}`);
    await clickText('.step-foot button', 'Next');
  });

  await step('wizard: home WiFi scan, hotspot (skip)', async () => {
    await expectText(/Home WiFi/);
    await clickText('button.btn', 'Look for networks');
    // The scan runs in the background on the telescope: the button stays busy while the app asks
    // again every second, and the telescope keeps answering other requests meanwhile.
    await page.waitFor(`document.body.innerText.includes('Scanning…')`, 2000);
    const t0 = Date.now();
    await rpc('wifi.status');
    if (Date.now() - t0 > 1000) throw new Error(`the telescope took ${Date.now() - t0} ms to answer during the scan`);
    await page.waitFor(`[...document.querySelectorAll('.chips .chip')].some((c) => c.textContent.includes('Neighbour'))`, 14000);
    const chips = await page.eval(`[...document.querySelectorAll('.chips .chip')].map((c) => c.textContent.trim())`);
    if (chips.length < 2 || new Set(chips).size !== chips.length || chips.includes('')) throw new Error(`network list: ${JSON.stringify(chips)}`);
    if (await page.eval(`document.body.innerText.includes('Scanning…')`)) throw new Error('still busy after the list arrived');
    await clickText('.step-foot button', 'Skip');
    await expectText(/hotspot/i);
    await clickText('.step-foot button', 'Skip');
  });

  await step('wizard: encoder directions', async () => {
    await expectText(/Angle sensors/);
    await sleep(600);
    await page.eval(`dobSim.push(0, 3, 2000)`); // raise the tube 6°
    await expectText(/The number went up: correct/, 4000);
    await clickText('button.btn', 'Test this one');
    await sleep(400);
    await page.eval(`dobSim.push(3.5, 0, 2000)`); // turn 7° clockwise
    await page.waitFor(`document.querySelectorAll('.ck.ok').length >= 2`, 4000);
    await clickText('.step-foot button', 'Next');
  });

  await step('wizard: altitude zero', async () => {
    await expectText(/Altitude zero/);
    // Really level the tube first (the simulator knows the true altitude of the optical axis).
    for (let k = 0; k < 4; k++) {
      const alt = await page.eval(`dobSim.state().then((s) => s.optical.alt)`);
      if (Math.abs(alt) < 0.05) break;
      const ms = Math.min(20000, Math.max(300, Math.abs(alt) / 2 * 1000));
      await page.eval(`dobSim.push(0, ${alt > 0 ? -2 : 2} * ${Math.abs(alt) / 2 / (ms / 1000)}, ${ms})`);
    }
    await clickText('button.btn', 'The tube is level');
    await expectText(/zero set/);
    await clickText('.step-foot button', 'Next');
  });

  await step('wizard: motor tests measure direction and gear ratio', async () => {
    await expectText(/Motors/);
    const before = await rpc('settings.get');
    await page.click('button.btn', 'Run the test');
    const t = await expectText(/Measured gear ratio|did not see any movement/, 15000);
    if (/did not see any movement/.test(t)) throw new Error('the motor test saw no movement');
    const measured = Number(t.match(/Measured gear ratio\s*([\d.]+)/)[1]);
    const wrongWay = /wrong way/.test(t);
    await clickText('button.btn', 'Use these values');
    await expectText(/Saved\./, 4000);
    const s = await rpc('settings.get');
    if (Math.abs(s.axes[0].ratio - measured) > 0.01) throw new Error(`ratio ${s.axes[0].ratio}, measured ${measured}`);
    if (s.axes[0].motorReverse !== (wrongWay ? !before.axes[0].motorReverse : before.axes[0].motorReverse)) throw new Error('motor direction not applied');
    await clickText('.step-foot button', 'Next');
  });

  await step('wizard: limits, LEDs, sensors, finish', async () => {
    await expectText(/Safe altitude range/);
    // The tube is level from the zero step: 0° as the lowest position.
    await clickText('button.btn', 'Lowest is here');
    await clickText('.step-foot button', 'Next');
    await expectText(/LED radar/);
    await clickText('button.btn', 'Show the test pattern');
    await clickText('.step-foot button', 'Next');
    await expectText(/Sensors/);
    await clickText('.step-foot button', 'Finish');
    await expectText(/All set/);
    await clickText('button.btn', 'Finish setup');
    await page.waitFor(`location.hash.startsWith('#/align')`, 5000);
    const s = await rpc('settings.get');
    if (!s.setupDone) throw new Error('setupDone not set');
  });

  await step('sky catalogue loaded; drives on after the hand pushes', async () => {
    await page.waitFor(`window.dobSim.store.catStatus === 'ready'`, 15000);
    // Pushing by hand slips the drives (as on the real telescope): engage them again.
    await rpc('mount.drives', { on: true });
  });

  await step('two-star alignment with star identification', async () => {
    await expectText(/Not aligned yet/);
    await clickText('button.choice', 'Align on two bright stars');
    await expectText(/Point at any bright star/);
    await page.eval(`dobSim.pushToName('Capella')`);
    await sleep(300);
    await clickText('button.btn', 'It’s in the middle');
    await expectText(/second bright star/);
    await page.eval(`dobSim.pushToName('Deneb')`);
    await sleep(300);
    await clickText('button.btn', 'It’s in the middle');
    const t = await expectText(/Found|possible pairs|Which stars/, 6000);
    if (/Found/.test(t)) {
      if (!/Capella and Deneb/.test(t)) throw new Error(`wrong identification: ${t.match(/Found[^\n]*\n[^\n]*/)?.[0]}`);
      await clickText('button.btn', 'Yes, align');
    } else {
      await clickText('button.choice', 'Capella, Deneb');
    }
    await expectText(/Aligned/, 5000);
    const a = await rpc('align.status');
    if (!a.aligned || a.points !== 2) throw new Error(`align status ${JSON.stringify({ aligned: a.aligned, points: a.points })}`);
  });

  await step('Tonight -> object -> Go -> arrival', async () => {
    await rpc('mount.drives', { on: true });
    await page.eval(`location.hash = '#/find'`);
    await expectText(/Tonight/);
    await page.waitFor(`document.querySelectorAll('.obj').length > 5`, 8000);
    // Open M31 from the list.
    await clickText('button.obj', 'M31');
    await expectText(/Andromeda/);
    await clickText('button.btn', 'Go to M31');
    await expectText(/In the eyepiece|Moving|from the target/, 6000);
    await expectText(/In the eyepiece/, 40000);
    // The true pointing (simulator) must be close to M31.
    const s = await page.eval(`dobSim.state({ ra: 10.6848, dec: 41.2691 })`);
    if (!(s.error < 30)) throw new Error(`the scope is ${s.error?.toFixed(1)}′ from M31`);
  });

  await step('push-to radar guides to the target', async () => {
    await page.eval(`location.hash = '#/find?o=dso:Mel 22'`);
    await expectText(/Pleiades/);
    await rpc('mount.drives', { on: false });
    await clickText('button.btn', 'Guide me');
    await page.waitFor(`!!document.querySelector('.radar')`, 4000);
    await expectText(/turn (left|right)|raise|lower|up-down is good|left-right is good/);
    await page.eval(`dobSim.pushToName('Pleiades')`);
    await expectText(/In the field!/, 5000);
    await rpc('mount.drives', { on: true });
    await page.eval(`history.back()`);
  });

  await step('joystick: press and hold moves, release stops', async () => {
    await rpc('mount.drives', { on: true });
    await rpc('mount.stop');
    await page.eval(`location.hash = '#/find?pad=1'`);
    await page.waitFor(`!!document.querySelector('.pad')`, 4000);
    // After a hand push the drives re-engage once the tube is still.
    await page.waitFor(`dobSim.store.st.mount.axes.every((a) => !a.free)`, 15000);
    await rpc('mount.speed', { index: 2 });
    const before = await page.eval(`dobSim.state().then((s) => s.axes[0].angle)`);
    const r = await page.eval(`(() => { const b = document.querySelector('.pad').getBoundingClientRect(); return {x: b.right - b.width * 0.12, y: b.top + b.height / 2}; })()`);
    await page.send('Input.dispatchMouseEvent', { type: 'mousePressed', x: r.x, y: r.y, button: 'left', clickCount: 1 });
    await sleep(1200);
    await page.send('Input.dispatchMouseEvent', { type: 'mouseReleased', x: r.x, y: r.y, button: 'left', clickCount: 1 });
    await sleep(700);
    const after = await page.eval(`dobSim.state().then((s) => s.axes[0].angle)`);
    await sleep(500);
    const later = await page.eval(`dobSim.state().then((s) => s.axes[0].angle)`);
    const moved = ((after - before + 540) % 360) - 180;
    if (!(moved > 0.5)) throw new Error(`azimuth moved ${moved.toFixed(2)}° (expected > 0.5° to the right)`);
    if (Math.abs(later - after) > 0.05) throw new Error('still moving after release');
  });

  await step('Sun safety: tracking stops with an alert, GoTo next to the Sun refused', async () => {
    // The phone keeps its night clock; the telescope's clock jumps to a spring noon, when the Sun
    // stands where we point now (GoTo is fine at night, then it must stop by itself).
    const spring = Date.parse('2027-04-01T10:00:00Z');
    const sun = bodyInfo('Sun', spring, (await rpc('settings.get')).site);
    await rpc('mount.drives', { on: true });
    await rpc('mount.goto', { ra: sun.ra, dec: sun.dec + 3, name: 'Sun test' });
    await rpc('time.set', { utcMs: spring, tzMin: 180 });
    await page.waitFor(`(dobSim.store.st.alerts || []).some((a) => a.code === 'SUN' && a.level === 2)`, 6000);
    await expectText(/Stopped: the target is getting close to the Sun/);
    const mt = await page.eval(`dobSim.store.st.mount`);
    if (mt.tracking || mt.slewing) throw new Error(`still moving (${mt.state})`);
    // Go from an object card: up and far from the (set) Sun for the phone, refused by the telescope.
    await page.eval(`location.hash = '#/find?o=hip:3786'`); // δ Psc, 4° from the spring Sun
    await clickText('button.btn', 'Go to');
    await expectText(/too close to the Sun\. Sunlight through the telescope blinds/, 5000);
    // The alert stays visible above the card.
    const onTop = await page.eval(`(() => { const a = document.querySelector('.alert.l2'); if (!a) return false;
      const r = a.getBoundingClientRect(); return a.contains(document.elementFromPoint(r.left + r.width / 2, r.top + r.height / 2)); })()`);
    if (!onTop) throw new Error('the Sun alert is hidden behind the card');
    if (SHOTS) await page.screenshot(join(SHOTS, 'sun-safety.png'));
    await rpc('time.set', { utcMs: await page.eval('Date.now()'), tzMin: 120 });
    await page.click('.alert.l2 .x');
    await page.eval(`history.back()`);
  });

  await step('settings change: add an eyepiece and use it', async () => {
    await page.eval(`location.hash = '#/more/settings/optics'`);
    await expectText(/Add an eyepiece/i);
    const has9 = await page.eval(`[...document.querySelectorAll('button.btn')].some((b) => b.textContent.includes('9 mm'))`);
    if (!has9) {
      const inputs = `[...document.querySelectorAll('.card input')]`;
      // Type each value, let the component see it, then leave the field (fields commit on blur).
      for (const [k, v] of [[0, '9 mm'], [1, '9'], [2, '82']]) {
        await page.eval(`(() => { const i = ${inputs}.slice(-3)[${k}]; i.focus(); i.value = ${JSON.stringify(v)}; i.dispatchEvent(new Event('input', {bubbles: true})); })()`);
        await sleep(120);
        await page.eval(`${inputs}.slice(-3)[${k}].blur()`);
        await sleep(120);
      }
      await clickText('button.btn', 'Add');
      await expectText(/9 mm · 203×/, 4000);
    }
    const fieldBefore = await page.eval(`dobSim.store.st.field`);
    await clickText('button.btn', '9 mm');
    await page.waitFor(`dobSim.call('settings.get').then((s) => s.optics.eyepieces[s.optics.eyepiece].focal === 9)`, 4000);
    await page.waitFor(`dobSim.store.st.field < ${fieldBefore}`, 3000);
  });

  await step('backup and restore', async () => {
    const backup = await page.eval(`fetch('/api/settings.json').then((r) => r.json())`);
    if (backup.dobctl !== 1) throw new Error('backup format');
    backup.settings.site.name = 'Restored Site';
    const r = await page.eval(`fetch('/api/settings', {method: 'POST', body: ${JSON.stringify(JSON.stringify(backup))}}).then((r) => r.json())`);
    if (!r.ok) throw new Error(`restore: ${JSON.stringify(r)}`);
    await page.waitFor(`document.querySelector('.link-dot.off')`, 6000).catch(() => {});
    await page.waitFor(`document.querySelector('.link-dot:not(.off)')`, 15000);
    await page.waitFor(`dobSim.call('settings.get').then((s) => s.site.name === 'Restored Site')`, 5000);
  });

  // Expected while the telescope restarts after the restore: the browser logs refused WebSocket
  // connections until it is back.
  const errs = page.errors.filter((e) => !/Failed to load resource|WebSocket connection to .* failed/.test(e));
  await step('no console errors', async () => {
    if (errs.length) throw new Error(errs.slice(0, 5).join(' | '));
  });
} finally {
  await browser.close();
}
const failed = results.filter((r) => r[1] !== 'ok');
console.log(`${results.length - failed.length}/${results.length} steps passed`);
process.exit(failed.length ? 1 : 0);
