// The Settings part of the installer page: talks to the firmware over the USB cable with text lines,
// `RPC {"id":1,"m":"settings.get"}` (core/net/usb.h). The same port is used by ESP Web Tools for
// installing, one at a time.
const $ = (id) => document.getElementById(id);
const form = $('form'), msg = $('msg');

// Chrome on Android has no Web Serial for USB: ESP Web Tools brings drivers over WebUSB.
const useWebUsb = 'usb' in navigator && (!('serial' in navigator) || /Android/.test(navigator.userAgent));
const supported = window.isSecureContext && ('serial' in navigator || 'usb' in navigator);
const webUsb = useWebUsb ? import('./vendor/esp-web-tools/usb-serial.js') : null;
webUsb?.catch(() => {});

if (!supported) {
  $('serial').hidden = $('connect-row').hidden = true;
  $('no-serial').hidden = false;
}
fetch('firmware/manifest.json').then((r) => r.json()).then((m) => ($('version').textContent = m.version)).catch(() => {});

function say(text, bad = false) {
  msg.textContent = text;
  msg.classList.toggle('bad', bad);
}

class Board {
  static async open() {
    const port = useWebUsb ? await (await webUsb).requestUsbSerialPort() : await navigator.serial.requestPort();
    await port.open({ baudRate: 115200, bufferSize: 8192 });
    return new Board(port);
  }
  constructor(port) {
    this.port = port;
    this.waiting = new Map();
    this.id = 0;
    this.reader = port.readable.getReader();
    this.writer = port.writable.getWriter();
    this.done = this.read();
  }
  async read() {
    const dec = new TextDecoder();
    let text = '';
    try {
      for (;;) {
        const { value, done } = await this.reader.read();
        if (done) break;
        text += dec.decode(value, { stream: true });
        const lines = text.split('\n');
        text = lines.pop().slice(-20000);
        for (const l of lines) if (l.startsWith('RPC ')) this.reply(l.slice(4));
      }
    } catch (e) {
      /* unplugged */
    }
    this.closed = true;
    for (const w of this.waiting.values()) w.reject(new Error('The board was disconnected.'));
    this.waiting.clear();
    if (!this.closing) this.onlost?.();
  }
  reply(line) {
    let r;
    try {
      r = JSON.parse(line);
    } catch (e) {
      return; // cut by a restart
    }
    const w = this.waiting.get(r.id);
    if (!w) return;
    this.waiting.delete(r.id);
    if (r.ok) w.resolve(r.r);
    else w.reject(new Error(r.text || r.code));
  }
  async call(m, a = {}, ms = 4000) {
    if (this.closed) throw new Error('The board was disconnected.');
    const id = ++this.id;
    const answer = new Promise((resolve, reject) => {
      this.waiting.set(id, { resolve, reject });
      setTimeout(() => this.waiting.delete(id) && reject(new Error('The board does not answer.')), ms);
    });
    answer.catch(() => {});
    await this.writer.write(new TextEncoder().encode(`\nRPC ${JSON.stringify({ id, m, a })}\n`));
    return answer;
  }
  // Opening the port restarts some boards: keep asking until it has started.
  async hello() {
    for (let i = 0; ; i++) {
      try {
        return await this.call('system.info', {}, 1000);
      } catch (e) {
        if (this.closed || i >= 11) throw e;
      }
    }
  }
  async close() {
    this.closing = true;
    await this.reader.cancel().catch(() => {});
    await this.done;
    this.reader.releaseLock();
    await this.writer.close().catch(() => {});
    this.writer.releaseLock();
    await this.port.close().catch(() => {});
  }
}

let board = null, before = null;

function fill(s) {
  before = s;
  const f = form.elements;
  f.lat.value = +s.site.lat.toFixed(5);
  f.lon.value = +s.site.lon.toFixed(5);
  f.elev.value = Math.round(s.site.elev);
  f.aperture.value = s.optics.aperture;
  f.focal.value = s.optics.focal;
  const [a, b] = s.axes.map((x) => x.encoder);
  f.sensors.value = a === b ? (a ? '1' : '0') : ''; // one of each: leave it alone
  f.apSsid.value = s.wifi.apSsid;
  f.apPass.value = '';
  f.hostname.value = s.wifi.hostname;
}

// Only what was changed, so nothing else on the telescope is touched.
function changes() {
  const f = form.elements, p = {};
  const put = (group, key, v, old) => v !== old && ((p[group] ??= {})[key] = v);
  const num = (group, key, shown) => put(group, key, Number(f[key].value), shown);
  num('site', 'lat', +before.site.lat.toFixed(5));
  num('site', 'lon', +before.site.lon.toFixed(5));
  num('site', 'elev', Math.round(before.site.elev));
  num('optics', 'aperture', before.optics.aperture);
  num('optics', 'focal', before.optics.focal);
  put('wifi', 'apSsid', f.apSsid.value.trim(), before.wifi.apSsid);
  put('wifi', 'hostname', f.hostname.value, before.wifi.hostname);
  if (f.apPass.value) put('wifi', 'apPass', f.apPass.value);
  if (f.sensors.value) {
    const v = f.sensors.value === '1';
    if (before.axes.some((x) => x.encoder !== v)) p.axes = [{ encoder: v }, { encoder: v }];
  }
  return p;
}

async function disconnect(text = '') {
  const b = board;
  board = null;
  form.hidden = true;
  $('connect-row').hidden = false;
  say(text);
  if (b) await b.close();
}

$('connect').onclick = async () => {
  $('connect').disabled = true;
  try {
    say('');
    board = await Board.open();
    board.onlost = () => disconnect('The board was disconnected.');
    say('Reading…');
    const info = await board.hello();
    await board.call('time.set', { utcMs: Date.now(), tzMin: -new Date().getTimezoneOffset() });
    fill(await board.call('settings.get'));
    say(`Connected. Rockerstep ${info.fw}.`);
    form.hidden = false;
    $('connect-row').hidden = true;
  } catch (e) {
    const b = board;
    board = null;
    await b?.close();
    if (e.name === 'NotFoundError') say(''); // the visitor closed the list
    else if (e.name === 'InvalidStateError' || e.name === 'NetworkError') say('Another program or tab is using the board. Close it and try again.', true);
    else say(`${e.message} Is Rockerstep 0.2 or newer installed on it?`, true);
  }
  $('connect').disabled = false;
};
$('close').onclick = () => disconnect();

form.onsubmit = async (ev) => {
  ev.preventDefault();
  const p = changes();
  if (!Object.keys(p).length) return say('Nothing was changed.');
  const save = form.querySelector('[type=submit]');
  save.disabled = true;
  try {
    const r = await board.call('settings.set', p);
    fill(r.settings);
    if (r.warnings) say(`Saved, except: ${r.warnings}`, true);
    else say('Saved.');
  } catch (e) {
    say(e.message, true);
  }
  save.disabled = false;
};

$('locate').onclick = () => {
  if (!navigator.geolocation) return ($('locmsg').textContent = 'This browser cannot tell the location.');
  $('locmsg').textContent = 'Looking…';
  navigator.geolocation.getCurrentPosition(({ coords: c }) => {
    form.elements.lat.value = +c.latitude.toFixed(5);
    form.elements.lon.value = +c.longitude.toFixed(5);
    if (c.altitude != null) form.elements.elev.value = Math.round(c.altitude);
    $('locmsg').textContent = `Within ${c.accuracy < 1000 ? `${Math.round(c.accuracy)} m` : `${Math.round(c.accuracy / 1000)} km`}. Save to keep it.`;
  }, (e) => ($('locmsg').textContent = e.code === 1 ? 'The browser did not allow it. Type it in instead.' : 'No location found. Type it in instead.'), { timeout: 15000, maximumAge: 600000 });
};
