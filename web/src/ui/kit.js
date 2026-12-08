// Small UI building blocks.
import { useState, useEffect, useRef } from 'preact/hooks';
import { html, Icon } from './html.js';
import { store, update, useStore } from './store.js';

// A button that runs an async action, shows progress and puts the error right under itself.
export function Action({ onClick, children, cls = '', disabled, icon, busyText, title, confirm }) {
  const [busy, setBusy] = useState(false);
  const [err, setErr] = useState(null);
  const mounted = useRef(true);
  useEffect(() => () => (mounted.current = false), []);
  const run = async (e) => {
    e && e.preventDefault();
    if (busy) return;
    if (confirm && !(await askConfirm(confirm))) return;
    setErr(null);
    setBusy(true);
    try {
      await onClick();
    } catch (ex) {
      if (mounted.current) setErr(ex && ex.message ? ex.message : String(ex));
    } finally {
      if (mounted.current) setBusy(false);
    }
  };
  return html`<div class=${'action ' + (cls.includes('wide') || cls.includes('go') ? 'wide-wrap' : '')} style=${cls.includes('wide') || cls.includes('go') ? 'grid-column:1/-1' : ''}>
    <button class=${'btn ' + cls} disabled=${disabled || busy} onClick=${run} title=${title || ''} style=${cls.includes('wide') ? 'width:100%' : ''}>
      ${icon && html`<${Icon} name=${icon} />`}${busy && busyText ? busyText : children}
    </button>
    ${err && html`<p class="f-err" role="alert">${err}</p>`}
  </div>`;
}

export function Seg({ value, options, onChange, label }) {
  return html`<div class="seg" role="group" aria-label=${label || ''}>
    ${options.map(([v, text]) => html`<button type="button" aria-pressed=${String(v === value)} onClick=${() => onChange(v)}>${text}</button>`)}
  </div>`;
}

export function Chips({ value, options, onChange }) {
  return html`<div class="chips">
    ${options.map(([v, text]) => html`<button type="button" class="chip" aria-pressed=${String(v === value)} onClick=${() => onChange(v)}>${text}</button>`)}
  </div>`;
}

export function Toggle({ on, onChange, label, help, disabled }) {
  return html`<label class="toggle" style=${disabled ? 'opacity:.5' : ''}>
    <span class="t-text">${label}${help && html`<small>${help}</small>`}</span>
    <input type="checkbox" checked=${!!on} disabled=${disabled} onChange=${(e) => onChange(e.target.checked)} style="position:absolute;opacity:0;width:1px;height:1px" />
    <span class=${'switch' + (on ? ' on' : '')} aria-hidden="true"></span>
  </label>`;
}

export function Slider({ value, min, max, step = 1, onChange, onInput, fmt, label }) {
  const [v, setV] = useState(value);
  useEffect(() => setV(value), [value]);
  return html`<label class="field">
    ${label && html`<span class="f-label">${label}</span>`}
    <span class="slider-row">
      <input type="range" min=${min} max=${max} step=${step} value=${v}
        onInput=${(e) => { const x = Number(e.target.value); setV(x); onInput && onInput(x); }}
        onChange=${(e) => onChange && onChange(Number(e.target.value))} />
      <output>${fmt ? fmt(v) : v}</output>
    </span>
  </label>`;
}

// Number or text input with unit, help and validation. Commits on blur/enter.
export function Field({ label, value, onCommit, type = 'number', unit, help, min, max, step, placeholder, inputmode, autocomplete, err }) {
  const [text, setText] = useState(value == null ? '' : String(value));
  const [bad, setBad] = useState(null);
  useEffect(() => setText(value == null ? '' : String(value)), [value]);
  const commit = () => {
    if (type === 'number') {
      const n = Number(text.replace(',', '.'));
      if (text.trim() === '' || !isFinite(n)) return setBad('Enter a number.');
      if (min != null && n < min) return setBad(`At least ${min}.`);
      if (max != null && n > max) return setBad(`At most ${max}.`);
      setBad(null);
      if (n !== value) onCommit(n);
    } else {
      setBad(null);
      if (text !== value) onCommit(text);
    }
  };
  return html`<label class="field">
    <span class="f-label"><span>${label}</span></span>
    <span class="input-wrap">
      <input type=${type === 'number' ? 'text' : type} inputmode=${inputmode || (type === 'number' ? 'decimal' : undefined)} value=${text} placeholder=${placeholder || ''}
        autocomplete=${autocomplete || 'off'} step=${step} onInput=${(e) => setText(e.target.value)} onBlur=${commit}
        onKeyDown=${(e) => e.key === 'Enter' && e.target.blur()} />
      ${unit && html`<span class="unit">${unit}</span>`}
    </span>
    ${(bad || err) && html`<span class="f-err">${bad || err}</span>`}
    ${help && html`<span class="f-help">${help}</span>`}
  </label>`;
}

// A choice list rendered as a segmented control or a list of chips (no native <select>: in night
// mode the system popup would be bright).
export function Pick({ label, value, options, onChange, help }) {
  return html`<div class="field">
    <span class="f-label">${label}</span>
    ${options.length <= 4 ? html`<${Seg} value=${value} options=${options} onChange=${onChange} label=${label} />` : html`<${Chips} value=${value} options=${options} onChange=${onChange} />`}
    ${help && html`<span class="f-help">${help}</span>`}
  </div>`;
}

export function Sheet({ onClose, children, full, label }) {
  useEffect(() => {
    const k = (e) => e.key === 'Escape' && onClose();
    window.addEventListener('keydown', k);
    return () => window.removeEventListener('keydown', k);
  }, [onClose]);
  return html`<div class="sheet" role="dialog" aria-modal="true" aria-label=${label || ''}>
    <div class="sheet-backdrop" onClick=${onClose}></div>
    <div class=${'sheet-panel' + (full ? ' full' : '')}>${!full && html`<div class="grabber"></div>`}${children}</div>
  </div>`;
}

export function PageTitle({ title, onBack, children }) {
  return html`<div class="page-title">
    ${onBack && html`<button class="icon-btn" onClick=${onBack} aria-label="Back"><${Icon} name="back" /></button>`}
    <h1>${title}</h1>${children}
  </div>`;
}

export function MenuItem({ icon, title, sub, onClick, right }) {
  return html`<li><button class="menu-item" onClick=${onClick}>
    ${icon && html`<span class="mi-icon"><${Icon} name=${icon} /></span>`}
    <span class="mi-text"><b>${title}</b>${sub && html`<small>${sub}</small>`}</span>
    ${right}<span class="chev"><${Icon} name="chev" size="18" /></span>
  </button></li>`;
}

export function KV({ rows }) {
  return html`<dl class="kv">${rows.filter(Boolean).map(([k, v]) => html`<dt>${k}</dt><dd>${v}</dd>`)}</dl>`;
}

// The sky seen from above: centre = overhead, ring = horizon, north at the top, east to the left
// (as on a planisphere held over your head). Shows where an object is, and optionally the scope.
export function SkyDot({ az, alt, scope, size = 34, horizon }) {
  const r = size / 2 - 2;
  const c = size / 2;
  const pos = (a, h) => {
    const rr = (r * (90 - Math.max(-10, Math.min(90, h)))) / 90;
    const t = (a * Math.PI) / 180;
    return [c - rr * Math.sin(t), c - rr * Math.cos(t)];
  };
  const below = alt == null || alt < 0;
  const [x, y] = alt == null ? [c, c] : pos(az, Math.max(alt, 0));
  // The part of the sky hidden by the local horizon: a ring between the edge and the horizon line.
  let hz = null;
  if (horizon) {
    const pts = [];
    for (let a = 0; a <= 360; a += 10) {
      const [px, py] = pos(a, Math.max(0, horizon(a)));
      pts.push(`${px.toFixed(1)} ${py.toFixed(1)}`);
    }
    hz = `M${c - r} ${c}a${r} ${r} 0 1 0 ${2 * r} 0a${r} ${r} 0 1 0 ${-2 * r} 0Z M${pts.join(' L')}Z`;
  }
  return html`<svg class="skydot" width=${size} height=${size} viewBox=${`0 0 ${size} ${size}`} aria-hidden="true">
    <circle class="sd-ring" cx=${c} cy=${c} r=${r} />
    ${size >= 60 && html`<circle class="sd-mid" cx=${c} cy=${c} r=${(r * 60) / 90} /><circle class="sd-mid" cx=${c} cy=${c} r=${(r * 30) / 90} /><text class="sd-n" x=${c} y=${8}>N</text>`}
    ${hz && html`<path class="sd-hz" d=${hz} fill-rule="evenodd" />`}
    ${scope && scope.alt != null && html`<circle class="sd-scope" cx=${pos(scope.az, scope.alt)[0]} cy=${pos(scope.az, scope.alt)[1]} r=${Math.max(3, size / 14)} />`}
    ${alt != null && html`<circle class=${'sd-obj' + (below ? ' below' : '')} cx=${x} cy=${y} r=${Math.max(2.5, size / 12)} />`}
  </svg>`;
}

// --------- confirm dialog (in-app: native dialogs are bright in night mode)
let confirmResolve = null;
export function askConfirm({ title, text, ok = 'OK', cancel = 'Cancel', danger }) {
  return new Promise((resolve) => {
    confirmResolve = resolve;
    update({ dialog: { title, text, ok, cancel, danger } });
  });
}
export function DialogHost() {
  const d = useStore((s) => s.dialog);
  if (!d) return null;
  const done = (v) => {
    update({ dialog: null });
    confirmResolve && confirmResolve(v);
    confirmResolve = null;
  };
  return html`<div class="dialog" role="alertdialog" aria-modal="true" onClick=${(e) => e.target === e.currentTarget && done(false)}>
    <div class="dialog-box">
      <h2>${d.title}</h2>
      ${d.text && html`<p class="soft">${d.text}</p>`}
      <div class="row-btns">
        <button class="btn" onClick=${() => done(false)}>${d.cancel}</button>
        <button class=${'btn ' + (d.danger ? 'primary' : 'primary')} onClick=${() => done(true)}>${d.ok}</button>
      </div>
    </div>
  </div>`;
}

export function ToastHost() {
  const t = useStore((s) => s.toast);
  if (!t) return null;
  return html`<div class="toast-wrap" aria-live="polite"><div class=${'toast' + (t.error ? ' err' : '')}>${t.text}</div></div>`;
}

export function Steps({ n, i }) {
  return html`<div class="steps" aria-label=${`Step ${i + 1} of ${n}`}>${Array.from({ length: n }, (_, k) => html`<i class=${k < i ? 'done' : k === i ? 'now' : ''}></i>`)}</div>`;
}

export const connected = () => store.conn.status === 'open';
