// Star identification with synthetic captures: random site and time, two (or three) bright stars or
// planets picked like a user would (brighter ones more often), a base that is level or slightly
// tilted, an unknown azimuth zero, a small altitude-zero error and ~0.2° pointing noise.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { lib, loadCatalog, rng } from './helpers.mjs';

const { identify, buildCandidates, identifyPair, alignCoords } = await lib('starid.js');
const { makeFrame } = await lib('coords.js');
const { vecAzAlt, azAltOf, mul3, rotAxis, sepVec, D2R, wrap360 } = await lib('vec.js');
const { bodyRaDec } = await lib('sky.js');
const cat = await loadCatalog();

// The true apparent horizontal vector of a candidate at time t (from the identifier's own candidate
// maths, which is checked against astropy in coords.test.mjs).
function truthVec(cands, name, k) {
  const c = cands.find((x) => x.name === name);
  return c.vecs[k];
}

// Build one scenario. Returns null when the sky does not offer enough bright objects.
function scenario(r, { tiltMax = 2, noise = 0.2, altZero = 0.5, n = 2 } = {}) {
  const site = { lat: r.uniform(-45, 62), lon: r.uniform(-180, 180), elev: 0 };
  const t1 = Date.UTC(2026, 0, 1) + r() * 365 * 86400000;
  const times = [t1];
  for (let k = 1; k < n; k++) times.push(times[k - 1] + r.uniform(45, 300) * 1000);
  // Is it night? (any time is fine for the maths, but users align at night: keep the Sun down)
  const frame = makeFrame(t1, site.lat, site.lon);
  const sun = bodyRaDec('Sun', t1, site);
  const sunH = azAltOf(mul3(frame.m, [Math.cos(sun.dec * D2R) * Math.cos(sun.ra * D2R), Math.cos(sun.dec * D2R) * Math.sin(sun.ra * D2R), Math.sin(sun.dec * D2R)]));
  if (sunH.alt > -10) return null;
  const caps = times.map((t) => ({ t, mAz: 0, mAlt: 0 }));
  const cands = buildCandidates(cat, caps, site);
  // Visible candidates at t1, weighted by brightness (users pick bright stars).
  const vis = cands.filter((c) => c.alts.every((a) => a > 15));
  if (vis.length < n) return null;
  const pick = () => {
    const w = vis.map((c) => Math.pow(10, -0.4 * c.mag));
    let x = r() * w.reduce((a, b) => a + b, 0);
    for (let i = 0; i < vis.length; i++) if ((x -= w[i]) <= 0) return vis[i];
    return vis[vis.length - 1];
  };
  const chosen = [];
  for (let tries = 0; chosen.length < n && tries < 200; tries++) {
    const c = pick();
    if (chosen.includes(c)) continue;
    // Users are asked for stars far apart; accept anything at least 10° from the others.
    if (chosen.some((o, k) => sepVec(o.vecs[k], c.vecs[chosen.length]) < 10)) continue;
    chosen.push(c);
  }
  if (chosen.length < n) return null;
  // Mount frame: unknown azimuth zero, small tilt about a random horizontal axis.
  const azOff = r.uniform(0, 360);
  const tilt = r.uniform(0, tiltMax), tdir = r.uniform(0, 360);
  const R = rotAxis([Math.cos(tdir * D2R), Math.sin(tdir * D2R), 0], tilt);
  const altErr = r.uniform(-altZero, altZero);
  chosen.forEach((c, k) => {
    const v = mul3(R, truthVec(cands, c.name, k));
    const h = azAltOf(v);
    const nAlt = r.normal() * noise, nAz = (r.normal() * noise) / Math.max(Math.cos(h.alt * D2R), 0.2);
    caps[k].mAz = wrap360(h.az + azOff + nAz);
    caps[k].mAlt = h.alt + altErr + nAlt;
  });
  return { site, caps, truth: chosen.map((c) => c.name) };
}

function runTrials(seed, count, opts) {
  const r = rng(seed);
  const stats = { trials: 0, confidentRight: 0, confidentWrong: 0, ambiguousTop3: 0, missed: 0, wrongExamples: [] };
  while (stats.trials < count) {
    const sc = scenario(r, opts);
    if (!sc) continue;
    stats.trials++;
    const res = identify(cat, sc.caps, sc.site, opts.model ? { model: opts.model } : {});
    const names = (x) => x.stars.map((s) => s.name).join('+');
    const truth = sc.truth.join('+');
    if (res.confident) {
      if (names(res.ranked[0]) === truth) stats.confidentRight++;
      else {
        stats.confidentWrong++;
        if (stats.wrongExamples.length < 5) stats.wrongExamples.push(`${truth} -> ${names(res.ranked[0])}`);
      }
    } else if (res.ranked.slice(0, 3).some((x) => names(x) === truth)) stats.ambiguousTop3++;
    else stats.missed++;
  }
  return stats;
}

const pct = (a, b) => `${((100 * a) / b).toFixed(1)}%`;
function report(label, s) {
  console.log(`# ${label}: ${s.trials} trials: auto-identified ${pct(s.confidentRight, s.trials)}, ` +
    `user picks from top 3 ${pct(s.ambiguousTop3, s.trials)}, confidently wrong ${pct(s.confidentWrong, s.trials)}, ` +
    `missed ${pct(s.missed, s.trials)}${s.wrongExamples.length ? ` (e.g. ${s.wrongExamples.join(', ')})` : ''}`);
}

test('two stars, level base (tilt < 0.5°), 0.2° noise', () => {
  const s = runTrials(11, 1500, { tiltMax: 0.5, noise: 0.2 });
  report('two stars, level base', s);
  assert.ok(s.confidentRight / s.trials > 0.85, 'auto-identification rate');
  assert.ok(s.confidentWrong / s.trials < 0.005, 'confidently wrong rate');
  assert.ok((s.confidentRight + s.ambiguousTop3) / s.trials > 0.99, 'right answer offered');
});

test('two stars, slightly tilted base (up to 3°), 0.2° noise', () => {
  const s = runTrials(12, 1500, { tiltMax: 3, noise: 0.2 });
  report('two stars, tilted base', s);
  assert.ok(s.confidentRight / s.trials > 0.8);
  assert.ok(s.confidentWrong / s.trials < 0.005);
  assert.ok((s.confidentRight + s.ambiguousTop3) / s.trials > 0.99);
});

test('three stars resolve almost everything', () => {
  const s = runTrials(13, 500, { tiltMax: 2, noise: 0.2, n: 3 });
  report('three stars', s);
  assert.ok(s.confidentRight / s.trials > 0.95);
  assert.ok(s.confidentWrong / s.trials < 0.005);
});

test('stress: 0.4° noise, altitude zero off by up to 1.5°, tilt up to 4°', () => {
  const s = runTrials(14, 800, { tiltMax: 4, noise: 0.4, altZero: 1.5 });
  report('stress (beyond the design conditions; the app asks the user to confirm and to check with a third star)', s);
  assert.ok(s.confidentWrong / s.trials < 0.04);
  assert.ok((s.confidentRight + s.ambiguousTop3) / s.trials > 0.9);
});

test('for comparison: the plain docs/api.md scoring', () => {
  const s = runTrials(11, 600, { tiltMax: 0.5, noise: 0.2, model: 'spec' });
  report('plain section-6 scoring, level base', s);
  assert.ok(s.trials > 0);
});

test('Vega and Arcturus from Bucharest are found, with the coordinates for align.add', () => {
  const site = { lat: 44.43, lon: 26.1, elev: 80 };
  const t1 = Date.UTC(2026, 5, 15, 21, 0, 0);
  const caps = [{ t: t1 }, { t: t1 + 120000 }];
  const cands = buildCandidates(cat, caps, site);
  const vega = cands.find((c) => c.name === 'Vega'), arct = cands.find((c) => c.name === 'Arcturus');
  // Mount: azimuth zero 123° off, no tilt, exact.
  caps[0].mAz = wrap360(vega.azs[0] + 123); caps[0].mAlt = vega.alts[0];
  caps[1].mAz = wrap360(arct.azs[1] + 123); caps[1].mAlt = arct.alts[1];
  const res = identifyPair(caps, cands);
  assert.ok(res.confident);
  assert.deepEqual(res.ranked[0].stars.map((s) => s.name), ['Vega', 'Arcturus']);
  const a = alignCoords(res.ranked[0].stars[0], 0);
  assert.ok(Math.abs(a.ra - 279.23) < 0.05 && Math.abs(a.dec - 38.78) < 0.05 && a.name === 'Vega');
});

test('companion rows are merged (Capella appears once)', () => {
  const site = { lat: 44.43, lon: 26.1 };
  const cands = buildCandidates(cat, [{ t: Date.UTC(2026, 11, 8, 21) }], site);
  const near = cands.filter((c) => Math.abs(c.ra - 79.17) < 0.05 && Math.abs(c.dec - 46.0) < 0.05);
  assert.equal(near.length, 1);
});
