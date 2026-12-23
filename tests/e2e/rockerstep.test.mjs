// End-to-end tests over real sockets: web server, WebSocket RPC, LX200, Basic Encoder, Alpaca, discovery,
// DNS, client limits, backup/restore and firmware upload.
//
//   ROCKERSTEP_SIM=/path/to/rockerstep-sim node --test tests/e2e/
//   DOB_TARGET=127.0.0.1:http=18080,alpaca=11111,lx200=4030,lx200b=9999 DOB_TIME_SCALE=10 node --test tests/e2e/
//
// With DOB_TARGET the tests use an already-running firmware (e.g. the ESP32 image in QEMU) instead of
// starting the simulator; tests whose port is not given are skipped, and so are UDP discovery and DNS.
// The tests do not assume a fresh boot. DOB_MAX_CLIENTS (default 10) is the target's client limit.
// A settings restore and a successful firmware update restart a real target; DOB_ALLOW_RESTART=0 skips
// the parts that would (the tests then wait up to 2 minutes, scaled, for the target to come back).
import assert from 'node:assert/strict';
import dgram from 'node:dgram';
import net from 'node:net';
import { after, before, test } from 'node:test';
import zlib from 'node:zlib';

import * as L from './lib.mjs';

const { t, delay } = L;

let T;          // target: { host, ports, external }
let rpc;        // main WebSocket client
let catalog;    // /cat/stars.json
let goal;       // the GoTo target of the alignment test

const has = (p) => Boolean(T && T.ports[p]);
const allowRestart = () => !T.external || process.env.DOB_ALLOW_RESTART !== '0';

async function openRpc() {
  rpc = await L.Rpc.open(T.host, T.ports.http);
  await rpc.ok('time.set', { utcMs: Date.now(), tzMin: -new Date().getTimezoneOffset() });
  return rpc;
}

async function mountState() {
  return (await rpc.freshState()).mount;
}

// After a restore or a firmware update a real board restarts: wait until it answers again.
async function waitBack() {
  if (!T.external) return;
  await delay(t(3000));
  await L.waitFor('the target to answer again', async () => {
    try {
      return (await L.httpGet(T.host, T.ports.http, '/')).status === 200;
    } catch {
      return false;
    }
  }, t(120000), 500);
  rpc?.close();
  await openRpc();
}

before(async () => {
  T = await L.startTarget();
  if (has('http')) await openRpc();
});

after(async () => {
  rpc?.close();
  await T?.stop();
});

// ---------------------------------------------------------------- HTTP

test('HTTP: static files with gzip, ETag and 304, HEAD, catalogues, 404', { timeout: t(30000) }, async (ctx) => {
  if (!has('http')) return ctx.skip('no http port');
  const r = await L.httpGet(T.host, T.ports.http, '/');
  assert.equal(r.status, 200);
  assert.match(r.headers['content-type'], /^text\/html/);
  const etag = r.headers.etag;
  assert.match(etag, /^"[^"]+"$/);
  const html = r.headers['content-encoding'] === 'gzip' ? zlib.gunzipSync(r.body).toString() : r.body.toString();
  assert.match(html, /<html/i);
  assert.equal(Number(r.headers['content-length']), r.body.length);

  const r304 = await L.httpGet(T.host, T.ports.http, '/index.html', { 'If-None-Match': etag });
  assert.equal(r304.status, 304);
  assert.equal(r304.body.length, 0);

  const head = L.parseHttp(await L.rawExchange(T.host, T.ports.http,
    'HEAD / HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n'));
  assert.equal(head.status, 200);
  assert.equal(Number(head.headers['content-length']), r.body.length);
  assert.equal(head.body.length, 0);

  const cat = await L.httpGet(T.host, T.ports.http, '/cat/stars.json');
  assert.equal(cat.status, 200);
  assert.equal(cat.headers['content-encoding'], 'gzip');
  catalog = JSON.parse(zlib.gunzipSync(cat.body).toString());
  assert.ok(catalog.rows.length > 5000, `stars: ${catalog.rows.length}`);
  for (const name of ['dso.json', 'lines.json', 'dso_alias.json']) {
    const c = await L.httpGet(T.host, T.ports.http, `/cat/${name}`);
    assert.equal(c.status, 200, name);
    JSON.parse(zlib.gunzipSync(c.body).toString());
  }

  // Two requests in one packet on a keep-alive connection, then a 404. (The Host is one the telescope
  // knows as its own: behind port forwarding its own address differs, and during the first setup a
  // foreign host is redirected to the portal.)
  const both = await L.rawExchange(T.host, T.ports.http,
    'GET /api/log.txt HTTP/1.1\r\nHost: rockerstep.local\r\n\r\n' +
    'GET /no-such-file HTTP/1.1\r\nHost: rockerstep.local\r\nConnection: close\r\n\r\n');
  const text = both.toString('latin1');
  assert.match(text, /^HTTP\/1\.1 200 OK/);
  assert.match(text, /HTTP\/1\.1 404 Not Found/);
});

test('HTTP: captive-portal probes during first setup, then the normal answers', { timeout: t(30000) }, async (ctx) => {
  if (!has('http')) return ctx.skip('no http port');
  const before = (await rpc.ok('settings.get')).setupDone;
  try {
    await rpc.ok('settings.set', { setupDone: false });
    const probes = [['/generate_204', 'connectivitycheck.gstatic.com'], ['/hotspot-detect.html', 'captive.apple.com'],
      ['/connecttest.txt', 'www.msftconnecttest.com'], ['/some/page', 'www.example.com']];
    for (const [p, host] of probes) {
      const r = await L.httpGet(T.host, T.ports.http, p, { Host: host });
      assert.equal(r.status, 302, p);
      assert.match(r.headers.location, /^http:\/\/[0-9.]+(:\d+)?\/$/);
    }
    await rpc.ok('settings.set', { setupDone: true });
    const g = await L.httpGet(T.host, T.ports.http, '/generate_204', { Host: 'connectivitycheck.gstatic.com' });
    assert.equal(g.status, 204);
    const a = await L.httpGet(T.host, T.ports.http, '/hotspot-detect.html', { Host: 'captive.apple.com' });
    assert.equal(a.status, 200);
    assert.match(a.body.toString(), /Success/);
    const m = await L.httpGet(T.host, T.ports.http, '/connecttest.txt', { Host: 'www.msftconnecttest.com' });
    assert.equal(m.body.toString(), 'Microsoft Connect Test');
  } finally {
    await rpc.ok('settings.set', { setupDone: before });
  }
});

// ---------------------------------------------------------------- WebSocket

test('WebSocket: hello, state messages about 10 times a second, RPC replies', { timeout: t(30000) }, async (ctx) => {
  if (!has('http')) return ctx.skip('no http port');
  const c = await L.Rpc.open(T.host, T.ports.http);
  try {
    assert.equal(c.first.t, 'hello');
    assert.equal(c.hello.fw, '0.2.1');
    assert.equal(typeof c.hello.sim, 'boolean');
    const n0 = c.stateCount;
    await delay(2000);
    const perS = (c.stateCount - n0) / 2;
    ctx.diagnostic(`state messages: ${perS}/s`);
    if (T.external) assert.ok(perS >= 2, `${perS}/s`);
    else assert.ok(perS >= 8 && perS <= 12, `${perS}/s`);
    const st = c.lastState;
    assert.equal(st.t, 'state');
    for (const k of ['mount', 'align', 'env', 'power', 'alerts', 'sys']) assert.ok(k in st, k);
    assert.equal(st.mount.axes.length, 2);

    await c.ok('time.set', { utcMs: Date.now(), tzMin: 120 });
    const leds = await c.ok('sim.leds');
    assert.ok(Array.isArray(leds) && leds.length >= 64, `sim.leds: ${leds.length}`);
    const s = await c.ok('settings.get');
    assert.equal(typeof s.site.lat, 'number');
    assert.equal(s.wifi.apPass === '' || s.wifi.apPass === '********', true);
    const bad = await c.call('no.such.method');
    assert.equal(bad.ok, false);
    assert.equal(bad.code, 'UNKNOWN_METHOD');
    const badArgs = await c.call('mount.speed', { index: 9 });
    assert.equal(badArgs.code, 'BAD_PARAM');
    assert.equal(typeof badArgs.text, 'string');
    // Not JSON: an error reply with a null id.
    const got = new Promise((res) => c.ws.addEventListener('message', (e) => {
      const m = JSON.parse(e.data);
      if (m.t === 'res' && m.id === null) res(m);
    }));
    c.ws.send('this is not json');
    const m = await got;
    assert.equal(m.ok, false);
    assert.equal(m.code, 'BAD_PARAM');
  } finally {
    c.close();
  }
});

test('WebSocket: two-star alignment (pushTo, capture, add), GoTo, arrival', { timeout: t(600000) }, async (ctx) => {
  if (!has('http')) return ctx.skip('no http port');
  if (!catalog) {
    const c = await L.httpGet(T.host, T.ports.http, '/cat/stars.json');
    catalog = JSON.parse(zlib.gunzipSync(c.body).toString());
  }
  await rpc.ok('time.set', { utcMs: Date.now(), tzMin: -new Date().getTimezoneOffset() });
  await rpc.ok('mount.stop');
  await rpc.ok('mount.unpark');
  await rpc.ok('mount.drives', { on: true });
  await rpc.ok('align.clear');
  // Encoder zero, like the setup wizard: tell each axis where it points now.
  const s0 = await rpc.ok('sim.state');
  await rpc.ok('wizard.setZero', { axis: 0, angle: s0.axes[0].angle });
  await rpc.ok('wizard.setZero', { axis: 1, angle: s0.axes[1].angle });
  const site = (await rpc.ok('settings.get')).site;

  // Two bright stars well apart, and a third object to go to, all comfortably up right now (and far from
  // the Sun, which the firmware avoids in daytime).
  const now = Date.now();
  const sun = L.sunRaDec(now);
  const up = L.brightStars(catalog, site, now)
    .filter((s) => s.alt > 25 && s.alt < 70 && L.separation(s.ra, s.dec, sun.ra, sun.dec) > 35);
  assert.ok(up.length >= 3, `bright stars up: ${up.length}`);
  const s1 = up[0];
  const s2 = up.find((s) => { const d = L.separation(s.ra, s.dec, s1.ra, s1.dec); return d > 40 && d < 140; });
  assert.ok(s2, 'second star');
  goal = up.find((s) => s !== s1 && s !== s2 && L.separation(s.ra, s.dec, s1.ra, s1.dec) > 15 &&
    L.separation(s.ra, s.dec, s2.ra, s2.dec) > 15) ?? up.find((s) => s !== s1 && s !== s2);
  ctx.diagnostic(`align on ${s1.name} and ${s2.name}, then go to ${goal.name}`);

  const captures = [];
  for (const star of [s1, s2]) {
    await rpc.ok('sim.pushTo', { ra: star.ra, dec: star.dec });
    await L.waitFor(`the hand to reach ${star.name}`, async () => (await rpc.ok('sim.state')).hand === 'idle',
      t(90000), 200);
    // Centred: capture at once (the scope does not track yet, so the star drifts away from now on).
    captures.push(await rpc.ok('align.capture'));
    const err = (await rpc.ok('sim.state', { ra: star.ra, dec: star.dec })).error;
    assert.ok(err < (T.external ? 10 : 3), `pushed onto ${star.name}: ${err}'`);
    await delay(t(3000));  // let go; the drives take over again
  }
  assert.ok(Math.abs(captures[0].mAz - captures[1].mAz) > 1 || Math.abs(captures[0].mAlt - captures[1].mAlt) > 1);
  await rpc.ok('align.add', { capture: captures[0].id, ra: s1.ra, dec: s1.dec, name: s1.name });
  const st = await rpc.ok('align.add', { capture: captures[1].id, ra: s2.ra, dec: s2.dec, name: s2.name });
  assert.equal(st.aligned, true);
  assert.equal(st.points, 2);
  ctx.diagnostic(`2-star alignment rms ${st.rms.toFixed(1)}'`);

  await rpc.ok('mount.goto', { ra: goal.ra, dec: goal.dec, name: goal.name });
  const m1 = await mountState();
  assert.equal(m1.state, 'slewing');
  assert.equal(m1.target.name, goal.name);
  const t0 = Date.now();
  await L.waitFor('tracking', async () => (await mountState()).state === 'tracking', t(180000), 100);
  ctx.diagnostic(`GoTo took ${((Date.now() - t0) / 1000).toFixed(1)} s`);
  await delay(t(3000));
  const e1 = (await rpc.ok('sim.state', { ra: goal.ra, dec: goal.dec })).error;
  await delay(t(5000));
  const e2 = (await rpc.ok('sim.state', { ra: goal.ra, dec: goal.dec })).error;
  ctx.diagnostic(`true pointing error on ${goal.name}: ${e1.toFixed(1)}' then ${e2.toFixed(1)}' 5 s later`);
  // Two stars cannot solve the simulated mount's 0.35 deg altitude index error; tracking holds the position.
  assert.ok(e1 < 60, `error ${e1}'`);
  assert.ok(Math.abs(e2 - e1) < 3, `drift ${e1} -> ${e2}`);
  const ms = await mountState();
  assert.equal(ms.tracking, true);
  assert.ok(ms.target.dist < 0.1, `target distance ${ms.target.dist} deg`);
});

test('WebSocket: joystick deadman, held joystick, a closed socket stops a jog', { timeout: t(120000) }, async (ctx) => {
  if (!has('http')) return ctx.skip('no http port');
  await rpc.ok('mount.unpark');
  await rpc.ok('mount.speed', { index: 2 });  // 1 deg/s
  const a0 = (await rpc.ok('sim.state')).axes[0].angle;
  await rpc.ok('mount.jog', { az: 1, alt: 0 });
  await L.waitFor('jogging', async () => (await mountState()).state === 'jogging', t(2000), 0);
  // No more jog messages: the deadman stops it.
  await L.waitFor('the deadman stop', async () => (await mountState()).state !== 'jogging', t(3000), 0);
  const a1 = (await rpc.ok('sim.state')).axes[0].angle;
  ctx.diagnostic(`one jog message moved the azimuth ${(a1 - a0).toFixed(2)} deg`);
  assert.ok(a1 - a0 > 0.1 && a1 - a0 < 2, `moved ${a1 - a0}`);

  // Held: a jog message every 100 ms keeps it moving.
  const end = Date.now() + 1500;
  while (Date.now() < end) {
    await rpc.ok('mount.jog', { az: 0, alt: 1 });
    await delay(100);
  }
  assert.equal((await mountState()).state, 'jogging');
  await rpc.ok('mount.jog', { az: 0, alt: 0 });
  await L.waitFor('stop', async () => (await mountState()).state !== 'jogging', t(3000), 0);

  // A second client jogs, then its socket closes: the jog stops at once (well before the 450 ms deadman).
  await rpc.ok('mount.speed', { index: 1 });
  const c2 = await L.Rpc.open(T.host, T.ports.http);
  await c2.ok('mount.jog', { az: -1, alt: 0 });
  await L.waitFor('jogging', async () => (await mountState()).state === 'jogging', t(2000), 0);
  const tClose = Date.now();
  c2.close();
  await L.waitFor('the jog to stop', async () => (await rpc.nextState()).mount.state !== 'jogging', t(3000), 0);
  const dt = Date.now() - tClose;
  ctx.diagnostic(`jog stopped ${dt} ms after the socket closed`);
  if (!T.external) assert.ok(dt < 400, `${dt} ms`);
  await rpc.ok('mount.speed', { index: 2 });
});

// ---------------------------------------------------------------- LX200 and Basic Encoder

test('LX200: identification, position, GoTo, slewing flag, moves, disconnect', { timeout: t(300000) }, async (ctx) => {
  if (!has('lx200') || !has('http')) return ctx.skip('no lx200 port');
  const l = await L.Line.open(T.host, T.ports.lx200);
  try {
    assert.equal(await l.ask('\x06', { n: 1 }), 'A');
    assert.equal(await l.ask(':GVP#', { re: /#$/ }), 'Rockerstep#');
    assert.equal(await l.ask(':GVN#', { re: /#$/ }), '0.2.1#');
    const ra = await l.ask('#:GR#', { re: /#$/ });
    const dec = await l.ask(':GD#', { re: /#$/ });
    assert.match(ra, /^\d\d:\d\d:\d\d#$/);
    assert.match(dec, /^[+-]\d\d\*\d\d:\d\d#$/);
    assert.match(await l.ask(':GG#', { re: /#$/ }), /^[+-]\d\d(\.\d)?#$/);
    assert.match(await l.ask(':Gt#', { re: /#$/ }), /^[+-]\d\d\*\d\d#$/);
    assert.match(await l.ask(':Gg#', { re: /#$/ }), /^[+-]\d\d\d\*\d\d#$/);
    // GoTo a point 20 minutes of RA west of where the scope points (it is aligned by now).
    const raH = L.parseHms(ra) - 0.33, decD = L.parseDms(dec);
    assert.equal(await l.ask(`:Sr ${L.hms(raH)}#`, { n: 1 }), '1');
    assert.equal(await l.ask(`:Sd ${L.dms(decD)}#`, { n: 1 }), '1');
    assert.equal(await l.ask(':MS#', { n: 1 }), '0');
    let sawSlewing = false;
    await L.waitFor('the slew to end', async () => {
      const d = await l.ask(':D#', { re: /#$/ });
      if (d === '\x7f#') sawSlewing = true;
      return d === '#';
    }, t(120000), 100);
    assert.ok(sawSlewing, ':D# never reported slewing');
    await delay(t(3000));
    const ra2 = L.parseHms(await l.ask(':GR#', { re: /#$/ })), dec2 = L.parseDms(await l.ask(':GD#', { re: /#$/ }));
    const off = L.separation(ra2 * 15, dec2, raH * 15, decD) * 60;
    ctx.diagnostic(`LX200 GoTo: reported position ${off.toFixed(2)}' from the target`);
    assert.ok(off < 3, `${off}'`);
    assert.match(await l.ask(':GW#', { re: /#$/ }), /^AT[0-3]#$/);
    // Moves at centring speed, stopped by direction.
    await l.ask(':RC#:Mw#', { n: 0 });
    await L.waitFor('jogging', async () => (await mountState()).state === 'jogging', t(3000), 0);
    await l.ask(':Qw#', { n: 0 });
    await L.waitFor('stopped', async () => (await mountState()).state !== 'jogging', t(3000), 0);
  } finally {
    l.close();
  }
  // A client that starts a move and disappears: the move stops.
  const l2 = await L.Line.open(T.host, T.ports.lx200);
  await l2.ask(':RG#:Mn#', { n: 0 });
  await L.waitFor('jogging', async () => (await mountState()).state === 'jogging', t(3000), 0);
  l2.close();
  await L.waitFor('the move to stop', async () => (await mountState()).state !== 'jogging', t(3000), 0);
});

test('Basic Encoder over TCP: counts follow the scope', { timeout: t(120000) }, async (ctx) => {
  const port = T.ports.lx200b ?? T.ports.lx200;
  if (!port || !has('http')) return ctx.skip('no lx200 port');
  const l = await L.Line.open(T.host, port);
  try {
    const h = await l.ask('H', { re: /\r\n$/ });
    assert.match(h, /^\d{5}-\d{5}\r\n$/);
    const n = Number(h.slice(0, 5));
    assert.equal(await l.ask('V', { re: /\r$/ }), 'Rockerstep\r');
    await rpc.ok('mount.stop');
    await delay(t(500));
    const q0 = await l.ask('Q', { re: /\r$/ });
    assert.match(q0, /^\+\d{5}\t\+\d{5}\r$/);
    const a0 = (await rpc.ok('sim.state')).axes[0].angle;
    await rpc.ok('sim.push', { az: 2, alt: 0, ms: 2500 });  // 5 degrees by hand
    await L.waitFor('the push', async () => (await rpc.ok('sim.state')).hand === 'idle', t(20000), 100);
    await delay(t(1500));
    const q1 = await l.ask('Q', { re: /\r$/ });
    const a1 = (await rpc.ok('sim.state')).axes[0].angle;
    const d = ((Number(q1.slice(1, 6)) - Number(q0.slice(1, 6))) % n + n) % n;
    const why = `counts ${JSON.stringify(q0)} -> ${JSON.stringify(q1)}, ` +
      `true azimuth ${a0.toFixed(3)} -> ${a1.toFixed(3)} deg`;
    ctx.diagnostic(`azimuth counts moved ${d} of ${n} (expected ${(5 / 360 * n).toFixed(0)}); ${why}`);
    assert.ok(Math.abs(d - ((a1 - a0) / 360) * n) < 0.05 * (5 / 360) * n, `counts do not follow the scope: ${why}`);
    assert.ok(Math.abs(a1 - a0 - 5) < 0.5, `the hand did not push 5 degrees: ${why}`);
    assert.equal(await l.ask('xQ', { re: /\r$/ }).then((s) => s.length), 14);
  } finally {
    l.close();
  }
});

// ---------------------------------------------------------------- Alpaca

test('Alpaca: management API, properties, a slew, parameter rules, discovery', { timeout: t(300000) }, async (ctx) => {
  if (!has('alpaca')) return ctx.skip('no alpaca port');
  const base = `http://${T.host}:${T.ports.alpaca}`;
  const md = await (await fetch(`${base}/management/v1/configureddevices?ClientTransactionID=1`)).json();
  assert.equal(md.Value[0].DeviceType, 'Telescope');
  assert.equal(md.Value[0].DeviceNumber, 0);
  const av = await (await fetch(`${base}/management/apiversions`)).json();
  assert.deepEqual(av.Value, [1]);
  const setup = await fetch(`${base}/setup/v1/telescope/0/setup`);
  assert.match(await setup.text(), /href="http:\/\//);

  const A = (m, member, p) => L.alpaca(T.host, T.ports.alpaca, m, member, p);
  assert.equal((await A('PUT', 'connected', { Connected: 'true' })).ErrorNumber, 0);
  assert.equal((await A('GET', 'connected')).Value, true);
  assert.equal((await A('GET', 'interfaceversion')).Value, 3);
  assert.equal((await A('GET', 'alignmentmode')).Value, 0);
  assert.equal((await A('GET', 'canslewasync')).Value, true);
  const lst = (await A('GET', 'siderealtime')).Value;
  assert.ok(lst >= 0 && lst < 24);
  // Parameter names: case-sensitive in PUT bodies, case-insensitive in GET queries.
  const bad = await fetch(`${base}/api/v1/telescope/0/connected`, {
    method: 'PUT', body: 'connected=true', headers: { 'Content-Type': 'application/x-www-form-urlencoded' } });
  assert.equal(bad.status, 400);
  const lc = await (await fetch(`${base}/api/v1/telescope/0/name?clienttransactionid=77`)).json();
  assert.equal(lc.ClientTransactionID, 77);
  assert.equal((await fetch(`${base}/api/v1/telescope/0/nosuchthing`)).status, 404);

  if (has('http')) {
    // An RA/Dec slew a little east of the current position (the scope is aligned by now).
    await rpc.ok('mount.unpark');
    assert.equal((await A('PUT', 'tracking', { Tracking: 'true' })).ErrorNumber, 0);
    assert.equal((await A('GET', 'tracking')).Value, true);
    const ra = (await A('GET', 'rightascension')).Value, dec = (await A('GET', 'declination')).Value;
    const tra = (ra + 0.25) % 24;
    const r = await A('PUT', 'slewtocoordinatesasync', { RightAscension: String(tra), Declination: String(dec) });
    assert.equal(r.ErrorNumber, 0, r.ErrorMessage);
    assert.equal((await A('GET', 'slewing')).Value, true);
    await L.waitFor('the Alpaca slew', async () => (await A('GET', 'slewing')).Value === false, t(180000), 250);
    const ra2 = (await A('GET', 'rightascension')).Value, dec2 = (await A('GET', 'declination')).Value;
    const off = L.separation(ra2 * 15, dec2, tra * 15, dec) * 3600;
    ctx.diagnostic(`Alpaca slew: reported ${off.toFixed(1)}" from the target`);
    assert.ok(off < 10, `${off}"`);
    assert.ok(Math.abs((await A('GET', 'targetrightascension')).Value - tra) < 1e-6);
    const slew = (ra, de) => A('PUT', 'slewtocoordinatesasync', { RightAscension: `${ra}`, Declination: `${de}` });
    assert.equal((await slew(25, 0)).ErrorNumber, 0x401);
    assert.equal((await A('PUT', 'tracking', { Tracking: 'false' })).ErrorNumber, 0);
    assert.equal((await slew(tra, dec)).ErrorNumber, 0x40B);
    assert.equal((await A('PUT', 'tracking', { Tracking: 'true' })).ErrorNumber, 0);
  }
  assert.equal((await A('PUT', 'connected', { Connected: 'false' })).ErrorNumber, 0);
  assert.equal((await A('PUT', 'park')).ErrorNumber, 0x407);

  if (!T.external && T.ports.discovery) {
    const sock = dgram.createSocket('udp4');
    const reply = new Promise((res) => sock.on('message', (m) => res(m.toString())));
    await new Promise((res) => sock.bind(0, '127.0.0.1', res));
    sock.send('alpacadiscovery1', T.ports.discovery, '127.0.0.1');
    const m = await Promise.race([reply, delay(3000).then(() => null)]);
    sock.close();
    assert.deepEqual(JSON.parse(m), { AlpacaPort: T.ports.alpaca });
  }
});

test('captive DNS: every A query is answered with the hotspot address', { timeout: t(30000) }, async (ctx) => {
  if (T.external) return ctx.skip('simulator only');
  const D = await L.startTarget({ dns: '10.1.2.3', forceSim: true });
  try {
    const q = Buffer.from([0xab, 0xcd, 0x01, 0x00, 0, 1, 0, 0, 0, 0, 0, 0,
      7, ...Buffer.from('example'), 3, ...Buffer.from('com'), 0, 0, 1, 0, 1]);
    const sock = dgram.createSocket('udp4');
    const reply = new Promise((res) => sock.on('message', res));
    await new Promise((res) => sock.bind(0, '127.0.0.1', res));
    sock.send(q, D.ports.dns, '127.0.0.1');
    const r = await Promise.race([reply, delay(3000).then(() => null)]);
    sock.close();
    assert.ok(r, 'no DNS reply');
    assert.equal(r.readUInt16BE(0), 0xabcd);
    assert.equal(r.readUInt16BE(6), 1);  // one answer
    assert.deepEqual([...r.subarray(r.length - 4)], [10, 1, 2, 3]);
  } finally {
    await D.stop();
  }
});

// ---------------------------------------------------------------- limits and slow clients

test('maxClients: idle keep-alive sockets dropped first, new clients refused', { timeout: t(60000) }, async (ctx) => {
  if (T.external && !has('lx200')) return ctx.skip('no lx200 port');
  const M = T.external ? T : await L.startTarget({ maxClients: 4, forceSim: true });
  const max = T.external ? Number(process.env.DOB_MAX_CLIENTS || 10) : 4;
  const lines = [];
  try {
    if (!T.external) {
      // An idle keep-alive HTTP connection is the first to go when the limit is reached.
      const idle = net.connect(M.ports.http, M.host);
      let idleClosed = false;
      idle.on('close', () => { idleClosed = true; });
      idle.on('error', () => {});
      await new Promise((res) => idle.once('connect', res));
      for (let i = 0; i < max; i++) {
        const l = await L.Line.open(M.host, M.ports.lx200);
        lines.push(l);
        assert.equal(await l.ask(':GVN#', { re: /#$/ }), '0.2.1#', `client ${i + 1}`);
      }
      await L.waitFor('the idle HTTP connection to be dropped', () => idleClosed, 3000, 20);
      idle.destroy();
      // Now full of active clients: the next one is refused.
      const extra = await L.Line.open(M.host, M.ports.lx200);
      const r = await extra.ask(':GVN#', { re: /#$/, timeout: 1000 }).catch(() => '');
      assert.equal(r, '');
      await L.waitFor('the refused client to be closed', () => extra.closed, 3000, 20);
      // One leaves, a new one gets in; the others kept working throughout.
      lines.shift().close();
      await delay(200);
      const again = await L.Line.open(M.host, M.ports.lx200);
      lines.push(again);
      assert.equal(await again.ask(':GVP#', { re: /#$/ }), 'Rockerstep#');
      for (const l of lines) assert.equal(await l.ask(':GVN#', { re: /#$/ }), '0.2.1#');
    } else {
      // Against a running firmware: open clients until one is refused; the limit holds.
      let refused = false;
      for (let i = 0; i < max + 3 && !refused; i++) {
        const l = await L.Line.open(M.host, M.ports.lx200);
        lines.push(l);
        const r = await l.ask(':GVN#', { re: /#$/, timeout: t(2000) }).catch(() => '');
        if (r !== '0.2.1#') refused = true;
      }
      assert.ok(refused, `no connection was refused with ${lines.length} clients`);
      for (const l of lines) l.close();
      lines.length = 0;
      await delay(t(1000));
      assert.equal((await L.httpGet(M.host, M.ports.http, '/')).status, 200);
    }
  } finally {
    for (const l of lines) l.close();
    if (!T.external) await M.stop();
  }
});

test('a client that never reads does not slow down the others', { timeout: t(60000) }, async (ctx) => {
  if (!has('http')) return ctx.skip('no http port');
  // One WebSocket client that stops reading, and an HTTP client that asks for the big catalogue ten times
  // without reading the answers.
  const ws = net.connect(T.ports.http, T.host);
  ws.on('error', () => {});
  await new Promise((res) => ws.once('connect', res));
  ws.write('GET /ws HTTP/1.1\r\nHost: x\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\n' +
    'Sec-WebSocket-Key: AQIDBAUGBwgJCgsMDQ4PEA==\r\n\r\n');
  ws.pause();
  const hog = net.connect(T.ports.http, T.host);
  hog.on('error', () => {});
  await new Promise((res) => hog.once('connect', res));
  hog.write('GET /cat/dso.json HTTP/1.1\r\nHost: x\r\n\r\n'.repeat(10));
  hog.pause();
  try {
    const c = await L.Rpc.open(T.host, T.ports.http);
    const n0 = c.stateCount;
    const t0 = Date.now();
    let worst = 0;
    while (Date.now() - t0 < 5000) {
      const s = Date.now();
      assert.equal((await L.httpGet(T.host, T.ports.http, '/index.html')).status, 200);
      worst = Math.max(worst, Date.now() - s);
      await delay(250);
    }
    const perS = (c.stateCount - n0) / ((Date.now() - t0) / 1000);
    c.close();
    ctx.diagnostic(`meanwhile: ${perS.toFixed(1)} state messages/s, slowest page ${worst} ms`);
    if (T.external) assert.ok(perS >= 2);
    else {
      assert.ok(perS >= 8, `${perS}/s`);
      assert.ok(worst < 500, `${worst} ms`);
    }
  } finally {
    ws.destroy();
    hog.destroy();
  }
});

// ---------------------------------------------------------------- backup, restore, firmware update (last: may restart)

test('settings backup and restore over HTTP', { timeout: t(180000) }, async (ctx) => {
  if (!has('http')) return ctx.skip('no http port');
  const r = await L.httpGet(T.host, T.ports.http, '/api/settings.json');
  assert.equal(r.status, 200);
  assert.match(r.headers['content-disposition'], /attachment; filename="telescope-settings.json"/);
  const backup = JSON.parse(r.body.toString());
  assert.equal(backup.rockerstep, 1);
  const bad = await fetch(`http://${T.host}:${T.ports.http}/api/settings`,
    { method: 'POST', body: '{"not":"a backup"}' });
  assert.equal(bad.status, 400);
  assert.equal((await bad.json()).ok, false);
  if (!allowRestart()) return ctx.skip('restore skipped: it restarts the target (DOB_ALLOW_RESTART=0)');
  const name = backup.settings.site.name;
  await rpc.ok('settings.set', { site: { name: 'e2e-changed' } });
  assert.equal((await rpc.ok('settings.get')).site.name, 'e2e-changed');
  const res = await fetch(`http://${T.host}:${T.ports.http}/api/settings`, {
    method: 'POST', body: JSON.stringify(backup), headers: { 'Content-Type': 'application/json' } });
  assert.equal(res.status, 200);
  assert.deepEqual(await res.json(), { ok: true });
  await waitBack();
  assert.equal((await rpc.ok('settings.get')).site.name, name);
});

test('firmware update upload (streamed), refused images, missing length', { timeout: t(300000) }, async (ctx) => {
  if (!has('http')) return ctx.skip('no http port');
  const url = `http://${T.host}:${T.ports.http}/api/ota`;
  const junk = Buffer.alloc(8192, 0x41);
  const r1 = await fetch(url, { method: 'POST', body: junk });
  const j1 = await r1.json();
  assert.equal(j1.ok, false);
  assert.match(j1.error, /\w/);
  const len = L.parseHttp(await L.rawExchange(T.host, T.ports.http, 'POST /api/ota HTTP/1.1\r\nHost: x\r\n\r\n'));
  assert.equal(len.status, 411);
  if (!allowRestart()) {
    return ctx.skip('upload of a valid-looking image skipped: it may restart the target (DOB_ALLOW_RESTART=0)');
  }
  // A fake image (an ESP32 image starts with 0xE9): the simulator accepts it and asks for a restart; real
  // firmware checks the image and refuses it with a message.
  const img = Buffer.alloc(300 * 1024, 0x5a);
  img[0] = 0xe9;
  const r2 = await fetch(url, { method: 'POST', body: img });
  const j2 = await r2.json();
  ctx.diagnostic(`upload of a fake image: ${JSON.stringify(j2)}`);
  if (T.external) {
    assert.ok(j2.ok === true || typeof j2.error === 'string');
    if (j2.ok) await waitBack();
  } else {
    assert.deepEqual(j2, { ok: true });
    const log = (await L.httpGet(T.host, T.ports.http, '/api/log.txt')).body.toString();
    assert.match(log, new RegExp(`firmware update written \\(${img.length} bytes\\); restarting`));
  }
});
