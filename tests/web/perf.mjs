#!/usr/bin/env node
// Load-time check on a throttled "mid-range phone over the ESP32" profile: network 400 KB/s with
// 30 ms latency, CPU 4x slower. Reports first contentful paint, app shell ready, catalogue ready.
//   node tests/web/perf.mjs --url http://localhost:8092/ [--kbps 400] [--cpu 4] [--runs 3]
import { launch, sleep } from './cdp.mjs';

const args = process.argv.slice(2);
const opt = (n, d) => (args.includes(`--${n}`) ? args[args.indexOf(`--${n}`) + 1] : d);
const URL_ = opt('url', 'http://localhost:8092/');
const KBPS = Number(opt('kbps', 400)), CPU = Number(opt('cpu', 4)), RUNS = Number(opt('runs', 3));

const browser = await launch({ port: Number(opt('port', 9337)) });
const rows = [];
try {
  for (let run = 0; run < RUNS; run++) {
    const page = await browser.newPage({ width: 412, height: 915, dpr: 2.625, mobile: true });
    await page.send('Network.enable');
    await page.send('Network.setCacheDisabled', { cacheDisabled: true });
    await page.send('Network.emulateNetworkConditions', { offline: false, latency: 30, downloadThroughput: KBPS * 1024, uploadThroughput: 200 * 1024 });
    await page.send('Emulation.setCPUThrottlingRate', { rate: CPU });
    await page.send('Page.addScriptToEvaluateOnNewDocument', {
      source: `window.__t = {}; new MutationObserver(() => {
        if (!window.__t.shell && document.querySelector('.status')) window.__t.shell = performance.now();
        if (!window.__t.list && document.querySelectorAll('.obj').length > 3) window.__t.list = performance.now();
      }).observe(document, { childList: true, subtree: true });`,
    });
    await page.goto(URL_);
    await page.waitFor(`window.__t.list`, 30000).catch(() => {});
    const r = await page.eval(`({ fcp: performance.getEntriesByType('paint').find((p) => p.name === 'first-contentful-paint')?.startTime,
      shell: window.__t.shell, list: window.__t.list,
      bytes: performance.getEntriesByType('resource').reduce((n, e) => n + (e.transferSize || 0), 0) + (performance.getEntriesByType('navigation')[0]?.transferSize || 0) })`);
    rows.push(r);
    console.log(`run ${run + 1}: first paint ${Math.round(r.fcp)} ms, app shell ${Math.round(r.shell)} ms, Tonight list (with catalogues) ${Math.round(r.list)} ms, ${Math.round(r.bytes / 1024)} KB transferred`);
    await page.close();
    await sleep(300);
  }
} finally {
  await browser.close();
}
const med = (k) => rows.map((r) => r[k]).sort((a, b) => a - b)[Math.floor(rows.length / 2)];
console.log(`median: first paint ${Math.round(med('fcp'))} ms, app shell ${Math.round(med('shell'))} ms, Tonight list ${Math.round(med('list'))} ms (${KBPS} KB/s, CPU x${CPU})`);
