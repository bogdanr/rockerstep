// Status bar, alerts, status sheet and the bottom navigation.
import { useEffect } from 'preact/hooks';
import { html, Icon } from './html.js';
import { store, update, useStore, setPrefs, toast } from './store.js';
import { call, sendTime } from './conn.js';
import { Action, Seg, Slider, KV, Sheet } from './kit.js';
import { go, openOverlay, closeOverlay } from './router.js';
import { toggleFullscreen } from './wake.js';
import { eyepieceOf } from './data.js';
import { fmtArcmin, fmtTemp, fmtDuration, fmtSigned, fmtTime } from '../lib/format.js';

function mountWords(mt, conn) {
  if (conn !== 'open') return conn === 'connecting' ? 'Connecting…' : 'Not connected';
  if (!mt) return 'Waiting for the telescope…';
  const t = mt.target && mt.target.name;
  if (mt.axes && mt.axes.some((a) => a.slip)) return 'Drive slipped';
  switch (mt.state) {
    case 'slewing': return t ? `Going to ${t}…` : 'Moving…';
    case 'tracking': return t ? `On ${t}` : 'Tracking';
    case 'jogging': return 'Moving';
    case 'parking': return 'Parking…';
    case 'parked': return 'Parked';
    default:
      if (mt.axes && mt.axes.every((a) => a.userFree)) return 'Drives free: push by hand';
      return t ? `Target ${t}` : 'Ready';
  }
}

export function alignWords(a, field) {
  if (!a) return '';
  if (!a.aligned) return 'Not aligned';
  if (a.points === 0 && a.sameSpot) return 'Aligned from last time';
  const rms = a.rms;
  if (a.points >= 2 && rms != null && rms > 0) return `Aligned · about ${fmtArcmin(Math.max(rms, 0.5))}`;
  return `Aligned on ${a.points} star${a.points === 1 ? '' : 's'}`;
}

export function StatusBar({ themeToggle = true }) {
  const s = useStore((st) => {
    const mt = st.st?.mount, env = st.st?.env, pw = st.st?.power;
    return {
      conn: st.conn.status, words: mountWords(mt, st.conn.status), align: alignWords(st.st?.align),
      aligned: !!st.st?.align?.aligned, pct: pw?.pct, plevel: pw?.level ?? 0, src: pw?.src,
      delta: env?.delta, eta: env?.eta, dewRisk: env?.dewRisk, theme: st.prefs.theme,
      timeOk: st.st ? st.st.time?.valid : true,
    };
  });
  // Only what is not normal gets a cell: a mirror still cooling, dew coming. The battery level is always useful.
  const cooling = s.delta != null && Math.abs(s.delta) >= 0.6;
  const dark = s.theme === 'dark';
  return html`<header class="status">
    <button class="status-main" onClick=${() => openOverlay('status')} aria-label="Telescope status">
      <span class="status-mount"><b>${s.words}</b><span>${s.conn === 'open' ? (s.timeOk ? s.align : 'Time not set') : 'Reconnecting automatically'}</span></span>
    </button>
    <div class="status-cells">
      ${s.dewRisk && html`<span class="cell caution" title="Dew is likely"><b><${Icon} name="drop" size="18" /></b><span>dew</span></span>`}
      ${cooling && html`<span class=${'cell' + (s.delta > 2 ? ' caution' : '')} title="Mirror warmer than the air; time until it is ready">
        <b>${fmtSigned(s.delta, 1, '°')}</b><span>${s.eta != null && s.eta > 0 ? `mirror, ${s.eta < 90 ? `${s.eta} min` : `${Math.round(s.eta / 60)} h`}` : 'mirror'}</span></span>`}
      ${s.pct != null && s.src !== 'none' && html`<span class=${'cell' + (s.plevel ? ' caution' : '')}><b>${s.pct}%</b><span>battery</span></span>`}
      ${themeToggle && html`<button class="icon-btn" onClick=${() => setPrefs({ theme: dark ? 'night' : 'dark' })} title=${dark ? 'Red night mode' : 'Dark mode'} aria-label=${dark ? 'Switch to red night mode' : 'Switch to dark mode'}>
        <${Icon} name="theme" />
      </button>`}
    </div>
  </header>`;
}

export function Alerts() {
  const { alerts, conn, dismissed, since, everOpen } = useStore((s) => ({ alerts: s.st?.alerts, conn: s.conn.status, dismissed: s.dismissed, since: s.conn.since, everOpen: s.conn.everOpen }));
  // Forget dismissals of alerts that went away, so they show again next time.
  useEffect(() => {
    const codes = new Set((alerts || []).map((a) => a.code));
    const keep = {};
    let changed = false;
    for (const k of Object.keys(dismissed)) {
      if (codes.has(k)) keep[k] = true;
      else changed = true;
    }
    if (changed) update({ dismissed: keep });
  }, [alerts]);
  const list = (alerts || []).filter((a) => !dismissed[a.code]).sort((a, b) => b.level - a.level);
  const action = (a) => {
    if (a.code.startsWith('SLIP_')) return html`<${Action} cls="small" onClick=${() => call('mount.drives', { on: true })}>Drives on</${Action}>`;
    if (a.code === 'NO_TIME') return html`<${Action} cls="small" onClick=${() => sendTime()}>Use phone time</${Action}>`;
    return null;
  };
  return html`<div class="alerts" role="status">
    ${conn !== 'open' && everOpen && html`<div class="reconnect">Reconnecting… <span class="muted">(${Math.round((Date.now() - since) / 1000)} s)</span></div>`}
    ${list.map((a) => html`<div key=${a.code} class=${`alert l${a.level}`}>
      <p>${a.text}</p>${action(a)}
      <button class="x" aria-label="Dismiss" onClick=${() => update({ dismissed: { ...store.dismissed, [a.code]: true } })}><${Icon} name="close" size="18" /></button>
    </div>`)}
  </div>`;
}

const TABS = [
  ['find', 'Find', 'find'],
  ['chart', 'Chart', 'chart'],
  ['scope', 'Scope', 'scope'],
  ['align', 'Align', 'align'],
  ['more', 'More', 'more'],
];

export function Tabs({ tab, moving }) {
  return html`<nav class="tabs" aria-label="Main">
    ${TABS.map(([id, label, icon]) => id === 'scope'
      ? html`<button class="tab scope" onClick=${() => openOverlay('pad')} aria-label="Move the telescope"><span class=${'ring' + (moving ? ' moving' : '')}><${Icon} name=${icon} /></span></button>`
      : html`<button class="tab" aria-current=${tab === id ? 'page' : undefined} onClick=${() => go([id])}><${Icon} name=${icon} /><span>${label}</span></button>`)}
  </nav>`;
}

export function StatusSheet() {
  const s = useStore((x) => ({ st: x.st, conn: x.conn, prefs: x.prefs, wake: x.wake }));
  const st = s.st || {};
  const mt = st.mount || {}, env = st.env || {}, pw = st.power || {}, al = st.align || {};
  const ep = eyepieceOf(store);
  // Drives: only when they are not simply engaged.
  const axis = (a, name) => a && (a.slip ? [name, 'slipped: tap Drives on in the Scope panel'] : a.userFree ? [name, 'free: push by hand'] : a.free ? [name, 'free'] : !a.ok ? [name, 'angle sensor not answering'] : a.known === false ? [name, 'position unknown: set the tube level (Align)'] : null);
  const pct = (x) => `${Math.round(x * 100)}%`;
  return html`<${Sheet} onClose=${() => closeOverlay('status')} label="Status">
    <div class="sheet-head"><h2 class="grow">Telescope</h2>
      <button class="icon-btn" onClick=${() => closeOverlay('status')} aria-label="Close"><${Icon} name="close" /></button></div>
    <div class="card">
      <${KV} rows=${[
        s.conn.status !== 'open' && ['Connection', 'reconnecting…'],
        ['Time', st.time ? (st.time.valid ? fmtTime(st.utc) : 'not set') : '—'],
        ['Alignment', alignWords(al) || '—'],
        al.aligned && al.points >= 2 && ['Pointing accuracy', `about ${fmtArcmin(Math.max(al.rms, 0.5))} (field ${fmtArcmin(ep.radius * 120)} wide)`],
        axis(mt.axes?.[0], 'Azimuth drive'),
        axis(mt.axes?.[1], 'Altitude drive'),
      ]} />
    </div>
    <div class="card">
      <${KV} rows=${[
        ['Mirror', env.mirror != null ? `${fmtTemp(env.mirror)}${env.delta != null ? ` (${fmtSigned(env.delta, 1, ' °C')} vs air)` : ''}` : 'no sensor'],
        env.eta != null && env.delta > 0.6 && ['Mirror ready in', `about ${fmtDuration(env.eta)}`],
        ['Air', env.air != null ? `${fmtTemp(env.air)}, ${Math.round(env.rh)}% humidity` : 'no sensor'],
        env.dew != null && ['Dew point', fmtTemp(env.dew)],
        ['Fan', env.fanPaused ? 'paused' : env.fan > 0 ? `${pct(env.fan)}${env.fanReason ? `, ${env.fanReason}` : ''}` : 'off'],
        ['Dew heater', env.heater > 0 ? pct(env.heater) : 'off'],
        ['Battery', pw.v != null ? `${pw.pct}% · ${pw.v.toFixed(1)} V${pw.eta != null ? ` · ${fmtDuration(pw.eta)} left` : ''}` : 'not measured'],
      ]} />
      <button class="btn small" onClick=${() => { closeOverlay('status'); setTimeout(() => go(['more', 'comfort']), 50); }}>Fan and dew heater</button>
    </div>
    <div class="card">
      <h3>Screen</h3>
      <${Seg} label="Theme" value=${s.prefs.theme} onChange=${(v) => setPrefs({ theme: v })} options=${THEMES} />
      ${s.prefs.theme === 'night' && html`<${Slider} label="Brightness" min=${0.3} max=${1} step=${0.05} value=${s.prefs.dim}
        fmt=${(v) => `${Math.round(v * 100)}%`} onInput=${(v) => setPrefs({ dim: v })} />`}
      <p class="small muted">Turn the phone's own brightness all the way down too: your eyes need 20-30 minutes in the dark to see faint objects.</p>
      <button class="btn" onClick=${toggleFullscreen}>Full screen</button>
      ${s.wake !== 'wakelock' && s.wake !== 'video' && html`<p class="small muted">Tap the screen once to keep it from turning off.</p>`}
    </div>
  </${Sheet}>`;
}

export const THEMES = [['night', 'Night (red)'], ['dark', 'Dark']];

export function toastErr(e) {
  toast(e && e.message ? e.message : String(e), { error: true });
}
