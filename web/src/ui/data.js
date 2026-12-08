// Loading and syncing data: settings, alignment status, system info, user data (lists, logbook,
// horizon, prefs) and the catalogues (lazy, after first paint, from the HTTP cache).
import { useMemo } from 'preact/hooks';
import { store, update, useStore, toast } from './store.js';
import { call, on } from './conn.js';
import { buildCatalog } from '../lib/catalog.js';
import { buildSearchIndex } from '../lib/search.js';
import { starDesigMap, makeContext } from '../lib/tonight.js';
import { normalizeHorizon, horizonTable } from '../lib/horizon.js';
import { makeFrame } from '../lib/coords.js';

const USER_KEYS = ['lists', 'log', 'horizon', 'prefs'];

export async function refreshSettings() {
  const s = await call('settings.get');
  update({ settings: s });
  try {
    localStorage.setItem('dob.site', JSON.stringify(s.site));
  } catch (e) {
    /* ignore */
  }
  return s;
}
export async function refreshAlign() {
  const a = await call('align.status');
  update({ align: a });
  return a;
}

// settings.set with a partial object; updates the store and reports warnings.
// WiFi networks around the telescope. The scan runs in the background on the telescope: start it,
// then ask again about once a second while it runs (at most ~12 s), showing what is known so far.
// Hidden networks are left out, the strongest of the same name is kept, strongest first.
export async function scanWifi(onUpdate = () => {}) {
  const tidy = (list) => {
    const best = new Map();
    for (const n of list || []) if (n.ssid && !(best.get(n.ssid)?.rssi >= n.rssi)) best.set(n.ssid, n);
    return [...best.values()].sort((a, b) => b.rssi - a.rssi);
  };
  let r = await call('wifi.scan', { start: true });
  const t0 = Date.now();
  while (r.scanning && Date.now() - t0 < 12000) {
    if (r.networks?.length) onUpdate(tidy(r.networks));
    await new Promise((res) => setTimeout(res, 1000));
    r = await call('wifi.scan', { start: false });
  }
  return tidy(r.networks);
}

export async function saveSettings(patch) {
  const r = await call('settings.set', patch);
  update({ settings: r.settings });
  if (r.warnings) toast(r.warnings.replace(/;\s*$/, ''), { error: true, ms: 6000 });
  return r.settings;
}

export async function saveUser(key, value) {
  await call('user.set', { key, value });
  update({ user: { ...store.user, [key]: value } });
}

async function loadUser() {
  const user = { ...store.user };
  await Promise.all(USER_KEYS.map(async (k) => {
    try {
      user[k] = await call('user.get', { key: k });
    } catch (e) {
      /* keep */
    }
  }));
  // Logbook archives (log1, log2, ...) are loaded on demand by the logbook page.
  update({ user });
}

export function startSync() {
  on('open', async () => {
    try {
      const [sys] = await Promise.all([call('system.info'), refreshSettings(), refreshAlign()]);
      update({ sys });
      loadUser();
    } catch (e) {
      /* the reconnect will try again */
    }
  });
  // Keep alignment status fresh when the summary in the state message changes.
  let lastAlignKey = '';
  on('state', (st) => {
    const a = st.align || {};
    const key = `${a.aligned}|${a.points}|${a.rms}|${a.calibrated}|${a.sameSpot}`;
    if (key !== lastAlignKey) {
      lastAlignKey = key;
      if (store.align) refreshAlign().catch(() => {});
    }
  });
}

// ---------- catalogues
export async function loadCatalogs() {
  if (store.catStatus === 'loading' || store.catStatus === 'ready') return;
  update({ catStatus: 'loading' });
  try {
    // One file at a time: the link is bandwidth-bound anyway, and the telescope has few sockets
    // (parallel requests from one phone could crowd out other apps). Each file is retried.
    const get = async (f) => {
      for (let attempt = 0; ; attempt++) {
        try {
          const r = await fetch(`/cat/${f}`, { cache: 'default' });
          if (!r.ok) throw new Error(`${f}: HTTP ${r.status}`);
          return await r.json();
        } catch (e) {
          if (attempt >= 3) throw e;
          await new Promise((res) => setTimeout(res, 800 * (attempt + 1)));
        }
      }
    };
    const lines = await get('lines.json');
    const stars = await get('stars.json');
    const dso = await get('dso.json');
    const alias = await get('dso_alias.json');
    const cat = buildCatalog({ stars, dso, alias, lines });
    cat.starByDesig = starDesigMap(cat.stars);
    cat.index = buildSearchIndex(cat);
    update({ cat, catStatus: 'ready' });
  } catch (e) {
    update({ catStatus: 'error', catError: e.message });
    setTimeout(() => {
      update({ catStatus: 'idle' });
      loadCatalogs();
    }, 5000);
  }
}

// ---------- derived helpers
export function siteOf(s = store) {
  if (s.settings && s.settings.site) return s.settings.site;
  try {
    const cached = JSON.parse(localStorage.getItem('dob.site') || 'null');
    if (cached && isFinite(cached.lat)) return cached;
  } catch (e) {
    /* ignore */
  }
  return null;
}

export function useSite() {
  return useStore((s) => {
    const site = siteOf(s);
    return site ? { lat: site.lat, lon: site.lon, elev: site.elev || 0, name: site.name } : null;
  });
}

// The user's horizon as a function az -> alt (includes the mount's flat horizon setting).
export function useHorizon() {
  const { pts, flat } = useStore((s) => ({ pts: s.user.horizon, flat: s.settings?.mount?.horizonAlt ?? 0 }));
  return useMemo(() => {
    const p = normalizeHorizon(pts || []);
    const fn = horizonTable(p, flat);
    fn.points = p;
    fn.flat = flat;
    return fn;
  }, [pts, flat]);
}

export function useSeen() {
  const log = useStore((s) => s.user.log);
  return useMemo(() => new Set((Array.isArray(log) ? log : []).map((e) => e.key)), [log]);
}

// Sky context for lists and cards at time `ms` (recomputed when inputs change).
export function useSkyContext(ms) {
  const site = useSite();
  const horizon = useHorizon();
  const seen = useSeen();
  return useMemo(() => (site ? makeContext({ ms, site, horizonFn: horizon, seen }) : null), [ms, site && site.lat, site && site.lon, horizon, seen]);
}

export function frameNow(site, ms = Date.now()) {
  return makeFrame(ms, site.lat, site.lon);
}

// Field of view of the current eyepiece (radius, degrees) and its name.
export function eyepieceOf(s = store) {
  const o = s.settings && s.settings.optics;
  if (!o) return { name: 'eyepiece', radius: s.st?.field ?? 0.43 };
  const ep = o.eyepieces && o.eyepieces[o.eyepiece];
  return { name: ep ? ep.name : 'eyepiece', radius: s.st?.field ?? o.fieldRadius ?? 0.43, mag: ep ? o.focal / ep.focal : null };
}
