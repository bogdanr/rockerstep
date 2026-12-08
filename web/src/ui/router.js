// Hash router: "#/find?o=dso:NGC 6205". Overlays (object card, radar, control pad) are query
// parameters pushed as history entries, so the phone's Back button closes them.
import { useEffect, useState } from 'preact/hooks';

export function parse(hash = location.hash) {
  const h = hash.replace(/^#\/?/, '');
  const [p, qs] = h.split('?');
  const path = p ? p.split('/').map(decodeURIComponent) : [];
  const q = {};
  if (qs) for (const part of qs.split('&')) {
    const [k, v = ''] = part.split('=');
    if (k) q[decodeURIComponent(k)] = decodeURIComponent(v);
  }
  return { path: path.length ? path : ['find'], q };
}

export function build(path, q = {}) {
  const qs = Object.entries(q).filter(([, v]) => v != null && v !== '').map(([k, v]) => `${encodeURIComponent(k)}=${encodeURIComponent(v)}`).join('&');
  return `#/${path.map(encodeURIComponent).join('/')}${qs ? `?${qs}` : ''}`;
}

let depth = 0; // entries we pushed (so closeOverlay can go back instead of piling up)

export function go(path, q = {}) {
  const url = build(Array.isArray(path) ? path : path.split('/'), q);
  if (url === location.hash) return;
  depth++;
  history.pushState({ d: depth }, '', url);
  window.dispatchEvent(new HashChangeEvent('hashchange'));
}

export function replace(path, q = {}) {
  history.replaceState(history.state, '', build(Array.isArray(path) ? path : path.split('/'), q));
  window.dispatchEvent(new HashChangeEvent('hashchange'));
}

export function openOverlay(key, value = '1') {
  const r = parse();
  go(r.path, { ...r.q, [key]: value });
}

export function closeOverlay(key) {
  const r = parse();
  if (!(key in r.q)) return;
  if (history.state && history.state.d) {
    history.back();
  } else {
    const q = { ...r.q };
    delete q[key];
    replace(r.path, q);
  }
}

export function back(fallback = ['find']) {
  if (history.state && history.state.d) history.back();
  else replace(fallback);
}

export function useRoute() {
  const [r, setR] = useState(parse());
  useEffect(() => {
    const f = () => setR(parse());
    window.addEventListener('hashchange', f);
    window.addEventListener('popstate', f);
    return () => {
      window.removeEventListener('hashchange', f);
      window.removeEventListener('popstate', f);
    };
  }, []);
  return r;
}
