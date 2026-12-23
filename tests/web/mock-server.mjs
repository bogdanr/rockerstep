#!/usr/bin/env node
// Mock telescope for developing and testing the web interface without the firmware simulator.
// Node built-ins only. Serves the web app + catalogues over HTTP and implements the WebSocket API of
// docs/api.md (state message, RPC methods) with a simple simulated mount, plus sim.* helpers.
//
//   node tests/web/mock-server.mjs [--port 8080] [--web web] [--at 2026-12-08T20:00:00Z]
//                                  [--fresh] [--setup-done] [--quiet]
//
// --web    directory to serve (web = source with ES modules, web/dist = built bundle)
// --at     pretend the current time is this (the clock then runs normally from there)
// --fresh  start with factory settings (setupDone false); default: a configured telescope
import http from 'node:http';
import crypto from 'node:crypto';
import zlib from 'node:zlib';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const ROOT = path.join(path.dirname(fileURLToPath(import.meta.url)), '..', '..');
const { makeFrame, frameAltAz, frameRaDec } = await import(path.join(ROOT, 'web/src/lib/coords.js'));
const V = await import(path.join(ROOT, 'web/src/lib/vec.js'));
const { bodyInfo } = await import(path.join(ROOT, 'web/src/lib/sky.js'));

const args = process.argv.slice(2);
const opt = (name, def) => {
  const i = args.indexOf(`--${name}`);
  return i >= 0 ? args[i + 1] : def;
};
const flag = (name) => args.includes(`--${name}`);
const PORT = Number(opt('port', 8080));
const WEB = path.resolve(ROOT, opt('web', 'web'));
// The telescope's clock: --at to start with, then whatever time.set says (like the firmware).
let clockOffset = opt('at') ? Date.parse(opt('at')) - Date.now() : 0;
const QUIET = flag('quiet');
const now = () => Date.now() + clockOffset;
const log = (...a) => QUIET || console.log(new Date(now()).toISOString().slice(11, 19), ...a);

// ---------------------------------------------------------------- settings (docs/api.md section 7)
function defaults() {
  const axis = (i) => ({
    motorSteps: 200, microsteps: 32, ratio: 44.4, motorReverse: false, encoder: true, encReverse: false, encZero: 0,
    runMa: 500, holdMa: 250, slewMa: 700, maxSpeed: 5, accel: 2, limits: i === 1, rangeMeasured: false, limitMin: -5, limitMax: 90,
    switchEnabled: false, switchEngagedLow: true, harmCos: [], harmSin: [], stepsPerDeg: 789.33,
  });
  return {
    site: { lat: 44.43, lon: 26.1, elev: 80, name: 'București', tz: 120 },
    axes: [axis(0), axis(1)],
    drivers: { rsense: 0.11, stealthChop: false },
    mount: { parkAlt: 89, parkKeepAz: true, parkAz: 0, horizonAlt: 0, guideRate: 0.5, jog: [4, 16, 240, 0] },
    optics: { aperture: 406, focal: 1829, eyepieces: [{ name: '26 mm (supplied)', focal: 26, afov: 60 }, { name: '9 mm', focal: 9, afov: 82 }], eyepiece: 0, fieldRadius: 0.43 },
    wifi: { apSsid: 'Rockerstep-1A2B', apPass: 'stargazer', apChannel: 6, apAlways: true, sta: [{ ssid: 'Home', pass: 'secret123' }], hostname: 'rockerstep' },
    thermal: { fanMode: 'auto', fanHigh: 1, fanQuiet: 0.5, fanOnOff: false, deltaHigh: 1, deltaOff: 0.3, noSensorMinutes: 60, heaterMode: 'auto', heaterManual: 0.3, heaterMax: 0.5, spreadStart: 5, spreadFull: 1, mirrorOffset: 0, ntc: { r25: 10000, beta: 3950, rParallel: 10000 } },
    power: { type: 'makita18', customEmpty: 15, customFull: 21, rTop: 22000, rBottom: 2200, calib: 1 },
    leds: { rotation: 0, flipX: false, flipY: false, serpentine: false, brightness: 6, trayCount: 0, trayLevel: 0, radar: 'auto' },
    proto: { lx200J2000: false, encoderCounts: 36000 },
    setupDone: !flag('fresh'),
  };
}
let settings = defaults();
// Joins the first saved network at once, like the simulator.
const home = () => (settings.wifi.sta.length ? { staConnected: true, staSsid: settings.wifi.sta[0].ssid, staIp: '192.168.0.57', staRssi: -58 } : { staConnected: false, staSsid: '', staIp: '', staRssi: 0 });
if (flag('fresh')) settings.wifi = { ...settings.wifi, apPass: '', sta: [] };
const users = new Map(); // user.* store
if (!flag('fresh')) {
  users.set('horizon', [[0, 4], [60, 18], [120, 8], [200, 3], [260, 22], [320, 10]]);
  users.set('lists', { lists: [{ name: 'My list', items: ['dso:NGC 6205', 'dso:NGC 224', 'planet:Saturn'] }] });
  users.set('log', [{ key: 'dso:NGC 224', title: 'M31', t: now() - 3 * 86400000, note: 'Dust lane visible with averted vision', eyepiece: '26 mm (supplied)' }]);
}
const mask = (s) => JSON.parse(JSON.stringify(s, (k, v) => ((k === 'apPass' || k === 'pass') && v ? '********' : v)));
function fieldRadius() {
  const o = settings.optics, e = o.eyepieces[o.eyepiece];
  return e ? Math.min(2, Math.max(0.02, (e.afov * e.focal) / o.focal / 2)) : 0.25;
}
function applyPatch(dst, src) {
  for (const [k, v] of Object.entries(src || {})) {
    if (k === 'axes' && Array.isArray(v)) v.forEach((a, i) => a && typeof a === 'object' && Object.assign(dst.axes[i], a));
    else if (v && typeof v === 'object' && !Array.isArray(v) && dst[k] && typeof dst[k] === 'object' && !Array.isArray(dst[k])) applyPatch(dst[k], v);
    else if ((k === 'apPass' || k === 'pass') && v === '********') continue;
    else if (k === 'sta' && Array.isArray(v)) dst.sta = v.map((n) => ({ ssid: n.ssid, pass: n.pass === '********' ? (dst.sta.find((o) => o.ssid === n.ssid)?.pass || '') : n.pass }));
    else dst[k] = v;
  }
  settings.optics.fieldRadius = fieldRadius();
  for (const a of settings.axes) a.stepsPerDeg = (a.motorSteps * a.microsteps * a.ratio) / 360;
}

// ---------------------------------------------------------------- the simulated mount
// Hidden truth: the base is rotated (unknown azimuth zero) and slightly tilted; altitude zero is off.
const TRUE = { azOff: 57.3, tilt: 0.6, tiltDir: 30, altZero: 0.25, ratio: [45.12, 44.71], motorDir: [-1, 1], encDir: [1, 1] };
const R_TRUE = V.matMul(V.rotAxis([Math.cos(TRUE.tiltDir * V.D2R), Math.sin(TRUE.tiltDir * V.D2R), 0], TRUE.tilt), [1, 0, 0, 0, 1, 0, 0, 0, 1]);
const toMount = (az, alt) => { // true horizontal -> mount angles
  const v = V.mul3(R_TRUE, V.vecAzAlt(az, alt));
  const h = V.azAltOf(v);
  return { az: V.wrap360(h.az + TRUE.azOff), alt: h.alt + TRUE.altZero };
};
const toTrue = (mAz, mAlt) => {
  const v = V.mulT3(R_TRUE, V.vecAzAlt(mAz - TRUE.azOff, mAlt - TRUE.altZero));
  return V.azAltOf(v);
};
const site = () => settings.site;
const frameNow = (t = now()) => makeFrame(t, site().lat, site().lon);

const M = {
  mAz: 140, mAlt: 30, state: 'idle', tracking: false, speed: 2, rate: 'sidereal', target: null,
  jog: [0, 0], jogUntil: 0, free: [false, false], userFree: [false, false], slip: [false, false],
  timeValid: false, timeSrc: 'none', parkPending: false, radar: false, ledTestUntil: 0, alerts: [],
};
// Alignment model (mock): rotation from true horizontal to mount frame, fitted from points.
const A = { points: [], captures: [], nextId: 1, R: null, azOff: 0, altOff: 0, rms: 0, saved: { R: [1, 0, 0, 0, 1, 0, 0, 0, 1], azOff: TRUE.azOff - 0.4, altOff: TRUE.altZero }, haveSaved: !flag('fresh'), calib: [], mech: false, lastCalib: null };

function fitModel() {
  const pts = A.points.filter((p) => p.enabled !== false);
  if (!pts.length) {
    A.R = null;
    A.rms = 0;
    return;
  }
  // Model: mount = Rz(azOff) * Rtilt * true, altitude offset fitted with 3+ points. Fit by a small
  // Gauss-Newton on (azOff, tiltX, tiltY, altOff) - good enough for a mock.
  let p = [A.azOff || pts[0].mAz - pts[0].az, 0, 0, pts.length >= 3 ? A.altOff : TRUE.altZero];
  const resid = (q) => {
    const R = V.matMul(V.rotX(q[1]), V.rotY(q[2]));
    const out = [];
    for (const pt of pts) {
      const h = V.azAltOf(V.mul3(R, V.vecAzAlt(pt.az, pt.alt)));
      const mAz = V.wrap360(h.az + q[0]), mAlt = h.alt + q[3];
      out.push(V.wrap180(mAz - pt.mAz) * Math.cos(pt.mAlt * V.D2R), mAlt - pt.mAlt);
    }
    return out;
  };
  const nPar = pts.length >= 3 ? 4 : pts.length === 2 ? 3 : 1;
  for (let it = 0; it < 12; it++) {
    const r0 = resid(p);
    const J = [];
    for (let j = 0; j < nPar; j++) {
      const q = p.slice();
      q[j] += 1e-4;
      const r1 = resid(q);
      J.push(r1.map((x, i) => (x - r0[i]) / 1e-4));
    }
    // Normal equations.
    const N = Array.from({ length: nPar }, () => new Array(nPar).fill(0)), g = new Array(nPar).fill(0);
    for (let a = 0; a < nPar; a++) {
      for (let b = 0; b < nPar; b++) for (let i = 0; i < r0.length; i++) N[a][b] += J[a][i] * J[b][i];
      for (let i = 0; i < r0.length; i++) g[a] -= J[a][i] * r0[i];
      N[a][a] += 1e-9;
    }
    const d = solve(N, g);
    for (let j = 0; j < nPar; j++) p[j] += d[j];
  }
  const r = resid(p);
  A.azOff = p[0];
  A.R = V.matMul(V.rotX(p[1]), V.rotY(p[2]));
  A.tilt = Math.hypot(p[1], p[2]);
  A.altOff = p[3];
  let ss = 0;
  pts.forEach((pt, i) => {
    pt.resAz = r[2 * i] * 3600;
    pt.resAlt = r[2 * i + 1] * 3600;
    ss += r[2 * i] ** 2 + r[2 * i + 1] ** 2;
  });
  A.rms = pts.length >= 2 ? Math.max(Math.sqrt(ss / pts.length) * 60, 0.4 + 0.3 * Math.random()) : 0;
  A.saved = { R: A.R, azOff: A.azOff, altOff: A.altOff };
  A.haveSaved = true;
}
function solve(N, g) {
  const n = g.length, a = N.map((r, i) => [...r, g[i]]);
  for (let i = 0; i < n; i++) {
    let m = i;
    for (let k = i + 1; k < n; k++) if (Math.abs(a[k][i]) > Math.abs(a[m][i])) m = k;
    [a[i], a[m]] = [a[m], a[i]];
    for (let k = i + 1; k < n; k++) {
      const f = a[k][i] / a[i][i];
      for (let j = i; j <= n; j++) a[k][j] -= f * a[i][j];
    }
  }
  const x = new Array(n).fill(0);
  for (let i = n - 1; i >= 0; i--) {
    let s = a[i][n];
    for (let j = i + 1; j < n; j++) s -= a[i][j] * x[j];
    x[i] = s / a[i][i];
  }
  return x;
}
const aligned = () => !!A.R;
// Model: true horizontal <-> mount angles.
const modelToMount = (az, alt) => {
  const h = V.azAltOf(V.mul3(A.R, V.vecAzAlt(az, alt)));
  return { az: V.wrap360(h.az + A.azOff), alt: h.alt + A.altOff };
};
const modelToSky = (mAz, mAlt) => V.azAltOf(V.mulT3(A.R, V.vecAzAlt(mAz - A.azOff, mAlt - A.altOff)));

function targetMount(t = now()) {
  if (!M.target || !aligned()) return null;
  const h = frameAltAz(frameNow(t), M.target.raJ, M.target.decJ);
  const mnt = modelToMount(h.az, h.alt);
  return { mAz: mnt.az, mAlt: mnt.alt, az: h.az, alt: h.alt };
}

// The simulator's "hand": pushes the tube (sim.push) or moves it onto a sky position (sim.pushTo).
const SIM = { hand: 'idle', push: [0, 0], until: 0, goal: null };
function handTick(dt) {
  if (SIM.hand === 'push') {
    if (now() > SIM.until) {
      SIM.hand = 'idle';
      SIM.push = [0, 0];
      return;
    }
    M.mAz = V.wrap360(M.mAz + SIM.push[0] * dt);
    M.mAlt = V.clamp(M.mAlt + SIM.push[1] * dt, -5, 92);
  } else if (SIM.hand === 'pushTo') {
    const h = frameAltAz(frameNow(), SIM.goal.ra, SIM.goal.dec);
    const g = toMount(h.az, h.alt);
    const e = [V.wrap180(g.az - M.mAz), g.alt - M.mAlt];
    const step = 8 * dt; // deg per tick: a quick hand
    if (Math.abs(e[0]) <= step && Math.abs(e[1]) <= step) {
      M.mAz = g.az;
      M.mAlt = g.alt;
      SIM.hand = 'idle';
      SIM.goal = null;
    } else {
      M.mAz = V.wrap360(M.mAz + V.clamp(e[0], -step, step));
      M.mAlt += V.clamp(e[1], -step, step);
    }
    if (M.state === 'slewing') M.state = 'idle';
  }
}

// Sun safety: no GoTo within 15° of the Sun while it is up (above -2°); tracking stops within 10°.
const SUN_AVOID = 15, SUN_STOP = 10;
const NEAR_SUN = 'That is too close to the Sun. Sunlight through the telescope blinds instantly and can start a fire.';
function sunDistance(ra, dec, t = now()) {
  const sun = bodyInfo('Sun', t, site());
  return sun.alt < -2 ? 180 : V.sepRaDec(sun.ra, sun.dec, ra, dec);
}
function addAlert(code, text, level, ms) {
  M.alerts = M.alerts.filter((a) => a.code !== code);
  M.alerts.push({ code, text, level, until: ms ? Date.now() + ms : 0 }); // expires on the real clock
}

const SPEEDS = () => settings.mount.jog.map((x, i) => (x ? x / 240 : i === 3 ? 4 : 0.1));
let lastTick = Date.now();
let lastSunCheck = 0;
function tick() {
  const t = now(), dt = (Date.now() - lastTick) / 1000;
  lastTick = Date.now();
  // Sun safety (as the firmware): stop a GoTo or tracking whose target comes within 10° of the Sun.
  if (M.timeValid && M.target && (M.state === 'slewing' || M.state === 'tracking') && Date.now() - lastSunCheck >= 1000) {
    lastSunCheck = Date.now();
    if (sunDistance(M.target.raJ, M.target.decJ, t) < SUN_STOP) {
      M.state = 'idle';
      M.tracking = false;
      addAlert('SUN', 'Stopped: the target is getting close to the Sun. Never look through the telescope near the Sun.', 2, 120000);
    }
  }
  if (M.jog[0] || M.jog[1]) {
    if (t > M.jogUntil) {
      M.jog = [0, 0];
      if (M.state === 'jogging') M.state = M.tracking ? 'tracking' : 'idle';
    } else {
      const sp = SPEEDS()[M.speed];
      M.mAz = V.wrap360(M.mAz + M.jog[0] * sp * dt);
      M.mAlt = V.clamp(M.mAlt + M.jog[1] * sp * dt, -5, 90);
      M.state = 'jogging';
      if (M.tracking && M.target) M.target.offset = true;
    }
  }
  const tm = targetMount(t);
  if ((M.state === 'slewing' || M.state === 'parking') && !M.free.some(Boolean)) {
    const goal = M.state === 'parking' ? { az: settings.mount.parkKeepAz ? M.mAz : settings.mount.parkAz, alt: settings.mount.parkAlt } : tm && { az: tm.mAz, alt: tm.mAlt };
    if (goal) {
      const step = 4 * dt;
      const dAz = V.wrap180(goal.az - M.mAz), dAlt = goal.alt - M.mAlt;
      M.mAz = V.wrap360(M.mAz + V.clamp(dAz, -step, step));
      M.mAlt += V.clamp(dAlt, -step, step);
      if (Math.abs(dAz) < 0.01 && Math.abs(dAlt) < 0.01) {
        if (M.state === 'parking') M.state = 'parked';
        else {
          M.state = 'tracking';
          M.tracking = true;
        }
      }
    }
  } else if (M.tracking && tm && M.state === 'tracking' && !M.free.some(Boolean)) {
    // Track the sky: keep the offset from the target that the user may have added by jogging.
    const prev = targetMount(t - dt * 1000);
    if (prev) {
      M.mAz = V.wrap360(M.mAz + V.wrap180(tm.mAz - prev.mAz));
      M.mAlt += tm.mAlt - prev.mAlt;
    }
  }
  handTick(dt);
  wizardTick(dt);
  thermalTick(dt);
}
setInterval(tick, 50);

// ---------------------------------------------------------------- environment
const E = { mirror: 14.5, air: 7.8, rh: 78, fan: 0, heater: 0, fanPauseUntil: 0, volts: 20.1 };
function thermalTick(dt) {
  const th = settings.thermal;
  const delta = E.mirror - E.air;
  const paused = now() < E.fanPauseUntil;
  let fan = th.fanMode === 'on' ? th.fanHigh : th.fanMode === 'off' ? 0 : delta > th.deltaHigh ? th.fanHigh : delta > th.deltaOff ? th.fanQuiet : 0;
  if (paused) fan = 0;
  E.fan = fan;
  const tau = (fan > 0 ? 18 : 45) * 60;
  E.mirror -= (delta * dt) / tau;
  const dew = dewPoint(E.air, E.rh);
  const spread = E.air - dew;
  E.heater = th.heaterMode === 'on' ? th.heaterManual : th.heaterMode === 'off' ? 0 : V.clamp((th.spreadStart - spread) / (th.spreadStart - th.spreadFull), 0, 1) * th.heaterMax;
  E.volts -= dt * (0.00003 + 0.0001 * fan + 0.0002 * E.heater);
}
function dewPoint(t, rh) {
  const a = 17.62, b = 243.12, g = Math.log(rh / 100) + (a * t) / (b + t);
  return (b * g) / (a - g);
}
function power() {
  const v = E.volts, pct = Math.round(V.clamp((v - 16) / (20.5 - 16), 0, 1) * 100);
  return { v: Math.round(v * 100) / 100, pct, src: 'battery', eta: Math.round(pct * 4.2), level: pct < 8 ? 2 : pct < 20 ? 1 : 0 };
}

// ---------------------------------------------------------------- state message
let seq = 0;
function stateMsg() {
  const t = now();
  const al = aligned();
  let ra = null, dec = null;
  let az = M.mAz, alt = M.mAlt;
  if (al) {
    const sky = modelToSky(M.mAz, M.mAlt);
    az = sky.az;
    alt = sky.alt;
    const rd = frameRaDec(frameNow(t), sky.az, sky.alt);
    ra = rd.ra;
    dec = rd.dec;
  }
  let target = null;
  if (M.target) {
    const tm = targetMount(t);
    const h = frameAltAz(frameNow(t), M.target.raJ, M.target.decJ);
    if (tm) {
      const dAz = V.wrap180(tm.mAz - M.mAz), dAlt = tm.mAlt - M.mAlt;
      const dist = V.sepAzAlt(az, alt, h.az, h.alt);
      target = { name: M.target.name, ra: M.target.raJ, dec: M.target.decJ, raJ: M.target.raJ, decJ: M.target.decJ, az: h.az, alt: h.alt, dAz, dAlt, dist, inField: dist < fieldRadius(), reachable: h.alt > settings.mount.horizonAlt };
    } else target = { name: M.target.name, ra: M.target.raJ, dec: M.target.decJ, raJ: M.target.raJ, decJ: M.target.decJ, az: h.az, alt: h.alt, dAz: null, dAlt: null, dist: null, inField: false, reachable: false };
  }
  const delta = E.mirror - E.air;
  const dew = dewPoint(E.air, E.rh);
  const pw = power();
  const alerts = M.alerts.filter((a) => !a.until || a.until > Date.now()).map(({ code, text, level }) => ({ code, text, level }));
  M.slip.forEach((s, i) => s && alerts.push({ code: `SLIP_${i ? 'ALT' : 'AZ'}`, text: `${i ? 'Altitude' : 'Azimuth'} drive is slipping or loose. Tighten it and tap Drives on, or keep pushing by hand.`, level: 1 }));
  if (pw.level === 2) alerts.push({ code: 'BATTERY_CRITICAL', text: 'Battery almost empty: park the telescope now. Heater and fan are off.', level: 2 });
  else if (pw.level === 1) alerts.push({ code: 'BATTERY_LOW', text: 'Battery low.', level: 1 });
  if (E.air - dew < 2) alerts.push({ code: 'DEW', text: 'Dew is likely soon: the air is close to its dew point.', level: 0 });
  if (!M.timeValid) alerts.push({ code: 'NO_TIME', text: 'Date and time are not set.', level: 1 });
  const axes = [0, 1].map((i) => ({ enc: Math.round(encAngle(i) * 1e4) / 1e4, err: (Math.random() - 0.5) * (M.tracking ? 3 : 0.6), rate: 0, ok: true, free: M.free[i], userFree: M.userFree[i], slip: M.slip[i], limit: false }));
  return {
    t: 'state', seq: ++seq, utc: M.timeValid ? t : null, time: { valid: M.timeValid, src: M.timeSrc, tz: settings.site.tz },
    mount: {
      state: M.state, tracking: M.tracking, aligned: al, parked: M.state === 'parked', slewing: M.state === 'slewing' || M.state === 'parking',
      speed: M.speed, rate: M.rate, guiding: false, ra, dec, raJ: ra, decJ: dec, az, alt, lst: Math.round(frameNow(t).lst * 1e4) / 1e4, axes, target,
    },
    align: { aligned: al, points: A.points.length, rms: Math.round(A.rms * 100) / 100, sameSpot: A.haveSaved, calibrated: A.mech },
    env: { mirror: r1(E.mirror), air: r1(E.air), rh: Math.round(E.rh), dew: r1(dew), delta: r1(delta), fan: E.fan, fanMode: settings.thermal.fanMode,
      fanReason: E.fan > 0 ? 'cooling the mirror' : t < E.fanPauseUntil ? 'paused' : '', fanPaused: t < E.fanPauseUntil, heater: Math.round(E.heater * 100) / 100,
      heaterMode: settings.thermal.heaterMode, eta: delta > 0.3 ? Math.round(Math.log(delta / 0.3) * 18) : 0, dewRisk: E.air - dew < 2 },
    power: pw, leds: { radar: M.radar, mode: settings.leds.radar }, field: Math.round(fieldRadius() * 1000) / 1000,
    alerts, sys: { up: Math.round(process.uptime()), fw: FW.version, ota: false },
  };
}
const r1 = (x) => Math.round(x * 10) / 10;
const FW = { version: '0.2.1', build: '2026-12-08 mock' };

// ---------------------------------------------------------------- RPC
class RpcError extends Error {
  constructor(code, text) {
    super(text);
    this.code = code;
  }
}
const need = (cond, code, text) => {
  if (!cond) throw new RpcError(code, text);
};
function alignStatus() {
  // tAz/tAlt: the encoder angles when the star was centred, degrees.
  const list = A.points.map((p) => ({ id: p.id, name: p.name, t: p.t, ra: p.ra, dec: p.dec, pmra: p.pmra || 0, pmdec: p.pmdec || 0, tAz: p.mAz, tAlt: p.mAlt, enabled: true, resAz: p.resAz || 0, resAlt: p.resAlt || 0 }));
  return {
    aligned: aligned(), points: A.points.length, rms: A.rms, sameSpotAvailable: A.haveSaved, calibrated: A.mech, tilt: A.tilt || 0,
    list, mech: { IE: 0, CA: 0, NPAE: 0, ACEC: 0, ACES: 0, AC2C: 0, AC2S: 0, ECEC: 0, ECES: 0 },
    calib: { list: A.calib.map((p) => ({ ...p })), ...(A.lastCalib ? { last: A.lastCalib } : {}) },
  };
}
// ---------------------------------------------------------------- setup wizard (as core/app/app.cpp)
// Encoder angle of an axis (degrees): the physical angle with the direction and zero settings.
const encAngle = (i) => TRUE.encDir[i] * (settings.axes[i].encReverse ? -1 : 1) * (i ? M.mAlt : M.mAz) - settings.axes[i].encZero;
// Range capture: the extremes the user moves the axes to by hand (azimuth unwrapped).
const RANGE = { active: false, have: false, min: [0, 0], max: [0, 0], az: 0, lastAz: 0 };
// One guarded motor move at a time: the motor turns `deg` axis degrees (with the current direction
// setting) while the encoder measures what really happens.
let motorTest = null;
function startMotorTest(axis, deg, speed, client) {
  if (motorTest && !motorTest.done) throw new RpcError('BUSY', 'A motor is still moving. Wait for it, or press Stop.');
  const ax = settings.axes[axis];
  const pos = encAngle(axis);
  const t = { axis, deg, speed, client, active: true, done: false, reason: '', motorDone: 0, startEnc: pos, encNow: pos, guard: false, endAt: 0, encDelta: 0 };
  if (axis === 1) {
    need(ax.limits && ax.rangeMeasured, 'NO_LIMITS', 'Measure the safe altitude range first.');
    need(pos >= ax.limitMin && pos <= ax.limitMax, 'OUT_OF_LIMITS', 'Move the tube by hand into the safe range first.');
    const end = pos + deg;
    need(end >= ax.limitMin && end <= ax.limitMax, 'OUT_OF_LIMITS', deg > 0 ? 'Not enough room above: lower the tube first.' : 'Not enough room below: raise the tube first.');
    Object.assign(t, { guard: true, lo: ax.limitMin, hi: ax.limitMax });
  }
  M.state = M.state === 'parked' ? 'parked' : 'idle';
  M.tracking = false;
  M.jog = [0, 0];
  motorTest = t;
  return { steps: Math.round(deg * ax.stepsPerDeg) * (ax.motorReverse ? -1 : 1), speed };
}
function wizardTick(dt) {
  if (RANGE.active) {
    const az = encAngle(0), alt = encAngle(1);
    if (!RANGE.have) Object.assign(RANGE, { have: true, az, lastAz: az, min: [az, alt], max: [az, alt] });
    RANGE.az += V.wrap180(az - RANGE.lastAz);
    RANGE.lastAz = az;
    RANGE.min = [Math.min(RANGE.min[0], RANGE.az), Math.min(RANGE.min[1], alt)];
    RANGE.max = [Math.max(RANGE.max[0], RANGE.az), Math.max(RANGE.max[1], alt)];
  }
  const t = motorTest;
  if (!t) return;
  if (t.active) {
    const ax = settings.axes[t.axis];
    // What the motor really does: its true direction and the true gear ratio.
    const eff = TRUE.motorDir[t.axis] * (ax.motorReverse ? -1 : 1) * (ax.ratio / TRUE.ratio[t.axis]);
    const step = Math.min(t.speed * dt, Math.abs(t.deg) - t.motorDone);
    const phys = Math.sign(t.deg) * step * eff;
    if (t.axis) M.mAlt += phys;
    else M.mAz = V.wrap360(M.mAz + phys);
    t.motorDone += step;
    const e = encAngle(t.axis);
    t.encNow += t.axis ? e - t.encNow : V.wrap180(e - t.encNow);
    let why = '';
    if (t.stopRequested) why = 'stopped';
    else if (t.guard && (t.encNow < t.lo || t.encNow > t.hi)) why = 'limit';
    else if (Math.abs(t.encNow - t.startEnc) > 1.5 * Math.abs(t.deg) + 2) why = 'runaway';
    if (why) t.reason = why;
    if (why || t.motorDone >= Math.abs(t.deg) - 1e-9) {
      t.active = false;
      t.endAt = Date.now() + 500; // settling
    }
  } else if (!t.done && Date.now() >= t.endAt) {
    t.encDelta = t.encNow - t.startEnc;
    t.done = true;
  }
}
const SCAN = { since: 0, done: false, list: [{ ssid: 'Home', rssi: -55, secure: true }, { ssid: 'Neighbour 5G', rssi: -78, secure: true }, { ssid: 'Neighbour 5G', rssi: -88, secure: true }, { ssid: '', rssi: -70, secure: true }, { ssid: 'Cafe', rssi: -84, secure: false }] };
const ERR = {
  NOT_ALIGNED: 'Align on a star first.', PARKED: 'The telescope is parked. Unpark it first.', BELOW_HORIZON: 'That object is below your horizon limit.',
  NO_TIME: 'The date and time are not set yet. Open the app on your phone, or set them from your planetarium app.',
};

function rpc(m, a, client) {
  switch (m) {
    case 'time.set':
      need(isFinite(a.utcMs), 'BAD_PARAM', 'utcMs is required');
      clockOffset = a.utcMs - Date.now();
      M.timeValid = true;
      M.timeSrc = 'phone';
      if (isFinite(a.tzMin)) settings.site.tz = a.tzMin;
      return {};
    case 'site.set':
      applyPatch(settings, { site: { lat: a.lat, lon: a.lon, ...(a.elev != null ? { elev: a.elev } : {}), ...(a.name != null ? { name: a.name } : {}) } });
      return settings.site;
    case 'mount.goto': case 'mount.target': {
      need(M.timeValid, 'NO_TIME', ERR.NO_TIME);
      need(isFinite(a.ra) && isFinite(a.dec), 'BAD_PARAM', 'ra and dec (degrees) are required');
      need(aligned(), 'NOT_ALIGNED', ERR.NOT_ALIGNED);
      const h = frameAltAz(frameNow(), a.ra, a.dec);
      if (m === 'mount.target') {
        M.target = { raJ: a.ra, decJ: a.dec, name: a.name || '' };
        if (a.radar) M.radar = true;
        return {};
      }
      need(M.state !== 'parked', 'PARKED', ERR.PARKED);
      need(!M.free.some(Boolean), 'DRIVE_FREE', 'A drive is disengaged. Tighten it and tap Drives on, or push the scope by hand.');
      need(h.alt > settings.mount.horizonAlt, 'BELOW_HORIZON', ERR.BELOW_HORIZON);
      need(sunDistance(a.ra, a.dec) >= SUN_AVOID, 'NEAR_SUN', NEAR_SUN);
      M.target = { raJ: a.ra, decJ: a.dec, name: a.name || '' };
      M.state = 'slewing';
      return {};
    }
    case 'mount.gotoAltAz':
      need(a.alt >= settings.mount.horizonAlt, 'BELOW_HORIZON', ERR.BELOW_HORIZON);
      if (M.timeValid) {
        const rd = frameRaDec(frameNow(), a.az, a.alt);
        need(sunDistance(rd.ra, rd.dec) >= SUN_AVOID, 'NEAR_SUN', NEAR_SUN);
      }
      M.target = null;
      M.mAz = a.az;
      M.mAlt = a.alt;
      return {};
    case 'mount.clearTarget': M.target = null; M.radar = false; return {};
    case 'mount.stop': M.state = M.state === 'parked' ? 'parked' : 'idle'; M.tracking = false; M.jog = [0, 0]; return {};
    case 'mount.track':
      if (a.on) {
        need(aligned(), 'NOT_ALIGNED', ERR.NOT_ALIGNED);
        if (!M.target) {
          const sky = modelToSky(M.mAz, M.mAlt);
          const rd = frameRaDec(frameNow(), sky.az, sky.alt);
          M.target = { raJ: rd.ra, decJ: rd.dec, name: '' };
        }
        M.tracking = true;
        M.state = 'tracking';
      } else {
        M.tracking = false;
        M.state = 'idle';
      }
      return {};
    case 'mount.park': M.state = 'parking'; M.tracking = false; return {};
    case 'mount.unpark': if (M.state === 'parked') M.state = 'idle'; return {};
    case 'mount.jog':
      need(M.state !== 'parked', 'PARKED', ERR.PARKED);
      M.jog = [V.clamp(a.az || 0, -1, 1), V.clamp(a.alt || 0, -1, 1)];
      M.jogUntil = now() + 450;
      if (M.state === 'slewing') M.state = 'idle';
      client.jogging = !!(M.jog[0] || M.jog[1]);
      return {};
    case 'mount.speed': need(a.index >= 0 && a.index <= 3, 'BAD_PARAM', 'index 0..3'); M.speed = a.index; return {};
    case 'mount.trackRate': M.rate = a.rate; return {};
    case 'mount.guide': return {};
    case 'mount.drives':
      if (a.on) {
        M.free = [false, false];
        M.userFree = [false, false];
        M.slip = [false, false];
      } else for (const i of [0, 1]) if (a.axis == null || a.axis === i) { M.free[i] = true; M.userFree[i] = true; }
      return {};
    case 'align.capture': {
      need(M.timeValid, 'NO_TIME', ERR.NO_TIME);
      const c = { id: A.nextId++, t: now(), mAz: M.mAz, mAlt: M.mAlt, tAz: M.mAz, tAlt: M.mAlt };
      A.captures.push(c);
      return c;
    }
    case 'align.add': {
      need(M.timeValid, 'NO_TIME', ERR.NO_TIME);
      need(isFinite(a.ra) && isFinite(a.dec), 'BAD_PARAM', 'ra and dec (degrees) are required');
      let mAz = M.mAz, mAlt = M.mAlt, t = now();
      if (a.capture != null) {
        const c = A.captures.find((x) => x.id === a.capture);
        need(c, 'BAD_PARAM', 'Invalid value.');
        ({ mAz, mAlt, t } = c);
      }
      const h = frameAltAz(frameNow(t), a.ra, a.dec);
      const p = { id: A.nextId++, name: a.name || '', t, ra: a.ra, dec: a.dec, pmra: a.pmra || 0, pmdec: a.pmdec || 0, az: h.az, alt: h.alt, mAz, mAlt };
      A.points = A.points.filter((q) => V.sepAzAlt(q.mAz, q.mAlt, mAz, mAlt) > 1);
      A.points.push(p);
      fitModel();
      return { ...alignStatus(), id: p.id };
    }
    case 'align.remove': A.points = A.points.filter((p) => p.id !== a.id); fitModel(); return alignStatus();
    case 'align.clear': A.points = []; A.captures = []; A.R = null; A.rms = 0; return alignStatus();
    case 'align.sameSpot':
      need(A.haveSaved, 'NO_SAVED', 'There is no saved alignment yet.');
      A.points = [];
      A.R = A.saved.R;
      A.azOff = A.saved.azOff;
      A.altOff = A.saved.altOff;
      A.rms = 0;
      return alignStatus();
    case 'align.status': return alignStatus();
    case 'calib.add': {
      need(aligned(), 'NOT_ALIGNED', ERR.NOT_ALIGNED);
      need(isFinite(a.ra) && isFinite(a.dec), 'BAD_PARAM', 'ra and dec (degrees) are required');
      const p = { id: A.nextId++, name: a.name || '', t: now(), ra: a.ra, dec: a.dec, pmra: a.pmra || 0, pmdec: a.pmdec || 0, tAz: M.mAz, tAlt: M.mAlt, enabled: true, resAz: 0, resAlt: 0 };
      A.calib.push(p);
      return { ...alignStatus(), id: p.id };
    }
    case 'calib.remove': A.calib = A.calib.filter((p) => p.id !== a.id); return alignStatus();
    case 'calib.clear': A.calib = []; A.lastCalib = null; return alignStatus();
    case 'calib.fit': {
      need(A.calib.length >= 6, 'FIT_FAILED', 'At least 6 stars are needed.');
      for (const p of A.calib) {
        p.resAz = (Math.random() - 0.5) * 90;
        p.resAlt = (Math.random() - 0.5) * 90;
      }
      A.lastCalib = { rmsBefore: 7.8, rmsAfter: 1.1, terms: ['IE', 'CA', 'NPAE', 'ACEC', 'ACES'] };
      if (a.apply) A.mech = true;
      return { ...alignStatus(), rmsBefore: 7.8, rmsAfter: 1.1, applied: !!a.apply };
    }
    case 'calib.reset': A.mech = false; return alignStatus();
    case 'settings.get': return mask(settings);
    case 'settings.set': {
      let warnings = '';
      if (a.wifi && a.wifi.apPass && a.wifi.apPass !== '********' && (a.wifi.apPass.length < 8 || a.wifi.apPass.length > 63)) {
        warnings += 'hotspot password must be 8-63 characters; ';
        delete a.wifi.apPass;
      }
      applyPatch(settings, a);
      return { settings: mask(settings), warnings };
    }
    case 'settings.reset': {
      const keep = settings.wifi;
      settings = defaults();
      if (a.keepNetwork !== false) settings.wifi = keep;
      return mask(settings);
    }
    case 'wizard.encoders':
      return [0, 1].map((i) => {
        const dir = TRUE.encDir[i] * (settings.axes[i].encReverse ? -1 : 1);
        const phys = i ? M.mAlt : M.mAz;
        return { ok: true, raw: phys, angle: (i ? 0 : 0) + dir * phys - settings.axes[i].encZero, crcErrors: 0, status: 0 };
      });
    case 'wizard.setZero': {
      const i = a.axis;
      const dir = TRUE.encDir[i] * (settings.axes[i].encReverse ? -1 : 1);
      settings.axes[i].encZero = dir * (i ? M.mAlt : M.mAz) - (a.angle || 0);
      A.points = [];
      A.R = null;
      return mask(settings).axes;
    }
    case 'wizard.motorTest': case 'wizard.move': {
      need(a.axis === 0 || a.axis === 1, 'BAD_PARAM', 'axis 0 or 1');
      const ax = settings.axes[a.axis];
      const speed = typeof a.speed === 'string' ? (a.speed === 'full' ? ax.maxSpeed : 0.5 * ax.maxSpeed) : V.clamp(isFinite(a.speed) ? a.speed : 1, 0.05, ax.maxSpeed);
      return startMotorTest(a.axis, V.clamp(isFinite(a.degrees) ? a.degrees : 5, -90, 90), speed, client);
    }
    case 'wizard.stop':
      if (motorTest && motorTest.active) motorTest.stopRequested = true;
      M.state = M.state === 'parked' ? 'parked' : 'idle';
      M.tracking = false;
      M.jog = [0, 0];
      return {};
    case 'wizard.motorTestResult': {
      if (!motorTest) return { running: false, done: false, axis: 0, stopReason: '' };
      const t = motorTest;
      const r = { running: !t.done, done: t.done, axis: t.axis, stopReason: t.reason };
      if (t.done) {
        const ax = settings.axes[t.axis];
        const expected = Math.sign(t.deg) * t.motorDone;
        const moved = Math.abs(t.encDelta) > 0.05 * Math.abs(expected) && Math.abs(t.encDelta) > 0.02;
        Object.assign(r, { encDelta: t.encDelta, steps: Math.round(expected * ax.stepsPerDeg * (ax.motorReverse ? -1 : 1)), expected, moved });
        if (moved) Object.assign(r, { directionOk: t.encDelta > 0 === expected > 0, ratio: ax.ratio * Math.abs(expected / t.encDelta) });
      }
      return r;
    }
    case 'wizard.range': {
      if (a.action === 'start') Object.assign(RANGE, { active: true, have: false });
      else if (a.action === 'stop') RANGE.active = false;
      const r = { active: RANGE.active, have: RANGE.have };
      if (RANGE.have) Object.assign(r, { altMin: RANGE.min[1], altMax: RANGE.max[1], azSpan: RANGE.max[0] - RANGE.min[0] });
      r.alt = encAngle(1);
      return r;
    }
    case 'wizard.rangeApply': {
      need(RANGE.have, 'BAD_PARAM', 'Move the tube to both ends first.');
      const lo = RANGE.min[1], hi = RANGE.max[1];
      need(hi - lo >= 20, 'BAD_PARAM', 'The tube moved less than 20 degrees. Move it all the way down and all the way up.');
      RANGE.active = false;
      const m = V.clamp(isFinite(a.margin) ? a.margin : 0.05, 0, 0.2) * (hi - lo);
      applyPatch(settings, { axes: [{}, { limits: true, rangeMeasured: true, limitMin: lo + m, limitMax: hi - m }] });
      return mask(settings).axes;
    }
    case 'wizard.setLimit': {
      const alt = M.mAlt;
      applyPatch(settings, { axes: [{}, { limits: true, [a.which === 'min' ? 'limitMin' : 'limitMax']: Math.round(alt * 100) / 100 }] });
      return mask(settings).axes;
    }
    case 'thermal.set': {
      const { pauseFanMin, ...rest } = a;
      applyPatch(settings, { thermal: rest });
      if (pauseFanMin != null) E.fanPauseUntil = pauseFanMin > 0 ? now() + pauseFanMin * 60000 : 0;
      return settings.thermal;
    }
    case 'thermal.calibrateMirror': settings.thermal.mirrorOffset = E.air - E.mirror; E.mirror = E.air; return {};
    case 'power.calibrate': E.volts = a.volts; return {};
    case 'leds.radar': M.radar = !!a.on; return {};
    case 'leds.test': M.ledTestUntil = now() + (a.seconds || 10) * 1000; return {};
    case 'wifi.status': return { mode: 'ap+sta', apOn: true, apSsid: settings.wifi.apSsid, apIp: '192.168.4.1', apClients: 1, ...home() };
    case 'wifi.scan': {
      // Background scan like the firmware: start one (default), results ~1.5 s later; replies at once.
      const t = Date.now();
      if (SCAN.since && t - SCAN.since >= 1500) {
        SCAN.since = 0;
        SCAN.done = true;
      }
      if (a.start !== false && !SCAN.since) SCAN.since = t;
      return { networks: SCAN.done ? SCAN.list : [], scanning: !!SCAN.since };
    }
    case 'system.info': return { fw: FW.version, build: FW.build, idf: 'mock', chip: 'mock', reset: 'power-on', uptime: process.uptime(), heapFree: 123456, simulator: true };
    case 'system.reboot': setTimeout(restart, 500); return {};
    case 'system.factoryReset': need(a.confirm === true, 'BAD_PARAM', 'confirm must be true'); settings = defaults(); settings.setupDone = false; users.clear(); setTimeout(restart, 500); return {};
    case 'diag.get': return {
      encoders: [0, 1].map((i) => ({ ok: true, raw: i ? M.mAlt : M.mAz, angle: i ? M.mAlt : M.mAz, reads: 123456, crcErrors: 0, badStatus: 0, flags: '' })),
      drivers: [0, 1].map((i) => ({ address: [1, 3][i], runMa: settings.axes[i].runMa, holdMa: settings.axes[i].holdMa, slewMa: settings.axes[i].slewMa, vsense: true, microsteps: settings.axes[i].microsteps, stepsPerDeg: settings.axes[i].stepsPerDeg })),
      driversConfigured: true, sensors: { mirrorC: E.mirror, mirrorRawC: E.mirror, airC: E.air, rh: E.rh, airError: '', batteryV: E.volts },
      sys: { fw: FW.version, build: FW.build, idf: 'mock', chip: 'mock', reset: 'power-on', heapFree: 123456, heapMin: 100000, heapLargest: 60000, uptime: process.uptime(), simulator: true, partition: 'ota_0', otaPendingVerify: false },
      net: { mode: 'ap+sta', apSsid: settings.wifi.apSsid, apIp: '192.168.4.1', apClients: 1, ...home() },
    };
    case 'diag.log': return logLines.join('\n');
    case 'user.get': need(/^[a-z0-9_]{1,12}$/.test(a.key || ''), 'BAD_PARAM', 'key: 1-12 characters a-z, 0-9, _'); return users.has(a.key) ? users.get(a.key) : null;
    case 'user.set':
      need(/^[a-z0-9_]{1,12}$/.test(a.key || ''), 'BAD_PARAM', 'key: 1-12 characters a-z, 0-9, _');
      need(JSON.stringify(a.value).length <= 16384, 'TOO_BIG', 'That is too much data to store (16 KB).');
      users.set(a.key, a.value);
      return {};
    case 'user.delete': users.delete(a.key); return {};
    case 'user.list': return [...users.keys()];
    // ----- simulator helpers (same arguments and replies as platform/sim/sim_rpc.cpp)
    case 'sim.state': {
      const tr = toTrue(M.mAz, M.mAlt);
      const rd = frameRaDec(frameNow(), tr.az, tr.alt);
      const r = {
        utc: Math.round(now() / 1000),
        axes: [0, 1].map((i) => ({ angle: i ? M.mAlt : M.mAz, motorSteps: 0, stepRate: 0, push: SIM.push[i], engaged: !M.free[i], encPresent: true })),
        optical: { az: tr.az, alt: tr.alt, altObs: tr.alt, ra: rd.ra, dec: rd.dec },
        sensors: { mirrorC: E.mirror, airC: E.air, humidity: E.rh, batteryV: E.volts, fan: E.fan, heater: E.heater },
        motorsEnabled: true, hand: SIM.hand,
      };
      if (isFinite(a.ra) && isFinite(a.dec)) {
        const h = frameAltAz(frameNow(), a.ra, a.dec);
        r.error = V.sepAzAlt(tr.az, tr.alt, h.az, h.alt) * 60;
      }
      return r;
    }
    case 'sim.pushTo': {
      need(isFinite(a.ra) && isFinite(a.dec) && a.dec >= -90 && a.dec <= 90, 'BAD_PARAM', 'ra and dec (J2000 degrees) are required');
      SIM.hand = 'pushTo';
      SIM.goal = { ra: a.ra, dec: a.dec, t0: now() };
      return {};
    }
    case 'sim.push':
      need(isFinite(a.ms) && a.ms >= 0 && a.ms <= 600000 && Math.abs(a.az || 0) <= 30 && Math.abs(a.alt || 0) <= 30, 'BAD_PARAM', 'az, alt (deg/s, |x| <= 30) and ms (0..600000) are required');
      SIM.hand = 'push';
      SIM.push = [a.az || 0, a.alt || 0];
      SIM.until = now() + a.ms;
      return {};
    case 'sim.set':
      if (a.mirrorC != null) E.mirror = a.mirrorC;
      if (a.airC != null) E.air = a.airC;
      if (a.humidity != null) E.rh = V.clamp(a.humidity, 0, 100);
      if (a.batteryV != null) E.volts = a.batteryV;
      if (Array.isArray(a.engaged)) a.engaged.forEach((e, i) => { if (typeof e === 'boolean') { M.free[i] = !e; M.slip[i] = !e && !M.userFree[i]; } });
      return {};
    case 'sim.leds': return new Array(64).fill(now() < M.ledTestUntil ? 40 : 0);
    default: throw new RpcError('UNKNOWN_METHOD', `unknown method ${m}`);
  }
}

// ---------------------------------------------------------------- HTTP
const MIME = { '.html': 'text/html; charset=utf-8', '.js': 'text/javascript; charset=utf-8', '.mjs': 'text/javascript; charset=utf-8', '.css': 'text/css; charset=utf-8', '.json': 'application/json', '.svg': 'image/svg+xml', '.png': 'image/png', '.ico': 'image/x-icon', '.txt': 'text/plain; charset=utf-8', '.csv': 'text/csv' };
const logLines = [];
const addLog = (s) => {
  logLines.push(`${new Date(now()).toISOString().slice(11, 19)} ${s}`);
  if (logLines.length > 200) logLines.shift();
};
addLog('mock telescope started');
let refuseUntil = 0;

function send(res, status, body, headers = {}, req = null) {
  let buf = Buffer.isBuffer(body) ? body : Buffer.from(typeof body === 'string' ? body : JSON.stringify(body));
  const h = { 'Cache-Control': 'no-cache', ...headers };
  if (req && /\bgzip\b/.test(req.headers['accept-encoding'] || '') && buf.length > 1024 && /json|text|javascript|css|html|csv/.test(h['Content-Type'] || '')) {
    buf = zlib.gzipSync(buf, { level: 6 });
    h['Content-Encoding'] = 'gzip';
  }
  h['Content-Length'] = buf.length;
  res.writeHead(status, h);
  res.end(buf);
}

function serveFile(req, res, file) {
  fs.readFile(file, (err, data) => {
    if (err) return send(res, 404, 'not found', { 'Content-Type': 'text/plain' });
    const etag = `"${crypto.createHash('sha1').update(data).digest('hex').slice(0, 16)}"`;
    if (req.headers['if-none-match'] === etag) {
      res.writeHead(304, { ETag: etag });
      return res.end();
    }
    const immutable = /\.[0-9a-f]{8,}\.(js|css)$/.test(file);
    send(res, 200, data, { 'Content-Type': MIME[path.extname(file)] || 'application/octet-stream', ETag: etag, 'Cache-Control': immutable ? 'max-age=31536000, immutable' : 'no-cache' }, req);
  });
}

function readBody(req) {
  return new Promise((resolve) => {
    const chunks = [];
    req.on('data', (c) => chunks.push(c));
    req.on('end', () => resolve(Buffer.concat(chunks)));
  });
}

const server = http.createServer(async (req, res) => {
  const url = new URL(req.url, 'http://x');
  const p = decodeURIComponent(url.pathname);
  if (p.startsWith('/cat/')) return serveFile(req, res, path.join(ROOT, 'data', 'catalog', path.basename(p)));
  if (p === '/api/settings.json') {
    const body = JSON.stringify({ rockerstep: 1, version: FW.version, settings, align: { mech: [], calib: A.calib }, user: Object.fromEntries(users) });
    return send(res, 200, body, { 'Content-Type': 'application/json', 'Content-Disposition': 'attachment; filename="telescope-backup.json"' }, req);
  }
  if (p === '/api/settings' && req.method === 'POST') {
    const body = await readBody(req);
    try {
      const j = JSON.parse(body.toString('utf8'));
      if (j.rockerstep !== 1 || typeof j.settings !== 'object') throw new Error('not a telescope settings file');
      settings = defaults();
      applyPatch(settings, j.settings);
      users.clear();
      for (const [k, v] of Object.entries(j.user || {})) users.set(k, v);
      addLog('settings restored from a backup file');
      send(res, 200, { ok: true }, { 'Content-Type': 'application/json' });
      setTimeout(restart, 1500);
    } catch (e) {
      send(res, 400, { ok: false, error: e.message }, { 'Content-Type': 'application/json' });
    }
    return;
  }
  if (p === '/api/ota' && req.method === 'POST') {
    const body = await readBody(req);
    if (body.length < 1024) return send(res, 400, { ok: false, error: 'That file is too small to be a firmware image.' }, { 'Content-Type': 'application/json' });
    FW.version = '0.2.1';
    addLog(`firmware update received (${body.length} bytes)`);
    send(res, 200, { ok: true }, { 'Content-Type': 'application/json' });
    setTimeout(restart, 800);
    return;
  }
  if (p === '/api/log.txt') return send(res, 200, logLines.join('\n'), { 'Content-Type': 'text/plain; charset=utf-8' }, req);
  if (p === '/api/telemetry.csv') {
    let csv = 't_s,az_err_arcsec,alt_err_arcsec,az_rate_dps,alt_rate_dps,az_enc_deg,alt_enc_deg\n';
    for (let i = 0; i < 600; i++) csv += `${(i / 10).toFixed(1)},${(Math.random() - 0.5).toFixed(2)},${(Math.random() - 0.5).toFixed(2)},0.00418,0.00102,${M.mAz.toFixed(5)},${M.mAlt.toFixed(5)}\n`;
    return send(res, 200, csv, { 'Content-Type': 'text/csv' }, req);
  }
  if (p === '/api/diag') return send(res, 200, rpc('diag.get', {}, {}), { 'Content-Type': 'application/json' }, req);
  // Static files; unknown paths get index.html (captive-portal style).
  let file = path.join(WEB, path.normalize(p).replace(/^(\.\.[/\\])+/, ''));
  if (!file.startsWith(WEB)) return send(res, 403, 'forbidden');
  if (p === '/' || !fs.existsSync(file) || fs.statSync(file).isDirectory()) file = path.join(WEB, 'index.html');
  serveFile(req, res, file);
});

// ---------------------------------------------------------------- WebSocket (RFC 6455, by hand)
const clients = new Set();
server.on('upgrade', (req, socket) => {
  if (new URL(req.url, 'http://x').pathname !== '/ws' || Date.now() < refuseUntil) {
    socket.destroy();
    return;
  }
  const key = req.headers['sec-websocket-key'];
  const accept = crypto.createHash('sha1').update(`${key}258EAFA5-E914-47DA-95CA-C5AB0DC85B11`).digest('base64');
  socket.write(`HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: ${accept}\r\n\r\n`);
  socket.setNoDelay(true);
  const client = { socket, buf: Buffer.alloc(0), jogging: false };
  clients.add(client);
  log(`ws client connected (${clients.size})`);
  sendText(client, JSON.stringify({ t: 'hello', fw: FW.version, sim: true }));
  sendText(client, JSON.stringify(stateMsg()));
  socket.on('data', (d) => {
    client.buf = Buffer.concat([client.buf, d]);
    for (;;) {
      const f = parseFrame(client.buf);
      if (!f) break;
      client.buf = client.buf.subarray(f.length);
      if (f.op === 8) {
        socket.end();
        return;
      }
      if (f.op === 9) {
        writeFrame(client, 10, f.payload);
        continue;
      }
      if (f.op === 1) onMessage(client, f.payload.toString('utf8'));
    }
  });
  const gone = () => {
    if (!clients.has(client)) return;
    clients.delete(client);
    if (client.jogging) M.jog = [0, 0];
    // A wizard motor move stops when the page that started it goes away (as the firmware).
    if (motorTest && motorTest.active && motorTest.client === client) motorTest.stopRequested = true;
    log(`ws client gone (${clients.size})`);
  };
  socket.on('close', gone);
  socket.on('error', gone);
});

function parseFrame(b) {
  if (b.length < 2) return null;
  const op = b[0] & 0x0f, masked = b[1] & 0x80;
  let len = b[1] & 0x7f, off = 2;
  if (len === 126) {
    if (b.length < 4) return null;
    len = b.readUInt16BE(2);
    off = 4;
  } else if (len === 127) {
    if (b.length < 10) return null;
    len = Number(b.readBigUInt64BE(2));
    off = 10;
  }
  const maskOff = off;
  if (masked) off += 4;
  if (b.length < off + len) return null;
  const payload = Buffer.from(b.subarray(off, off + len));
  if (masked) for (let i = 0; i < len; i++) payload[i] ^= b[maskOff + (i & 3)];
  return { op, payload, length: off + len };
}
function writeFrame(client, op, payload) {
  const len = payload.length;
  let head;
  if (len < 126) head = Buffer.from([0x80 | op, len]);
  else if (len < 65536) {
    head = Buffer.alloc(4);
    head[0] = 0x80 | op;
    head[1] = 126;
    head.writeUInt16BE(len, 2);
  } else {
    head = Buffer.alloc(10);
    head[0] = 0x80 | op;
    head[1] = 127;
    head.writeBigUInt64BE(BigInt(len), 2);
  }
  try {
    client.socket.write(Buffer.concat([head, payload]));
  } catch (e) {
    /* closed */
  }
}
const sendText = (client, s) => writeFrame(client, 1, Buffer.from(s, 'utf8'));

function onMessage(client, text) {
  let msg;
  try {
    msg = JSON.parse(text);
  } catch (e) {
    return;
  }
  const { id, m, a = {} } = msg;
  let reply;
  try {
    const r = rpc(m, a, client);
    reply = { t: 'res', id, ok: true, r: r === undefined ? {} : r };
    if (m !== 'mount.jog' && !m.startsWith('wizard.motorTestResult') && m !== 'wizard.encoders') addLog(`rpc ${m}`);
  } catch (e) {
    reply = { t: 'res', id, ok: false, code: e.code || 'ERROR', text: e.message };
  }
  sendText(client, JSON.stringify(reply));
}

setInterval(() => {
  if (!clients.size) return;
  const s = JSON.stringify(stateMsg());
  for (const c of clients) sendText(c, s);
}, 100);

function restart() {
  log('simulated restart');
  addLog('restart');
  refuseUntil = Date.now() + 2500;
  for (const c of clients) c.socket.destroy();
  clients.clear();
  M.timeValid = false;
  A.points = [];
  A.R = null;
}

server.listen(PORT, () => log(`mock telescope on http://localhost:${PORT}/ serving ${path.relative(ROOT, WEB) || '.'}${clockOffset ? ` (clock ${new Date(now()).toISOString()})` : ''}`));
