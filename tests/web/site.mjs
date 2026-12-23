#!/usr/bin/env node
// Clicks through the installer page (a site built by tools/build-site.sh) with a pretend board: a serial
// port that speaks the firmware's USB protocol, and a stand-in for esptool-js.
//   node tests/web/site.mjs --site build/site [--shots DIR]
import { createServer } from 'node:http';
import { mkdirSync, readFileSync } from 'node:fs';
import { extname, join, normalize } from 'node:path';
import { launch, sleep } from './cdp.mjs';

const args = process.argv.slice(2);
const opt = (n, d) => (args.includes(`--${n}`) ? args[args.indexOf(`--${n}`) + 1] : d);
const SITE = opt('site', 'build/site'), SHOTS = opt('shots', null);
if (SHOTS) mkdirSync(SHOTS, { recursive: true });

const TYPES = { '.html': 'text/html', '.js': 'text/javascript', '.css': 'text/css', '.json': 'application/json', '.svg': 'image/svg+xml', '.webp': 'image/webp', '.woff2': 'font/woff2', '.wasm': 'application/wasm' };
const FAKE_TOOLS = `
export { qrEncode } from './flash-real.js';
export class Transport { constructor(p) { this.p = p; } async setRTS() {} async disconnect() {} }
export class ESPLoader {
  constructor() { this.chip = { CHIP_NAME: fake.chip }; }
  async main() { if (fake.fail === 'boot') { fake.fail = ''; throw new Error('Failed to connect with the device'); } }
  async readFlashId() { return (fake.flash << 16) | 0x4068; }
  async readFlash(at, n) {
    const d = new Uint8Array(n).fill(255);
    if (fake.flashed) { d.fill(0); d.set([0x32, 0x54, 0xcd, 0xab]); d.set(new TextEncoder().encode(fake.flashed), 16); d.set(new TextEncoder().encode('rockerstep'), 48); }
    return d;
  }
  async eraseFlash() { fake.erased = true; await new Promise((r) => setTimeout(r, 150)); }
  async writeFlash(o) {
    for (let i = 0; i < o.fileArray.length; i++) for (let k = 1; k <= 10; k++) {
      await new Promise((r) => setTimeout(r, i === 3 ? fake.pace : 1));
      if (i === 3 && k === 4 && fake.fail === 'write') { fake.fail = ''; throw new Error('Write timed out'); }
      o.reportProgress(i, k, 10);
    }
    fake.parts = o.fileArray.map((f) => [f.address, f.data.length]);
    fake.fw = fake.next;
  }
  async after() { fake.held = true; }
}`;
const server = createServer((req, res) => {
  const path = normalize(decodeURIComponent(new URL(req.url, 'http://x').pathname));
  try {
    let body;
    if (path === '/vendor/flash.js') body = FAKE_TOOLS;
    else body = readFileSync(join(SITE, path === '/vendor/flash-real.js' ? '/vendor/flash.js' : path.endsWith('/') ? `${path}index.html` : path));
    res.writeHead(200, { 'Content-Type': TYPES[extname(path)] || (path.endsWith('/') ? 'text/html' : 'application/octet-stream') });
    res.end(body);
  } catch (e) {
    res.writeHead(404);
    res.end();
  }
});
await new Promise((r) => server.listen(0, '127.0.0.1', r));
const BASE = `http://localhost:${server.address().port}/`;
const VERSION = JSON.parse(readFileSync(join(SITE, 'firmware/manifest.json'), 'utf8')).version;

// Runs in the page, before its scripts.
const FAKE_BOARD = `
window.fake = { fw: null, next: '${VERSION}', chip: 'ESP32', flash: 0x18, pace: 15, fail: '', sta: null, sets: [], pass: 'starlight',
  settings: { site: { lat: 44.43, lon: 26.1, elev: 80 }, optics: { aperture: 406, focal: 1829 }, axes: [{ encoder: true }, { encoder: true }],
    wifi: { apSsid: 'Rockerstep-F43D', apPass: '********', hostname: 'rockerstep' }, setupDone: false } };
class FakePort {
  async open() {
    if (fake.fail === 'busy') { fake.fail = ''; throw new DOMException('Failed to open serial port.', 'NetworkError'); }
    let ctl;
    this.readable = new ReadableStream({ start: (c) => (ctl = c) });
    this.say = (b) => { try { ctl.enqueue(typeof b === 'string' ? new TextEncoder().encode(b) : new Uint8Array(b)); } catch (e) {} };
    this.unplug = () => ctl.error(new Error('gone'));
    this.writable = new WritableStream({ write: (c) => this.got(c) });
    fake.port = this;
    setTimeout(() => this.say('I (512) boot: a log line\\n'), 5);
  }
  async close() {}
  async setSignals(s) { if (s.requestToSend === false && s.dataTerminalReady === false) fake.held = false; }
  packet(type, d) { const p = [73, 77, 80, 82, 79, 86, 1, type, d.length, ...d]; p.push(p.reduce((a, b) => (a + b) & 255, 0)); this.say([10, ...p, 10]); }
  result(cmd, strings) { const b = strings.flatMap((s) => { const e = new TextEncoder().encode(s); return [e.length, ...e]; }); this.packet(4, [cmd, b.length, ...b]); }
  got(c) {
    if (!fake.fw || fake.held) return; // held in reset until the control lines are released
    if (c[0] === 73) {
      const cmd = c[9], d = [...c.slice(11, 11 + c[10])];
      this.packet(2, [0]);
      if (cmd === 4) setTimeout(() => {
        for (const [s, r, k] of [['Observatory', -48, 'YES'], ['Garden shed', -63, 'YES'], ['Café Ursa', -71, 'NO'], ['Neighbour', -84, 'YES'], ['Observatory', -80, 'YES']]) this.result(4, [s, String(r), k]);
        this.result(4, []);
      }, 300);
      if (cmd === 1) {
        const t = new TextDecoder(), ssid = t.decode(new Uint8Array(d.slice(1, 1 + d[0]))), pass = t.decode(new Uint8Array(d.slice(2 + d[0])));
        setTimeout(() => {
          if (pass !== fake.pass) { this.packet(2, [3]); this.packet(1, [2]); return; }
          fake.sta = ssid;
          this.packet(1, [4]);
          this.result(1, ['http://192.168.1.47/']);
        }, 300);
      }
      return;
    }
    const m = /RPC (.*)/.exec(new TextDecoder().decode(c));
    if (!m) return;
    const q = JSON.parse(m[1]);
    let r = {};
    if (q.m === 'system.info') r = { fw: fake.fw };
    if (q.m === 'wifi.status') r = { staConnected: !!fake.sta, staSsid: fake.sta || '', staIp: fake.sta ? '192.168.1.47' : '' };
    if (q.m === 'settings.get') r = fake.settings;
    if (q.m === 'settings.set') {
      fake.sets.push(q.a);
      for (const g of ['site', 'optics', 'wifi']) Object.assign(fake.settings[g], q.a[g] || {});
      if (q.a.axes) fake.settings.axes = q.a.axes;
      r = { settings: fake.settings, warnings: '' };
    }
    // In two pieces, with a log line in front.
    const text = 'W (99) wifi: noise\\nRPC ' + JSON.stringify({ id: q.id, ok: true, r }) + '\\n';
    this.say(text.slice(0, 30));
    this.say(text.slice(30));
  }
}
Object.defineProperty(navigator, 'serial', { value: { requestPort: async () => { if (fake.fail === 'none') { fake.fail = ''; throw new DOMException('No port selected by the user.', 'NotFoundError'); } return new FakePort(); } } });`;

const browser = await launch({ port: Number(opt('port', 9371)) });
let failures = 0;
const sizes = [['desktop', { width: 1280, height: 860, dpr: 1, mobile: false }], ['phone', { width: 390, height: 844, dpr: 2, mobile: true }]];
async function run(name, size, setup, body) {
  const [label, dims] = size;
  const p = await browser.newPage(dims);
  const title = `${name} (${label})`;
  try {
    await p.send('Page.addScriptToEvaluateOnNewDocument', { source: FAKE_BOARD + setup });
    await p.goto(BASE);
    const t = {
      p,
      heading: (text, ms = 9000) => p.waitFor(`document.querySelector('#view h3')?.textContent === ${JSON.stringify(text)}`, ms),
      press: (text) => p.eval(`(() => { const b = [...document.querySelectorAll('#view button, #view summary')].find((x) => x.textContent === ${JSON.stringify(text)} && !x.disabled); if (!b) throw new Error('no button: ' + ${JSON.stringify(text)}); b.click(); })()`),
      type: (field, v) => p.eval(`(() => { const e = document.querySelector('#view [name=${field}]'); e.value = ${JSON.stringify(v)}; e.dispatchEvent(new Event('input', { bubbles: true })); })()`),
      is: async (expr, what) => { if (!(await p.eval(`!!(${expr})`))) throw new Error(what || expr); },
      shot: async (n) => {
        await t.is('document.documentElement.scrollWidth <= innerWidth', 'the page scrolls sideways');
        if (!SHOTS) return;
        await p.eval(`document.getElementById('install').scrollIntoView({ behavior: 'instant' })`);
        await sleep(450);
        await p.screenshot(join(SHOTS, `${n}-${label}.png`));
      },
    };
    await body(t);
    console.log(`ok   ${title}`);
  } catch (e) {
    failures++;
    console.log(`FAIL ${title}: ${e.message} | on screen: ${await p.eval(`document.getElementById('view')?.innerText`).catch(() => '')}`);
  }
}

for (const size of sizes) {
  await run('first install, WiFi, settings', size, 'fake.pace = 160;', async (t) => {
    await t.heading('Connect the board');
    await t.shot('1-connect');
    await t.press('Choose the board');
    await t.heading('Checking the board');
    await t.heading(`Install Rockerstep ${VERSION}`);
    await t.is(`document.querySelector('#view [type=checkbox]').checked`, 'a first install must offer to erase');
    await t.shot('2-install');
    await t.press('Install');
    await t.p.waitFor(`parseInt(document.querySelector('.nums b')?.textContent) >= 40`, 8000);
    await t.shot('3-writing');
    await t.heading('Installed. Next, your home WiFi');
    await t.p.waitFor(`document.querySelectorAll('.nets label').length === 5`, 5000);
    await t.is('fake.erased && JSON.stringify(fake.parts.map((x) => x[0])) === "[4096,32768,61440,131072]"', 'wrong parts were written');
    await t.p.eval(`document.querySelector('.nets input').click()`);
    await t.type('pass', 'wrong');
    await t.shot('4-wifi');
    await t.press('Join');
    await t.p.waitFor(`document.querySelector('.problem')`, 5000);
    await t.is(`document.activeElement.name === 'pass'`, 'the password field should have the focus');
    await t.shot('5-wrong-password');
    await t.type('pass', 'starlight');
    await t.press('Join');
    await t.heading('A few settings');
    await t.shot('6-settings');
    await t.type('focal', '1200');
    await t.p.eval(`document.querySelector('[name=sensors][value="0"]').click()`);
    await t.press('Save');
    await t.heading('Ready');
    await t.is(`JSON.stringify(fake.sets) === '[{"optics":{"focal":1200},"axes":[{"encoder":false},{"encoder":false}]}]'`, 'only the changes should be sent');
    await t.is(`document.querySelectorAll('.qr').length === 2`, 'two QR codes');
    await t.shot('7-ready');
    await t.press('Disconnect');
    await t.heading('Connect the board');
  });
  await run('update keeps everything', size, `fake.fw = '0.1.9'; fake.sta = 'Observatory';`, async (t) => {
    await t.press('Choose the board');
    await t.heading(`Update to ${VERSION}`);
    await t.shot('8-update');
    await t.press('Update');
    await t.heading('On your WiFi');
    await t.is('!fake.erased', 'an update must not erase');
    await t.shot('9-on-wifi');
    await t.press('Continue');
    await t.heading('A few settings');
    await t.press('Skip');
    await t.heading('Ready');
    await t.is(`document.querySelectorAll('.qr').length === 1 && fake.sets.length === 0`);
  });
}
const desk = sizes[0];
await run('up to date', desk, `fake.fw = '${VERSION}';`, async (t) => {
  await t.press('Choose the board');
  await t.heading('Up to date');
  await t.shot('10-up-to-date');
});
await run('held in reset at first', desk, `fake.fw = '${VERSION}'; fake.held = true;`, async (t) => {
  await t.press('Choose the board');
  await t.heading('Up to date');
});
await run('silent, but Rockerstep is in its flash: keep', desk, `fake.flashed = '0.2.0';`, async (t) => {
  await t.press('Choose the board');
  await t.heading(`Install Rockerstep ${VERSION}`, 12000);
  await t.press('Install');
  await t.heading('This board already has Rockerstep');
  await t.is('!fake.erased && !fake.parts', 'nothing may be touched before the answer');
  await t.shot('13-keep');
  await t.press('Install and keep them');
  await t.heading('Installed. Next, your home WiFi');
  await t.is('!fake.erased');
});
await run('silent, but Rockerstep is in its flash: erase', desk, `fake.flashed = '0.2.0';`, async (t) => {
  await t.press('Choose the board');
  await t.heading(`Install Rockerstep ${VERSION}`, 12000);
  await t.press('Install');
  await t.heading('This board already has Rockerstep');
  await t.press('Erase everything');
  await t.heading('Installed. Next, your home WiFi');
  await t.is('fake.erased');
});
await run('no board chosen', desk, `fake.fail = 'none';`, async (t) => {
  await t.press('Choose the board');
  await t.p.waitFor(`document.querySelector('#view details')`);
  await t.shot('11-not-in-the-list');
});
await run('port in use, then it works', desk, `fake.fail = 'busy'; fake.fw = '${VERSION}';`, async (t) => {
  await t.press('Choose the board');
  await t.heading('The port is in use');
  await t.press('Try again');
  await t.heading('Up to date');
});
await run('boot loader silent, then it works', desk, `fake.fail = 'boot'; fake.fw = '0.1.9';`, async (t) => {
  await t.press('Choose the board');
  await t.heading(`Update to ${VERSION}`);
  await t.press('Update');
  await t.heading('The board did not start its installer');
  await t.shot('12-problem');
  await t.press('Try again');
  await t.heading('Installed. Next, your home WiFi');
});
await run('writing fails, then it works', desk, `fake.fail = 'write'; fake.fw = '0.1.9';`, async (t) => {
  await t.press('Choose the board');
  await t.heading(`Update to ${VERSION}`);
  await t.press('Update');
  await t.heading('Writing stopped');
  await t.press('Try again');
  await t.heading('Installed. Next, your home WiFi');
});
await run('another chip', desk, `fake.chip = 'ESP32-S3';`, async (t) => {
  await t.press('Choose the board');
  await t.heading(`Install Rockerstep ${VERSION}`);
  await t.press('Install');
  await t.heading('This is another kind of board');
  await t.is('!fake.erased && !fake.parts');
});
await run('too little flash', desk, 'fake.flash = 0x16;', async (t) => {
  await t.press('Choose the board');
  await t.heading(`Install Rockerstep ${VERSION}`);
  await t.press('Install');
  await t.heading('Not enough memory on this board');
  await t.is(`document.getElementById('view').textContent.includes('4 MB') && !fake.erased`);
});
await run('unplugged', desk, `fake.fw = '${VERSION}';`, async (t) => {
  await t.press('Choose the board');
  await t.heading('Up to date');
  await t.p.eval('fake.port.unplug()');
  await t.heading('The board was disconnected');
});
await run('the sky: choose a star', desk, '', async (t) => {
  await t.p.waitFor(`document.querySelectorAll('#picks button').length >= 2 && /^Following/.test(document.querySelector('#readout b').textContent)`, 15000);
  await t.p.eval(`[...document.querySelectorAll('#picks button')].find((b) => b.getAttribute('aria-pressed') === 'false').click()`);
  await t.p.waitFor(`/^Going/.test(document.querySelector('#readout b').textContent)`);
  await t.p.waitFor(`/^Following/.test(document.querySelector('#readout b').textContent)`, 15000);
});
await browser.close();
server.close();
console.log(failures ? `${failures} failed` : 'all passed');
process.exit(failures ? 1 : 0);
