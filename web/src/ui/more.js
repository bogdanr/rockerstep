// More: comfort (fan, dew heater, lights), your horizon, other apps, backup/restore/update,
// diagnostics, logbook, about.
import { useEffect, useRef, useState } from 'preact/hooks';
import { html, Icon } from './html.js';
import { store, useStore, setPrefs, toast, subscribe } from './store.js';
import { call } from './conn.js';
import { Action, Seg, Slider, Toggle, PageTitle, MenuItem, KV } from './kit.js';
import { go, back } from './router.js';
import { saveSettings, saveUser, refreshSettings } from './data.js';
import { toggleFullscreen } from './wake.js';
import { normalizeHorizon } from '../lib/horizon.js';
import { fmtDuration, fmtTemp, fmtSigned, fmtDeg, fmtUptime, compass8 } from '../lib/format.js';

export function MoreScreen() {
  const s = useStore((x) => ({ prefs: x.prefs, sys: x.sys, calibrated: x.align?.calibrated, hz: (x.user.horizon || []).length }));
  return html`<div class="page">
    <${PageTitle} title="More" />
    <ul class="list">
      <${MenuItem} icon="fan" title="Comfort" sub="Mirror fan, dew heater, lights" onClick=${() => go(['more', 'comfort'])} />
      <${MenuItem} icon="calib" title="Sky calibration" sub=${s.calibrated ? 'Done: fine-tunes every GoTo' : 'Once: makes GoTo precise to arcminutes'} onClick=${() => go(['more', 'calib'])} />
      <${MenuItem} icon="horizon" title="Your horizon" sub=${s.hz ? `${s.hz} points recorded` : 'Record trees and roofs'} onClick=${() => go(['more', 'horizon'])} />
      <${MenuItem} icon="gear" title="Settings" onClick=${() => go(['more', 'settings'])} />
      <${MenuItem} icon="apps" title="Connect other apps" sub="SkySafari, Stellarium, KStars, NINA" onClick=${() => go(['more', 'apps'])} />
      <${MenuItem} icon="info" title="About" sub=${s.sys ? `Firmware ${s.sys.fw}` : ''} onClick=${() => go(['more', 'about'])} />
    </ul>
    <div class="card">
      <h3>Screen</h3>
      <${Seg} label="Theme" value=${s.prefs.theme} onChange=${(v) => setPrefs({ theme: v })} options=${[['night', 'Night (red)'], ['day', 'Day']]} />
      ${s.prefs.theme === 'night' && html`<${Slider} label="Brightness" min=${0.3} max=${1} step=${0.05} value=${s.prefs.dim} fmt=${(v) => `${Math.round(v * 100)}%`} onInput=${(v) => setPrefs({ dim: v })} />`}
      <button class="btn" onClick=${toggleFullscreen}><${Icon} name="full" />Full screen</button>
    </div>
  </div>`;
}

// ---------- comfort
export function ComfortScreen() {
  const s = useStore((x) => ({ env: x.st?.env || {}, th: x.settings?.thermal, leds: x.settings?.leds, radarOn: !!x.st?.leds?.radar }));
  const env = s.env;
  const set = (a) => call('thermal.set', a).then(refreshSettings).catch((e) => toast(e.message, { error: true }));
  const [dewHelp, setDewHelp] = useState(false);
  return html`<div class="page">
    <${PageTitle} title="Comfort" onBack=${() => back(['more'])} />
    <div class="card">
      <h2>Mirror fan</h2>
      <p class="soft">${env.mirror == null ? 'No mirror temperature sensor.' : Math.abs(env.delta ?? 0) < 0.6
        ? `The mirror is at air temperature (${fmtTemp(env.mirror)}): images are steady.`
        : `Mirror ${fmtSigned(env.delta, 1, ' °C')} warmer than the air${env.eta != null ? `, ready in about ${fmtDuration(env.eta)}` : ''}. A warm mirror makes images boil.`}</p>
      <p class="small muted">Now: ${env.fanPaused ? 'paused' : env.fan > 0 ? `running ${Math.round(env.fan * 100)}%` : 'off'}${env.fanReason ? ` (${env.fanReason})` : ''}.</p>
      <${Seg} label="Fan mode" value=${env.fanMode || s.th?.fanMode} onChange=${(v) => set({ fanMode: v })} options=${[['auto', 'Auto'], ['on', 'On'], ['off', 'Off']]} />
      <div class="row-btns">
        ${env.fanPaused
          ? html`<${Action} onClick=${() => set({ pauseFanMin: 0 })}>Resume the fan</${Action}>`
          : html`<${Action} icon="pause" onClick=${() => set({ pauseFanMin: 10 })}>Pause 10 min</${Action}>`}
      </div>
      <p class="small muted">Pause it while you look at fine detail: the fan shakes the image a little.</p>
    </div>
    <div class="card">
      <h2>Dew heater</h2>
      <p class="soft">${env.air == null ? 'No air sensor: the automatic mode cannot see the dew point.' : `Air ${fmtTemp(env.air)}, humidity ${Math.round(env.rh)}%, dew point ${fmtTemp(env.dew)}.`}
        ${env.dewRisk ? ' Dew is likely soon.' : ''} Heater ${env.heater > 0 ? `at ${Math.round(env.heater * 100)}%` : 'off'}.</p>
      <${Seg} label="Heater mode" value=${env.heaterMode || s.th?.heaterMode} onChange=${(v) => set({ heaterMode: v })} options=${[['auto', 'Auto'], ['on', 'On'], ['off', 'Off']]} />
      ${(env.heaterMode || s.th?.heaterMode) === 'on' && s.th && html`<${Slider} label="Power when on" min=${0} max=${1} step=${0.05} value=${s.th.heaterManual} fmt=${(v) => `${Math.round(v * 100)}%`} onChange=${(v) => set({ heaterManual: v })} />`}
      <button class="btn quiet small" onClick=${() => setDewHelp(!dewHelp)}>What is a dew heater?</button>
      ${dewHelp && html`<p class="small soft">On clear nights everything cools by radiating heat to the sky. When a surface gets colder than the dew point of the air, water condenses on it, like on a cold glass. The small secondary mirror at the top of the open tube faces the sky and has little mass, so it fogs first (and the finder and eyepieces next). A dew heater is a gentle heating strip that keeps it a few degrees warmer than the air. In Auto it starts when the air gets close to its dew point.</p>`}
    </div>
    <div class="card">
      <h2>Lights</h2>
      <${Toggle} label="LED radar" help="Red arrows on the rocker box for push-to" on=${s.radarOn} onChange=${(v) => call('leds.radar', { on: v }).catch(() => {})} />
      ${s.leds && html`<${Slider} label="LED brightness" min=${1} max=${40} step=${1} value=${Math.min(40, s.leds.brightness)} onChange=${(v) => saveSettings({ leds: { brightness: v } })} />`}
      ${s.leds && s.leds.trayCount > 0 && html`<${Slider} label="Tray light" min=${0} max=${60} step=${1} value=${Math.min(60, s.leds.trayLevel)} onChange=${(v) => saveSettings({ leds: { trayLevel: v } })} />`}
    </div>
  </div>`;
}

// ---------- your horizon
export function HorizonScreen() {
  const s = useStore((x) => ({ pts: x.user.horizon, az: x.st?.mount?.az, alt: x.st?.mount?.alt, aligned: !!x.st?.mount?.aligned }));
  const [pts, setPts] = useState(() => normalizeHorizon(s.pts || []));
  const [dirty, setDirty] = useState(false);
  const cv = useRef();
  useEffect(() => {
    if (!dirty) setPts(normalizeHorizon(s.pts || []));
  }, [s.pts]);
  useEffect(() => drawHorizon(cv.current, pts, s.az, s.alt), [pts, Math.round((s.az ?? 0) * 2), Math.round((s.alt ?? 0) * 2)]);
  const add = () => {
    setPts(normalizeHorizon([...pts, [s.az, s.alt]]));
    setDirty(true);
  };
  return html`<div class="page">
    <${PageTitle} title="Your horizon" onBack=${() => back(['more'])} />
    <p class="lead">Trees and roofs hide part of the sky. Record them once and the Tonight list leaves out what is behind them.</p>
    ${!s.aligned && html`<div class="warn-box"><b>Align first.</b><p class="soft small">Directions are only right once the telescope is aligned.</p></div>`}
    <ol class="small soft" style="padding-left:20px;margin:0">
      <li>Point the tube at the top edge of the obstacles (trees, roofs), starting anywhere.</li>
      <li>Tap “Add this point” at each corner and change of height.</li>
      <li>Go all the way round, then Save.</li>
    </ol>
    <canvas ref=${cv} class="plot" style="height:160px"></canvas>
    <p class="center soft tnum">Telescope: ${compass8(s.az ?? 0)} ${fmtDeg(s.az, 0)}, ${fmtDeg(s.alt, 1)} up</p>
    <button class="btn primary big wide" disabled=${!s.aligned || s.az == null} onClick=${add}><${Icon} name="plus" />Add this point</button>
    <div class="row-btns">
      <${Action} cls="primary" disabled=${!dirty} onClick=${async () => { await saveUser('horizon', pts.map((p) => [Math.round(p[0] * 10) / 10, Math.round(p[1] * 10) / 10])); setDirty(false); toast('Horizon saved'); }}>Save</${Action}>
      <button class="btn" disabled=${!pts.length} onClick=${() => { setPts(pts.slice(0, -1)); setDirty(true); }}>Undo last</button>
      <${Action} disabled=${!pts.length} confirm=${{ title: 'Clear the horizon?', text: 'All recorded points are removed.', ok: 'Clear' }} onClick=${async () => { setPts([]); await saveUser('horizon', []); setDirty(false); }}>Clear</${Action}>
    </div>
    <p class="small muted">${pts.length} points. Between points the horizon is a straight line; with no points it is flat at the mount’s horizon setting.</p>
  </div>`;
}

function drawHorizon(cv, pts, az, alt) {
  if (!cv) return;
  const dpr = Math.min(window.devicePixelRatio || 1, 2);
  const w = cv.clientWidth, h = cv.clientHeight;
  cv.width = w * dpr;
  cv.height = h * dpr;
  const ctx = cv.getContext('2d');
  ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
  const cs = getComputedStyle(document.documentElement);
  const c = (n) => cs.getPropertyValue(n);
  const X = (a) => (a / 360) * w, Y = (e) => h - 14 - (Math.max(0, e) / 60) * (h - 24);
  ctx.strokeStyle = c('--rule-2');
  ctx.fillStyle = c('--ink-3');
  ctx.font = '11px system-ui';
  for (let a = 0; a <= 360; a += 45) {
    ctx.beginPath();
    ctx.moveTo(X(a), 0);
    ctx.lineTo(X(a), h - 14);
    ctx.stroke();
    ctx.fillText(compass8(a), Math.min(X(a) + 2, w - 16), h - 2);
  }
  for (const e of [15, 30, 45]) {
    ctx.beginPath();
    ctx.moveTo(0, Y(e));
    ctx.lineTo(w, Y(e));
    ctx.stroke();
    ctx.fillText(`${e}°`, 2, Y(e) - 2);
  }
  if (pts.length) {
    ctx.fillStyle = c('--raise-3');
    ctx.strokeStyle = c('--ink-2');
    ctx.beginPath();
    const ext = [[pts[pts.length - 1][0] - 360, pts[pts.length - 1][1]], ...pts, [pts[0][0] + 360, pts[0][1]]];
    ctx.moveTo(X(ext[0][0]), Y(ext[0][1]));
    for (const p of ext) ctx.lineTo(X(p[0]), Y(p[1]));
    ctx.lineTo(X(ext[ext.length - 1][0]), h - 14);
    ctx.lineTo(X(ext[0][0]), h - 14);
    ctx.closePath();
    ctx.fill();
    ctx.stroke();
  }
  if (az != null) {
    ctx.fillStyle = c('--red');
    ctx.beginPath();
    ctx.arc(X(az), Y(alt), 5, 0, 6.3);
    ctx.fill();
  }
}

// ---------- other apps
export function AppsScreen() {
  const [w, setW] = useState(null);
  useEffect(() => {
    call('wifi.status').then(setW).catch(() => {});
  }, []);
  const host = /^\d+\.\d+\.\d+\.\d+$/.test(location.hostname) ? location.hostname : null;
  const ip = host || w?.apIp || '192.168.4.1';
  const enc = useStore((x) => x.settings?.proto?.encoderCounts ?? 36000);
  const addrs = [w?.apOn && w.apIp && `${w.apIp} on the telescope’s hotspot (${w.apSsid})`, w?.staConnected && w.staIp && `${w.staIp} on your home WiFi (${w.staSsid})`].filter(Boolean);
  return html`<div class="page">
    <${PageTitle} title="Connect other apps" onBack=${() => back(['more'])} />
    <p class="lead">Planetarium apps can control the same telescope over WiFi. Connect your phone, tablet or laptop to the same network as the telescope first.</p>
    <div class="card"><p>Telescope address: <b class="tnum">${ip}</b></p>
      ${addrs.length > 0 && html`<p class="small soft">${addrs.join('; ')}.</p>`}</div>
    <div class="card"><h2>SkySafari</h2>
      <p class="soft">Settings → Telescope → Presets → Add device → Other.</p>
      <${KV} rows=${[['GoTo', 'Meade LX200 Classic'], ['Push-to', `Basic Encoder System, ${enc} steps per revolution (both axes)`], ['Connection', 'WiFi'], ['IP address', ip], ['Port', '4030']]} /></div>
    <div class="card"><h2>Stellarium</h2>
      <p class="soft">Plugins → Telescope Control → configure → Add.</p>
      <${KV} rows=${[['Controlled by', 'External software or a remote computer… / LX200 over TCP'], ['Host', ip], ['Port', '4030 (or 9999)'], ['Coordinates', 'JNow']]} /></div>
    <div class="card"><h2>KStars / Ekos (INDI)</h2>
      <${KV} rows=${[['Driver', 'LX200 Basic or LX200 OnStep'], ['Connection', 'Network, TCP'], ['Address', ip], ['Port', '9999']]} /></div>
    <div class="card"><h2>NINA, SharpCap, ASCOM apps</h2>
      <p class="soft">The telescope is an ASCOM Alpaca device: it is discovered automatically.</p>
      <${KV} rows=${[['Discovery', 'UDP port 32227'], ['HTTP', `${ip}, port 11111`], ['Device', 'Telescope 0']]} /></div>
    <p class="small muted">Only one app should move the telescope at a time. This web page keeps working alongside.</p>
  </div>`;
}

// ---------- backup, restore, firmware update
export function UpdateScreen() {
  const sys = useStore((x) => x.sys);
  const conn = useStore((x) => x.conn.status);
  const [restore, setRestore] = useState(null);
  const [ota, setOta] = useState(null); // {pct, phase, error}
  const [file, setFile] = useState(null);
  const doRestore = async (f) => {
    const text = await f.text();
    let j;
    try {
      j = JSON.parse(text);
    } catch (e) {
      throw new Error('That file is not a telescope backup.');
    }
    if (j.dobctl !== 1) throw new Error('That file is not a telescope backup.');
    const r = await fetch('/api/settings', { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: text });
    const res = await r.json().catch(() => ({}));
    if (!r.ok || !res.ok) throw new Error(res.error || `Restore failed (HTTP ${r.status}).`);
    setRestore('Restored. The telescope restarts and this page reconnects by itself.');
  };
  const doOta = (f) => new Promise((resolve, reject) => {
    const xhr = new XMLHttpRequest();
    xhr.open('POST', '/api/ota');
    xhr.setRequestHeader('Content-Type', 'application/octet-stream');
    xhr.upload.onprogress = (e) => e.lengthComputable && setOta({ pct: e.loaded / e.total, phase: 'Uploading…' });
    xhr.onload = () => {
      let res = {};
      try {
        res = JSON.parse(xhr.responseText);
      } catch (e) {
        /* ignore */
      }
      if (xhr.status === 200 && res.ok) {
        setOta({ pct: 1, phase: 'Installed. The telescope restarts; waiting for it to come back…', wait: true, from: sys?.fw });
        resolve();
      } else reject(new Error(res.error || `Update failed (HTTP ${xhr.status}).`));
    };
    xhr.onerror = () => reject(new Error('The upload was interrupted. Try again; the old firmware is still running.'));
    xhr.send(f);
  });
  useEffect(() => {
    if (ota?.wait && conn === 'open' && sys && ota.seenDown) setOta({ ...ota, wait: false, phase: `Done: firmware ${sys.fw} is running.` });
    if (ota?.wait && conn !== 'open' && !ota.seenDown) setOta({ ...ota, seenDown: true });
  }, [conn, sys]);
  return html`<div class="page">
    <${PageTitle} title="Backup and update" onBack=${() => back(['more', 'settings'])} />
    <div class="card"><h2>Backup</h2>
      <p class="soft">One file with all settings (including WiFi passwords), the alignment and calibration, your lists, logbook and horizon. Keep it safe.</p>
      <a class="btn" href="/api/settings.json" download="telescope-backup.json"><${Icon} name="download" />Download backup</a></div>
    <div class="card"><h2>Restore</h2>
      <p class="soft">Replaces everything with the backup, then the telescope restarts.</p>
      <input type="file" accept=".json,application/json" onChange=${(e) => setFile(e.target.files[0])} />
      <${Action} disabled=${!file} confirm=${{ title: 'Restore this backup?', text: 'Current settings are replaced and the telescope restarts.', ok: 'Restore' }} onClick=${() => doRestore(file)}>Restore</${Action}>
      ${restore && html`<p class="soft">${restore}</p>`}</div>
    <div class="card"><h2>Firmware update</h2>
      <p class="soft">Now running ${sys ? `${sys.fw} (${sys.build})` : '…'}. Pick the new <b>.bin</b> file. If the new firmware does not start properly, the telescope goes back to this one by itself.</p>
      <input type="file" accept=".bin,application/octet-stream" onChange=${(e) => setOta({ file: e.target.files[0] })} />
      <${Action} cls="primary" disabled=${!ota?.file || conn !== 'open'} onClick=${() => doOta(ota.file)}>Install</${Action}>
      ${ota && ota.pct != null && html`<div class="progress" aria-label="Upload progress"><i style=${`width:${Math.round(ota.pct * 100)}%`}></i></div><p class="soft">${ota.phase}</p>`}</div>
  </div>`;
}

// ---------- diagnostics
export function DiagScreen() {
  const [d, setD] = useState(null);
  const [log, setLog] = useState(null);
  const cv = useRef();
  useEffect(() => {
    const buf = [];
    const unsub = subscribe(() => {
      const st = store.st;
      if (!st || !st.mount || !st.mount.axes || buf.length && buf[buf.length - 1].seq === st.seq) return;
      buf.push({ seq: st.seq, a: st.mount.axes[0].err, b: st.mount.axes[1].err });
      if (buf.length > 600) buf.shift();
      plot(cv.current, buf);
    });
    return unsub;
  }, []);
  return html`<div class="page">
    <${PageTitle} title="Diagnostics" onBack=${() => back(['more', 'settings'])} />
    <div class="card"><h3>Axis errors, last minute</h3>
      <canvas ref=${cv} class="plot"></canvas>
      <p class="small muted">Solid: azimuth, dashed: altitude, in arcseconds (difference between where the axis is and where it should be).</p>
      <a class="btn small" href="/api/telemetry.csv" download="telemetry.csv"><${Icon} name="download" />Telemetry (CSV)</a></div>
    <div class="row-btns">
      <${Action} onClick=${async () => setD(await call('diag.get'))}>Read diagnostics</${Action}>
      <${Action} onClick=${async () => setLog(await call('diag.log'))}>Show the log</${Action}>
    </div>
    ${d && html`<div class="card">
      ${d.encoders && d.encoders.map((e, i) => html`<div><h3>${i ? 'Altitude' : 'Azimuth'} encoder</h3><${KV} rows=${[['Status', e.ok ? 'OK' : 'not responding'], ['Angle', fmtDeg(e.angle, 3)], ['Raw', fmtDeg(e.raw, 3)], ['Reads / CRC errors', `${e.reads} / ${e.crcErrors}`], e.flags && ['Warnings', e.flags]]} /></div>`)}
      ${d.drivers && d.drivers.map((x, i) => html`<div><h3>${i ? 'Altitude' : 'Azimuth'} driver</h3><${KV} rows=${[['Run / hold / slew', `${x.runMa} / ${x.holdMa} / ${x.slewMa} mA`], ['Microsteps', x.microsteps], ['Steps per degree', x.stepsPerDeg?.toFixed?.(2)]]} /></div>`)}
      ${d.sensors && html`<div><h3>Sensors</h3><${KV} rows=${[['Mirror', fmtTemp(d.sensors.mirrorC)], ['Air', fmtTemp(d.sensors.airC)], ['Humidity', d.sensors.rh != null ? `${Math.round(d.sensors.rh)}%` : '—'], d.sensors.airError && ['Air sensor', d.sensors.airError], ['Battery', d.sensors.batteryV != null ? `${d.sensors.batteryV.toFixed(2)} V` : '—']]} /></div>`}
      ${d.sys && html`<div><h3>System</h3><${KV} rows=${[['Firmware', `${d.sys.fw} (${d.sys.build})`], ['ESP-IDF', d.sys.idf], ['Chip', d.sys.chip], ['Last reset', d.sys.reset], d.sys.partition && ['Firmware slot', `${d.sys.partition}${d.sys.otaPendingVerify ? ' (new, not confirmed yet)' : ''}`], ['Up', fmtUptime(d.sys.uptime)], ['Free memory', `${Math.round(d.sys.heapFree / 1024)} KB (min ${Math.round((d.sys.heapMin || 0) / 1024)} KB)`]]} /></div>`}
      ${d.net && html`<div><h3>Network</h3><${KV} rows=${[['Mode', d.net.mode], ['Hotspot', `${d.net.apSsid} ${d.net.apIp} (${d.net.apClients})`], ['Home WiFi', d.net.staConnected ? `${d.net.staSsid} ${d.net.staIp} ${d.net.staRssi} dBm` : 'not connected']]} /></div>`}
    </div>`}
    ${log != null && html`<pre class="log">${log}</pre>`}
    <a class="btn small" href="/api/log.txt" download="telescope-log.txt"><${Icon} name="download" />Download the log</a>
  </div>`;
}

function plot(cv, buf) {
  if (!cv) return;
  const dpr = Math.min(window.devicePixelRatio || 1, 2);
  const w = cv.clientWidth, h = cv.clientHeight;
  if (cv.width !== w * dpr) {
    cv.width = w * dpr;
    cv.height = h * dpr;
  }
  const ctx = cv.getContext('2d');
  ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
  ctx.clearRect(0, 0, w, h);
  const cs = getComputedStyle(document.documentElement);
  const max = Math.max(10, ...buf.map((p) => Math.max(Math.abs(p.a), Math.abs(p.b))));
  const Y = (v) => h / 2 - (v / max) * (h / 2 - 8);
  ctx.strokeStyle = cs.getPropertyValue('--rule-2');
  ctx.beginPath();
  ctx.moveTo(0, h / 2);
  ctx.lineTo(w, h / 2);
  ctx.stroke();
  ctx.fillStyle = cs.getPropertyValue('--ink-3');
  ctx.font = '11px system-ui';
  ctx.fillText(`±${Math.round(max)}″`, 4, 12);
  for (const [k, dash] of [['a', []], ['b', [4, 4]]]) {
    ctx.strokeStyle = cs.getPropertyValue('--ink-1');
    ctx.setLineDash(dash);
    ctx.beginPath();
    buf.forEach((p, i) => {
      const x = (i / 599) * w;
      i ? ctx.lineTo(x, Y(p[k])) : ctx.moveTo(x, Y(p[k]));
    });
    ctx.stroke();
  }
  ctx.setLineDash([]);
}

// ---------- about
export function AboutScreen() {
  const sys = useStore((x) => x.sys);
  return html`<div class="page">
    <${PageTitle} title="About" onBack=${() => back(['more'])} />
    <div class="card"><h2>Telescope</h2>
      <p class="soft">dobctl: open firmware for a home-built 16-inch GoTo Dobsonian. Free software under the GNU General Public License v3.</p>
      ${sys && html`<${KV} rows=${[['Firmware', sys.fw], ['Built', sys.build], ['ESP-IDF', sys.idf], ['Chip', sys.chip], ['Up', fmtUptime(sys.uptime)], sys.simulator && ['Mode', 'simulator']]} />`}
    </div>
    <div class="card"><h3>Sky data</h3>
      <p class="small soft">Star data: HYG Database v4.1 by David Nash (astronexus.com), CC BY-SA 4.0.</p>
      <p class="small soft">Deep-sky data: OpenNGC by Mattia Verga, CC BY-SA 4.0.</p>
      <p class="small soft">Constellation lines and label positions: d3-celestial, © 2015 Olaf Frohn, BSD-3-Clause.</p>
      <p class="small soft">Star names: IAU Working Group on Star Names.</p>
      <p class="small soft">Caldwell numbers after Patrick Moore / Sky & Telescope; Herschel 400 list after the Astronomical League. Catalogue data modified for dobctl (subset, unit conversion, rounding).</p>
    </div>
    <div class="card"><h3>Software in this page</h3>
      <p class="small soft">Preact 11 (MIT, © Jason Miller), htm 3 (Apache-2.0, © Google), Astronomy Engine 2.1 (MIT, © Don Cross) for the Sun, Moon and planets. Licence texts are in the source repository (web/vendor).</p>
    </div>
  </div>`;
}

