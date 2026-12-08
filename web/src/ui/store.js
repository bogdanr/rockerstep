// A tiny global store with selector subscriptions (no framework state in the hot path: the state
// message arrives 10 times a second and only components whose selected slice changed re-render).
import { useEffect, useRef, useState, useReducer } from 'preact/hooks';

const listeners = new Set();
export const store = {
  conn: { status: 'connecting', since: Date.now(), fw: null, sim: false, everOpen: false },
  st: null, // last state message
  settings: null,
  align: null, // align.status
  sys: null, // system.info
  user: { lists: null, log: null, horizon: null, prefs: null },
  cat: null, // catalogue + search index
  catStatus: 'idle',
  prefs: loadPrefs(),
  toast: null,
  dismissed: {}, // alert code -> true
};

function loadPrefs() {
  const def = { theme: 'night', dim: 0.85, vibrate: true, chartLabels: true, chartDso: true, chartLines: true };
  try {
    const p = { ...def, ...JSON.parse(localStorage.getItem('dob.prefs') || '{}') };
    if (p.theme !== 'night' && p.theme !== 'dark') p.theme = p.theme === 'day' ? 'dark' : 'night';
    return p;
  } catch (e) {
    return def;
  }
}

let scheduled = false;
export function update(patch) {
  Object.assign(store, typeof patch === 'function' ? patch(store) : patch);
  if (!scheduled) {
    scheduled = true;
    queueMicrotask(() => {
      scheduled = false;
      for (const l of [...listeners]) l();
    });
  }
}

export function subscribe(fn) {
  listeners.add(fn);
  return () => listeners.delete(fn);
}

function shallowEqual(a, b) {
  if (Object.is(a, b)) return true;
  if (!a || !b || typeof a !== 'object' || typeof b !== 'object') return false;
  if (Array.isArray(a) !== Array.isArray(b)) return false;
  const ka = Object.keys(a), kb = Object.keys(b);
  if (ka.length !== kb.length) return false;
  for (const k of ka) if (!Object.is(a[k], b[k])) return false;
  return true;
}

// Re-render when selector(store) changes (shallow compare).
export function useStore(selector) {
  const sel = useRef(selector);
  sel.current = selector;
  const [, force] = useReducer((x) => x + 1, 0);
  const last = useRef();
  last.current = selector(store);
  useEffect(() => subscribe(() => {
    const next = sel.current(store);
    if (!shallowEqual(next, last.current)) {
      last.current = next;
      force();
    }
  }), []);
  return last.current;
}

export function setPrefs(patch) {
  const prefs = { ...store.prefs, ...patch };
  try {
    localStorage.setItem('dob.prefs', JSON.stringify(prefs));
  } catch (e) {
    /* private mode */
  }
  update({ prefs });
  applyTheme(prefs);
}

// The theme on screen: the user's choice ('night' = red, or 'dark'), unless a screen forces one
// (the setup wizard is always Dark: it is done in daylight, not just before observing).
let forced = null;
export function forceTheme(theme) {
  if (forced === theme) return;
  forced = theme;
  applyTheme();
}
export function applyTheme(prefs = store.prefs) {
  const theme = forced || (prefs.theme === 'dark' ? 'dark' : 'night');
  const root = document.documentElement;
  root.className = theme;
  root.style.setProperty('--dim', String(prefs.dim ?? 0.85));
  const meta = document.querySelector('meta[name="theme-color"]');
  if (meta) meta.setAttribute('content', '#000000');
}

let toastTimer = 0;
export function toast(text, { error = false, ms = 3500 } = {}) {
  clearTimeout(toastTimer);
  update({ toast: { text, error, id: Date.now() } });
  toastTimer = setTimeout(() => update({ toast: null }), ms);
}

// Periodic re-render (clock-driven views).
export function useTick(ms) {
  const [t, setT] = useState(Date.now());
  useEffect(() => {
    const id = setInterval(() => setT(Date.now()), ms);
    return () => clearInterval(id);
  }, [ms]);
  return t;
}
