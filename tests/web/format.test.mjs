import { test } from 'node:test';
import assert from 'node:assert/strict';
import { lib } from './helpers.mjs';

const f = await lib('format.js');

test('RA', () => {
  assert.equal(f.fmtRA(250.42), '16h 41m 41s');
  assert.equal(f.fmtRA(0), '0h 00m 00s');
  assert.equal(f.fmtRA(359.9999), '0h 00m 00s'); // rounds up and wraps
  assert.equal(f.fmtRA(83.822, { seconds: false }), '5h 35m');
  assert.equal(f.fmtRA(null), '—');
});

test('Dec', () => {
  assert.equal(f.fmtDec(36.4603), '+36° 27′ 37″');
  assert.equal(f.fmtDec(-5.391), '−5° 23′ 28″');
  assert.equal(f.fmtDec(-0.5, { seconds: false }), '−0° 30′');
  assert.equal(f.fmtDec(89.99999), '+90° 00′ 00″');
});

test('degrees and angles', () => {
  assert.equal(f.fmtDeg(55.31), '55.3°');
  assert.equal(f.fmtDeg(-0.04), '0.0°');
  assert.equal(f.fmtSignedDeg(2.44), '+2.4°');
  assert.equal(f.fmtAngle(12.3), '12°');
  assert.equal(f.fmtAngle(-4.25), '4.3°');
  assert.equal(f.fmtAngle(0.42), '25′');
  assert.equal(f.fmtAngle(0.005), '18″');
  assert.equal(f.fmtArcmin(3.24), '3.2′');
  assert.equal(f.fmtArcmin(0.4), '24″');
  assert.equal(f.fmtArcmin(75), '1.3°');
});

test('sizes and magnitudes', () => {
  assert.equal(f.fmtSize(16.5), '17′');
  assert.equal(f.fmtSize(1.27, 1.0), '1.3′ × 1.0′');
  assert.equal(f.fmtSize(177.8, 69.8), '3.0° × 1.2°');
  assert.equal(f.fmtSize(0.4), '24″');
  assert.equal(f.fmtSize(10, 9.5), '10′');
  assert.equal(f.fmtMag(-1.44), 'mag −1.4');
  assert.equal(f.fmtMag(5.8), 'mag 5.8');
});

test('durations', () => {
  assert.equal(f.fmtDuration(0), '0 min');
  assert.equal(f.fmtDuration(45), '45 min');
  assert.equal(f.fmtDuration(80), '1 h 20 min');
  assert.equal(f.fmtDuration(120), '2 h');
  assert.equal(f.fmtUptime(42), '42 s');
  assert.equal(f.fmtUptime(3 * 86400 + 4 * 3600 + 5), '3 d 4 h');
});

test('clock time with an explicit offset', () => {
  const ms = Date.UTC(2026, 11, 8, 21, 40);
  assert.equal(f.fmtTime(ms, 120), '23:40');
  assert.equal(f.fmtTime(ms, -300), '16:40');
  assert.equal(f.fmtDate(ms, 120), '8 Dec 2026');
});

test('directions in words', () => {
  assert.equal(f.compassWord(0), 'north');
  assert.equal(f.compassWord(130), 'south-east');
  assert.equal(f.compass16(350), 'N');
  assert.equal(f.compass16(200), 'SSW');
  assert.equal(f.skyPlace(180, 65), 'high in the south');
  assert.equal(f.skyPlace(270, 12), 'low in the west');
  assert.equal(f.skyPlace(90, 35), 'in the east');
  assert.equal(f.skyPlace(0, 85), 'overhead');
  assert.equal(f.skyPlace(0, -3), 'below the horizon');
});

test('typed coordinates', () => {
  assert.deepEqual(f.parseLatLon('44.43, 26.1'), { lat: 44.43, lon: 26.1 });
  const a = f.parseLatLon("44°25'48\"N 26°06'E");
  assert.ok(Math.abs(a.lat - 44.43) < 1e-9 && Math.abs(a.lon - 26.1) < 1e-9);
  const b = f.parseLatLon('33 52 S, 151 12 E');
  assert.ok(Math.abs(b.lat + 33.8667) < 1e-3 && Math.abs(b.lon - 151.2) < 1e-9);
  assert.deepEqual(f.parseLatLon('-33.9 18.4'), { lat: -33.9, lon: 18.4 });
  const c = f.parseLatLon('40.7 N, 74.0 W');
  assert.ok(Math.abs(c.lat - 40.7) < 1e-9 && Math.abs(c.lon + 74) < 1e-9);
  assert.equal(f.parseLatLon('95, 10'), null);
  assert.equal(f.parseLatLon('hello'), null);
});
