// Helpers for the end-to-end tests: start the simulator (or use an already-running firmware), talk to it
// over HTTP, WebSocket, raw TCP and UDP. Node >= 22, no dependencies.
import { spawn } from 'node:child_process';
import dgram from 'node:dgram';
import fs from 'node:fs';
import net from 'node:net';
import path from 'node:path';
import { setTimeout as delay } from 'node:timers/promises';
import { fileURLToPath } from 'node:url';

export { delay };

const here = path.dirname(fileURLToPath(import.meta.url));
export const repoRoot = path.resolve(here, '..', '..');

// Slow targets (the firmware in QEMU) scale every wait: DOB_TIME_SCALE=10.
export const SCALE = Number(process.env.DOB_TIME_SCALE || 1) || 1;
export const t = (ms) => Math.round(ms * SCALE);

// DOB_TARGET=host:http=18080,alpaca=11111,lx200=4030,lx200b=9999 (ports may be omitted).
export function parseTarget(spec) {
  const i = spec.indexOf(':');
  const host = i < 0 ? spec : spec.slice(0, i);
  const ports = {};
  if (i >= 0) {
    for (const part of spec.slice(i + 1).split(',')) {
      const [k, v] = part.split('=');
      if (k && v) ports[k.trim()] = Number(v);
    }
  }
  return { host, ports };
}

export const external = Boolean(process.env.DOB_TARGET);

export async function freePort(kind = 'tcp') {
  if (kind === 'udp') {
    const s = dgram.createSocket('udp4');
    await new Promise((res) => s.bind(0, '127.0.0.1', res));
    const p = s.address().port;
    s.close();
    return p;
  }
  const srv = net.createServer();
  await new Promise((res) => srv.listen(0, '127.0.0.1', res));
  const p = srv.address().port;
  await new Promise((res) => srv.close(res));
  return p;
}

function findSim() {
  const candidates = [process.env.ROCKERSTEP_SIM, path.join(repoRoot, 'build', 'platform', 'sim', 'rockerstep-sim')];
  for (const c of candidates) if (c && fs.existsSync(c)) return c;
  throw new Error('rockerstep-sim not found: set ROCKERSTEP_SIM=/path/to/rockerstep-sim (or DOB_TARGET for a running firmware)');
}

// Starts rockerstep-sim on free ports (or returns the external target). Options: maxClients, dns.
export async function startTarget(opts = {}) {
  if (external && !opts.forceSim) {
    const { host, ports } = parseTarget(process.env.DOB_TARGET);
    return { host, ports, external: true, log: () => '', stop: async () => {} };
  }
  const ports = {
    http: await freePort(),
    alpaca: await freePort(),
    lx200: await freePort(),
    lx200b: await freePort(),
    discovery: await freePort('udp'),
  };
  const args = ['--bind-local', '--seed', '7', '--http', ports.http, '--alpaca', ports.alpaca, '--lx200', ports.lx200,
    '--lx200b', ports.lx200b, '--discovery', ports.discovery];
  if (opts.maxClients) args.push('--max-clients', opts.maxClients);
  if (opts.dns) {
    ports.dns = await freePort('udp');
    args.push('--dns', ports.dns, '--captive-ip', opts.dns);
  }
  const proc = spawn(findSim(), args.map(String), { cwd: repoRoot, stdio: ['ignore', 'pipe', 'pipe'] });
  let out = '';
  proc.stdout.on('data', (d) => { out += d; });
  proc.stderr.on('data', (d) => { out += d; });
  const deadline = Date.now() + 15000;
  while (!out.includes(' ready: ')) {
    if (proc.exitCode !== null) throw new Error(`rockerstep-sim exited: ${out}`);
    if (Date.now() > deadline) throw new Error(`rockerstep-sim did not start: ${out}`);
    await delay(20);
  }
  return {
    host: '127.0.0.1', ports, external: false, proc,
    log: () => out,
    stop: async () => {
      if (proc.exitCode !== null) return;
      proc.kill('SIGTERM');
      await Promise.race([new Promise((res) => proc.once('exit', res)), delay(5000)]);
      if (proc.exitCode === null) proc.kill('SIGKILL');
    },
  };
}

// Polls fn() until it returns a truthy value; throws after timeoutMs (already scaled by the caller).
export async function waitFor(what, fn, timeoutMs, everyMs = 100) {
  const end = Date.now() + timeoutMs;
  let last;
  while (Date.now() < end) {
    last = await fn();
    if (last) return last;
    await delay(everyMs);
  }
  throw new Error(`timed out waiting for ${what} (last: ${JSON.stringify(last)})`);
}

// ---------------------------------------------------------------- HTTP over a raw socket

export function parseHttp(buf) {
  const s = buf.toString('latin1');
  const end = s.indexOf('\r\n\r\n');
  if (end < 0) return null;
  const lines = s.slice(0, end).split('\r\n');
  const status = Number(lines[0].split(' ')[1]);
  const headers = {};
  for (const l of lines.slice(1)) {
    const c = l.indexOf(':');
    headers[l.slice(0, c).toLowerCase()] = l.slice(c + 1).trim();
  }
  return { status, headers, head: s.slice(0, end), body: buf.subarray(end + 4) };
}

// Sends raw bytes and collects the reply until `until(buffer)` or the connection closes.
export function rawExchange(host, port, data, { until = () => false, timeout = t(10000), pauseAfterMs } = {}) {
  return new Promise((resolve, reject) => {
    const chunks = [];
    const sock = net.connect(port, host);
    let done = false;
    const finish = (err) => {
      if (done) return;
      done = true;
      clearTimeout(timer);
      sock.destroy();
      if (err) reject(err);
      else resolve(Buffer.concat(chunks));
    };
    const timer = setTimeout(() => finish(), timeout);
    sock.on('connect', () => sock.write(data));
    sock.on('data', (d) => {
      chunks.push(d);
      if (until(Buffer.concat(chunks))) finish();
    });
    sock.on('end', () => finish());
    sock.on('close', () => finish());
    sock.on('error', (e) => (e.code === 'ECONNRESET' ? finish() : finish(e)));
    if (pauseAfterMs) setTimeout(() => sock.pause(), pauseAfterMs);
  });
}

export async function httpGet(host, port, pathAndQuery, headers = {}) {
  const extra = Object.entries(headers).map(([k, v]) => `${k}: ${v}\r\n`).join('');
  const hasHost = Object.keys(headers).some((k) => k.toLowerCase() === 'host');
  const hostLine = hasHost ? '' : `Host: ${host}:${port}\r\n`;
  const req = `GET ${pathAndQuery} HTTP/1.1\r\n${hostLine}${extra}Connection: close\r\n\r\n`;
  const buf = await rawExchange(host, port, req);
  const r = parseHttp(buf);
  if (!r) throw new Error(`no HTTP reply for ${pathAndQuery}: ${buf.toString('latin1').slice(0, 200)}`);
  return r;
}

// ---------------------------------------------------------------- WebSocket JSON-RPC

export class Rpc {
  static async open(host, port) {
    const ws = new WebSocket(`ws://${host}:${port}/ws`);
    const rpc = new Rpc(ws);
    await new Promise((resolve, reject) => {
      ws.addEventListener('open', resolve, { once: true });
      ws.addEventListener('error', () => reject(new Error('WebSocket connection failed')), { once: true });
    });
    await waitFor('hello and first state', () => rpc.hello && rpc.lastState, t(5000), 10);
    return rpc;
  }

  constructor(ws) {
    this.ws = ws;
    this.nextId = 1;
    this.pending = new Map();
    this.hello = null;
    this.first = null;      // first message received
    this.lastState = null;
    this.stateCount = 0;
    this.stateWaiters = [];
    this.closed = false;
    ws.addEventListener('message', (e) => {
      const m = JSON.parse(e.data);
      if (!this.first) this.first = m;
      if (m.t === 'hello') this.hello = m;
      else if (m.t === 'state') {
        this.lastState = m;
        this.stateCount++;
        const w = this.stateWaiters;
        this.stateWaiters = [];
        for (const f of w) f(m);
      } else if (m.t === 'res') {
        const p = this.pending.get(m.id);
        if (p) {
          this.pending.delete(m.id);
          clearTimeout(p.timer);
          p.resolve(m);
        }
      }
    });
    ws.addEventListener('close', () => {
      this.closed = true;
      for (const p of this.pending.values()) p.reject(new Error('WebSocket closed'));
      this.pending.clear();
    });
  }

  call(m, a = {}, timeoutMs = t(20000)) {
    const id = this.nextId++;
    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => {
        this.pending.delete(id);
        reject(new Error(`RPC ${m} timed out`));
      }, timeoutMs);
      this.pending.set(id, { resolve, reject, timer });
      this.ws.send(JSON.stringify({ id, m, a }));
    });
  }

  async ok(m, a = {}) {
    const r = await this.call(m, a);
    if (!r.ok) throw new Error(`RPC ${m} failed: ${r.code} ${r.text}`);
    return r.r;
  }

  nextState() {
    return new Promise((resolve) => this.stateWaiters.push(resolve));
  }

  async freshState() {
    await this.nextState();
    return this.nextState();
  }

  close() {
    this.ws.close();
  }
}

// ---------------------------------------------------------------- LX200 / Basic Encoder over TCP

export class Line {
  static async open(host, port) {
    const l = new Line();
    await new Promise((resolve, reject) => {
      l.sock = net.connect(port, host, resolve);
      l.sock.once('error', reject);
    });
    l.sock.on('data', (d) => { l.buf += d.toString('latin1'); });
    l.sock.on('close', () => { l.closed = true; });
    l.sock.on('error', () => {});
    return l;
  }

  constructor() {
    this.buf = '';
    this.closed = false;
  }

  // Sends `cmd` and waits until `n` bytes or a reply matching `re` have arrived; returns them.
  async ask(cmd, { re, n, timeout = t(5000) } = {}) {
    this.buf = '';
    this.sock.write(Buffer.from(cmd, 'latin1'));
    const done = () => (re ? re.test(this.buf) : this.buf.length >= (n ?? 1)) || this.closed;
    await waitFor(`reply to ${JSON.stringify(cmd)}`, done, timeout, 5);
    return this.buf;
  }

  close() {
    this.sock.destroy();
  }
}

// ---------------------------------------------------------------- Alpaca

let alpacaTxn = 1000;
export async function alpaca(host, port, method, member, params = {}) {
  const txn = ++alpacaTxn;
  const all = { ClientID: '42', ClientTransactionID: String(txn), ...params };
  const enc = new URLSearchParams(all).toString();
  const url = `http://${host}:${port}/api/v1/telescope/0/${member}`;
  const res = method === 'GET'
    ? await fetch(`${url}?${enc}`)
    : await fetch(url, { method: 'PUT', body: enc, headers: { 'Content-Type': 'application/x-www-form-urlencoded' } });
  const text = await res.text();
  if (res.status !== 200) return { http: res.status, text };
  const j = JSON.parse(text);
  if (j.ClientTransactionID !== txn) throw new Error(`ClientTransactionID ${j.ClientTransactionID} != ${txn}`);
  return j;
}

// ---------------------------------------------------------------- sky helpers

// Low-precision horizon coordinates (no precession: good to ~0.5 deg, enough to pick stars that are up).
export function altAz(raDeg, decDeg, latDeg, lonDeg, ms) {
  const d2r = Math.PI / 180;
  const days = ms / 86400000 + 2440587.5 - 2451545.0;
  const gmst = 280.46061837 + 360.98564736629 * days;
  const ha = ((gmst + lonDeg - raDeg) % 360) * d2r;
  const dec = decDeg * d2r, lat = latDeg * d2r;
  const sinAlt = Math.sin(dec) * Math.sin(lat) + Math.cos(dec) * Math.cos(lat) * Math.cos(ha);
  const alt = Math.asin(sinAlt);
  const y = -Math.sin(ha) * Math.cos(dec);
  const x = Math.sin(dec) * Math.cos(lat) - Math.cos(dec) * Math.sin(lat) * Math.cos(ha);
  return { alt: alt / d2r, az: ((Math.atan2(y, x) / d2r) + 360) % 360 };
}

// Low-precision Sun position (degrees, ~0.01 deg): the firmware refuses GoTos within 15 deg of the Sun
// while it is up, so tests that run in daytime pick their targets away from it.
export function sunRaDec(ms) {
  const d2r = Math.PI / 180;
  const n = ms / 86400000 + 2440587.5 - 2451545.0;
  const L = 280.460 + 0.9856474 * n, g = (357.528 + 0.9856003 * n) * d2r;
  const lam = (L + 1.915 * Math.sin(g) + 0.020 * Math.sin(2 * g)) * d2r, eps = 23.439 * d2r;
  const ra = (Math.atan2(Math.cos(eps) * Math.sin(lam), Math.cos(lam)) / d2r + 360) % 360;
  return { ra, dec: Math.asin(Math.sin(eps) * Math.sin(lam)) / d2r };
}

export function separation(ra1, dec1, ra2, dec2) {
  const d2r = Math.PI / 180;
  const c = Math.sin(dec1 * d2r) * Math.sin(dec2 * d2r) +
    Math.cos(dec1 * d2r) * Math.cos(dec2 * d2r) * Math.cos((ra1 - ra2) * d2r);
  return Math.acos(Math.min(1, Math.max(-1, c))) / d2r;
}

// Bright named stars from the served catalogue, with their altitude now.
export function brightStars(catalog, site, ms, maxMag = 2.2) {
  const f = catalog.fields;
  const iRa = f.indexOf('ra'), iDec = f.indexOf('dec'), iMag = f.indexOf('mag'), iName = f.indexOf('name');
  const out = [];
  for (const row of catalog.rows) {
    if (row[iMag] > maxMag || !row[iName]) continue;
    const h = altAz(row[iRa], row[iDec], site.lat, site.lon, ms);
    out.push({ name: row[iName], ra: row[iRa], dec: row[iDec], alt: h.alt, az: h.az });
  }
  return out;
}

export function hms(hours) {
  let s = Math.round(((hours % 24) + 24) % 24 * 3600) % 86400;
  const h = Math.floor(s / 3600), m = Math.floor(s / 60) % 60;
  s %= 60;
  return `${String(h).padStart(2, '0')}:${String(m).padStart(2, '0')}:${String(s).padStart(2, '0')}`;
}

export function dms(deg) {
  const sign = deg < 0 ? '-' : '+';
  let s = Math.round(Math.abs(deg) * 3600);
  const d = Math.floor(s / 3600), m = Math.floor(s / 60) % 60;
  s %= 60;
  return `${sign}${String(d).padStart(2, '0')}*${String(m).padStart(2, '0')}:${String(s).padStart(2, '0')}`;
}

export function parseHms(s) {
  const [h, m, sec] = s.replace('#', '').split(':').map(Number);
  return h + m / 60 + sec / 3600;
}

export function parseDms(s) {
  const m = /^([+-])(\d+)[*:\xdf](\d+):(\d+)/.exec(s);
  if (!m) return NaN;
  const v = Number(m[2]) + Number(m[3]) / 60 + Number(m[4]) / 3600;
  return m[1] === '-' ? -v : v;
}
