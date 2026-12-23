// The board on the USB cable. While the firmware runs it answers text lines and Improv packets on the
// same port (docs/api.md, section 9); for installing, esptool-js talks to the chip's boot loader.
const useWebUsb = 'usb' in navigator && (!('serial' in navigator) || /Android/.test(navigator.userAgent));
export const supported = window.isSecureContext && ('serial' in navigator || 'usb' in navigator);

// Asking for a device has to follow a click at once, so the Android drivers are loaded beforehand.
const usb = supported && useWebUsb ? import('./vendor/usb.js') : null;
usb?.catch(() => {});
let tools = null;
export const loadTools = () => (tools ??= import('./vendor/flash.js').catch((e) => {
  tools = null;
  throw e;
}));

export const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const enc = new TextEncoder(), dec = new TextDecoder();
const HEAD = [73, 77, 80, 82, 79, 86]; // IMPROV

export class BoardError extends Error {
  constructor(code, text) {
    super(text || code);
    this.code = code;
  }
}

export async function pickPort() {
  return useWebUsb ? (await usb).requestUsbSerialPort() : navigator.serial.requestPort();
}

export class Board {
  constructor(port) {
    this.port = port;
    this.id = 0;
    this.calls = new Map();
    this.log = [];
    this.onlost = null;
  }

  async open() {
    try {
      await this.port.open({ baudRate: 115200, bufferSize: 8192 });
    } catch (e) {
      throw new BoardError('BUSY', e.message);
    }
    this.closing = this.closed = false;
    this.buf = [];
    this.reader = this.port.readable.getReader();
    this.writer = this.port.writable.getWriter();
    this.done = this.read();
  }

  async close() {
    if (!this.reader) return;
    this.closing = true;
    await this.reader.cancel().catch(() => {});
    await this.done;
    this.reader.releaseLock();
    this.writer.releaseLock();
    this.reader = null;
    await this.port.close().catch(() => {});
  }

  async read() {
    try {
      for (;;) {
        const { value, done } = await this.reader.read();
        if (done) break;
        for (const b of value) this.byte(b);
      }
    } catch (e) {
      /* unplugged */
    }
    this.closed = true;
    for (const c of this.calls.values()) c.reject(new BoardError('LOST'));
    this.calls.clear();
    this.improv?.reject(new BoardError('LOST'));
    this.improv = null;
    if (!this.closing) this.onlost?.();
  }

  byte(b) {
    const q = this.buf;
    const packet = q.length >= 6 && HEAD.every((h, i) => q[i] === h);
    if (!packet && b === 10) {
      this.line(dec.decode(new Uint8Array(q)).trimEnd());
      this.buf = [];
      return;
    }
    q.push(b);
    if (packet && q.length >= 9 && q.length === 10 + q[8]) {
      this.packet(q[7], q.slice(9, -1));
      this.buf = [];
    } else if (q.length > 20000) this.buf = [];
  }

  line(text) {
    if (!text) return;
    if (!text.startsWith('RPC ')) {
      this.log.push(text);
      if (this.log.length > 400) this.log.shift();
      return;
    }
    let r;
    try {
      r = JSON.parse(text.slice(4));
    } catch (e) {
      return; // cut short by a restart
    }
    const c = this.calls.get(r.id);
    this.calls.delete(r.id);
    if (r.ok) c?.resolve(r.r);
    else c?.reject(new BoardError(r.code, r.text));
  }

  async call(m, a = {}, ms = 4000) {
    if (this.closed) throw new BoardError('LOST');
    const id = ++this.id;
    const answer = new Promise((resolve, reject) => {
      this.calls.set(id, { resolve, reject });
      setTimeout(() => this.calls.delete(id) && reject(new BoardError('SILENT')), ms);
    });
    answer.catch(() => {});
    await this.writer.write(enc.encode(`\nRPC ${JSON.stringify({ id, m, a })}\n`));
    return answer;
  }

  // What runs on the board: system.info, or null when it is not Rockerstep. Opening the port restarts
  // some boards, and a first start prepares the flash: keep asking.
  async hello(seconds) {
    const end = Date.now() + seconds * 1000, half = Date.now() + 3000;
    let released = false;
    while (Date.now() < end) {
      if (!released && Date.now() > half) {
        released = true;
        await this.release();
      }
      try {
        return await this.call('system.info', {}, 700);
      } catch (e) {
        if (e.code !== 'SILENT') throw e;
      }
    }
    return null;
  }

  // The two control lines of the port are wired to reset and boot. After a change of speed they can come
  // back in the position that holds the board in reset. Letting go of both starts it (or restarts it).
  release() {
    return this.port.setSignals({ dataTerminalReady: false, requestToSend: false }).catch(() => {});
  }

  // ---------- WiFi, with Improv
  packet(type, d) {
    const w = this.improv;
    if (!w) return;
    if (type === 2 && d[0]) {
      this.improv = null;
      w.reject(new BoardError(d[0] === 3 ? 'WIFI' : 'IMPROV'));
    } else if (type === 4) {
      const strings = [];
      for (let i = 2; i < d.length; i += 1 + d[i]) strings.push(dec.decode(new Uint8Array(d.slice(i + 1, i + 1 + d[i]))));
      w.result(strings);
    }
  }
  async command(cmd, data, ms, onResult) {
    const p = [...HEAD, 1, 3, data.length + 2, cmd, data.length, ...data];
    p.push(p.reduce((a, b) => (a + b) & 255, 0), 10);
    const answer = new Promise((resolve, reject) => {
      const w = { reject, result: (s) => onResult(s, (v) => ((this.improv = null), resolve(v))) };
      this.improv = w;
      setTimeout(() => {
        if (this.improv !== w) return;
        this.improv = null;
        reject(new BoardError('SILENT'));
      }, ms);
    });
    answer.catch(() => {});
    await this.writer.write(new Uint8Array(p));
    return answer;
  }
  async networks() {
    const found = new Map();
    await this.command(4, [], 18000, (s, done) => {
      if (!s.length) return done();
      const [ssid, rssi, secure] = s;
      if (ssid && !(found.get(ssid)?.rssi > +rssi)) found.set(ssid, { ssid, rssi: +rssi, secure: secure === 'YES' });
    });
    return [...found.values()].sort((a, b) => b.rssi - a.rssi);
  }
  // Resolves to the address of the telescope's page.
  join(ssid, pass) {
    const s = enc.encode(ssid), p = enc.encode(pass);
    return this.command(1, [s.length, ...s, p.length, ...p], 45000, (r, done) => done(r[0]));
  }

  // ---------- installing
  // step(name, share 0..1): 'start', 'erase', 'write'. erase: false, true, or 'sure'. With true, a board
  // that turns out to hold Rockerstep is left alone (KEEP): its settings would be lost.
  async install(files, erase, step) {
    const { ESPLoader, Transport } = await loadTools();
    await this.close();
    const transport = new Transport(this.port);
    const say = (t) => this.log.push(String(t).trimEnd());
    const loader = new ESPLoader({ transport, baudrate: 460800, terminal: { clean() {}, writeLine: say, write: say } });
    step('start', 0);
    try {
      try {
        await loader.main();
      } catch (e) {
        throw new BoardError('BOOT', e.message);
      }
      if (loader.chip.CHIP_NAME !== 'ESP32') throw new BoardError('CHIP', loader.chip.CHIP_NAME);
      const size = ((await loader.readFlashId()) >> 16) & 255;
      if (size < 0x18) throw new BoardError('FLASH', `${2 ** (size - 20)} MB`);
      if (erase === true) {
        // The description of the app in the first slot: a magic number, the version, the project name.
        const d = await loader.readFlash(0x20020, 80), text = (from) => dec.decode(d.subarray(from, from + 32)).split('\0')[0];
        if (d[0] === 0x32 && d[1] === 0x54 && d[2] === 0xcd && d[3] === 0xab && text(48) === 'rockerstep') throw new BoardError('KEEP', text(16));
      }
      if (erase) {
        step('erase', 0);
        await loader.eraseFlash();
      }
      const total = files.reduce((a, f) => a + f.data.length, 0);
      const before = files.map((_, i) => files.slice(0, i).reduce((a, f) => a + f.data.length, 0));
      step('write', 0);
      await loader.writeFlash({
        fileArray: files, flashSize: 'keep', flashMode: 'keep', flashFreq: 'keep', eraseAll: false, compress: true,
        reportProgress: (i, done, all) => step('write', (before[i] + (done / all) * files[i].data.length) / total),
      });
    } catch (e) {
      throw e instanceof BoardError ? e : new BoardError('WRITE', e.message);
    } finally {
      await transport.setRTS(true).catch(() => {});
      await sleep(100);
      await loader.after().catch(() => {});
      await transport.disconnect().catch(() => {});
    }
    await sleep(150);
    await this.open();
    await this.release();
  }
}

export async function firmware() {
  const base = new URL('firmware/manifest.json', location.href);
  const get = async (u) => {
    const r = await fetch(u);
    if (!r.ok) throw new BoardError('DOWNLOAD', `${u.pathname}: HTTP ${r.status}`);
    return r;
  };
  const m = await (await get(base)).json();
  return {
    version: m.version,
    files: () => Promise.all(m.builds[0].parts.map(async (p) => ({ address: p.offset, data: new Uint8Array(await (await get(new URL(p.path, base))).arrayBuffer()) }))),
  };
}
