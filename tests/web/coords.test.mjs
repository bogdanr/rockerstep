import { test } from 'node:test';
import assert from 'node:assert/strict';
import { lib, fixture } from './helpers.mjs';

const { gmst, makeFrame, frameAltAz, frameRaDec, refraction, trueAlt, nextTransit, hourAngle, applyProperMotion, J2000_MS } = await lib('coords.js');
const { sepAzAlt, wrap180, vecAzAlt, azAltOf, vecRaDec, raDecOf, sepVec } = await lib('vec.js');

test('GMST matches astropy within 1 s of time (UT1 ~ UTC)', () => {
  for (const c of fixture('astropy_altaz.json').cases) {
    const d = Math.abs(wrap180(gmst(c.ms) - c.gmst));
    assert.ok(d < 1 / 240, `gmst off by ${d * 240} s`);
  }
});

test('J2000 -> alt/az matches astropy (ICRS -> AltAz) within 1 arcminute', () => {
  let worst = 0;
  for (const c of fixture('astropy_altaz.json').cases) {
    const f = makeFrame(c.ms, c.lat, c.lon);
    const h = frameAltAz(f, c.ra, c.dec);
    const err = sepAzAlt(h.az, h.alt, c.az, c.alt) * 60;
    worst = Math.max(worst, err);
    assert.ok(err < 1, `case ${JSON.stringify(c)}: ${err.toFixed(2)}′`);
  }
  assert.ok(worst > 0.01, 'suspiciously exact');
});

test('alt/az -> J2000 is the inverse', () => {
  const f = makeFrame(Date.UTC(2026, 11, 8, 20), 44.43, 26.1);
  for (const [ra, dec] of [[0, 0], [250.42, 36.46], [83.8, -5.4], [359.9, 89.2], [10, -60]]) {
    const h = frameAltAz(f, ra, dec);
    const back = frameRaDec(f, h.az, h.alt);
    const d = sepVec(vecRaDec(ra, dec), vecRaDec(back.ra, back.dec));
    assert.ok(d < 1e-9, `${ra},${dec}: ${d}`);
  }
});

test('vector round trips', () => {
  for (const [az, alt] of [[0, 0], [90, 45], [359.5, -10], [180, 89.9]]) {
    const r = azAltOf(vecAzAlt(az, alt));
    assert.ok(Math.abs(wrap180(r.az - az)) < 1e-9 && Math.abs(r.alt - alt) < 1e-9);
  }
  const r = raDecOf(vecRaDec(123.4, -45.6));
  assert.ok(Math.abs(r.ra - 123.4) < 1e-9 && Math.abs(r.dec + 45.6) < 1e-9);
});

test('refraction: ~34′ at the horizon, ~1′ at 45°, invertible', () => {
  assert.ok(Math.abs(refraction(0) * 60 - 29) < 6, `horizon ${refraction(0) * 60}`);
  assert.ok(Math.abs(refraction(45) * 60 - 1.0) < 0.15);
  assert.ok(refraction(90) * 60 < 0.05);
  for (const a of [0.5, 5, 20, 60]) assert.ok(Math.abs(trueAlt(a + refraction(a)) - a) < 1e-4);
});

test('next transit is when the hour angle is zero', () => {
  const ms = Date.UTC(2026, 11, 8, 18);
  const t = nextTransit(250.42, 36.46, ms, 26.1);
  assert.ok(t > ms && t - ms < 86400000);
  assert.ok(Math.abs(hourAngle(250.42, 36.46, t, 26.1)) < 0.01);
});

test('proper motion: Arcturus moves ~1′ from J2000 to 2026', () => {
  const p = applyProperMotion(213.9154, 19.1824, -1093, -1999, J2000_MS + 26 * 365.25 * 86400000);
  const d = sepVec(vecRaDec(213.9154, 19.1824), vecRaDec(p.ra, p.dec)) * 60;
  assert.ok(d > 0.9 && d < 1.1, `${d}`);
});
