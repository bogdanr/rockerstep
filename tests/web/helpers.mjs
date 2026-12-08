// Shared helpers for the web unit tests (node --test tests/web/).
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, join } from 'node:path';

export const ROOT = join(dirname(fileURLToPath(import.meta.url)), '..', '..');
export const lib = (name) => import(join(ROOT, 'web', 'src', 'lib', name));

let catalogCache = null;
export async function loadCatalog() {
  if (catalogCache) return catalogCache;
  const { buildCatalog } = await lib('catalog.js');
  const read = (f) => JSON.parse(readFileSync(join(ROOT, 'data', 'catalog', f), 'utf8'));
  catalogCache = buildCatalog({
    stars: read('stars.json'), dso: read('dso.json'), alias: read('dso_alias.json'), lines: read('lines.json'),
  }, Date.UTC(2026, 11, 8));
  return catalogCache;
}

export function fixture(name) {
  return JSON.parse(readFileSync(join(ROOT, 'tests', 'web', 'fixtures', name), 'utf8'));
}

// Small deterministic PRNG (mulberry32) so failures are reproducible.
export function rng(seed) {
  let a = seed >>> 0;
  const next = () => {
    a = (a + 0x6d2b79f5) >>> 0;
    let t = a;
    t = Math.imul(t ^ (t >>> 15), t | 1);
    t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
  next.uniform = (lo, hi) => lo + (hi - lo) * next();
  next.normal = () => {
    const u = Math.max(next(), 1e-12), v = next();
    return Math.sqrt(-2 * Math.log(u)) * Math.cos(2 * Math.PI * v);
  };
  return next;
}
