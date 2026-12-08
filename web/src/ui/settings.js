// Settings: every field of the settings object, grouped, with units and short help.
import { useState } from 'preact/hooks';
import { html, Icon } from './html.js';
import { useStore, toast } from './store.js';
import { call } from './conn.js';
import { Action, Field, Pick, Toggle, PageTitle, MenuItem, KV } from './kit.js';
import { go, back } from './router.js';
import { saveSettings, refreshSettings, scanWifi } from './data.js';
import { CITIES, nearestCity } from '../lib/cities.js';
import { parseLatLon, fmtDeg } from '../lib/format.js';

const get = (obj, path) => path.split('.').reduce((o, k) => (o == null ? o : o[k]), obj);

// Build a partial settings object for one path: "axes.1.ratio" -> {axes:[{},{ratio:v}]}
export function patchFor(path, value) {
  const parts = path.split('.');
  const root = {};
  let cur = root;
  for (let i = 0; i < parts.length - 1; i++) {
    const k = parts[i], nextIsIndex = /^\d+$/.test(parts[i + 1]);
    if (nextIsIndex) {
      const idx = Number(parts[i + 1]);
      const arr = Array.from({ length: Math.max(2, idx + 1) }, () => ({}));
      cur[k] = arr;
      cur = arr[idx];
      i++;
    } else {
      cur[k] = {};
      cur = cur[k];
    }
  }
  cur[parts[parts.length - 1]] = value;
  return root;
}

const AXES = [['0', 'Azimuth (left-right)'], ['1', 'Altitude (up-down)']];

// Field descriptions: [path, label, kind, extra]
const GROUPS = {
  site: { title: 'Location and time', fields: [] }, // custom page
  optics: { title: 'Telescope and eyepieces', fields: [] }, // custom page
  mount: {
    title: 'Mount and drives',
    intro: 'Measured values come from the setup wizard; change them only if you know they are wrong.',
    perAxis: [
      ['ratio', 'Gear ratio', 'num', { min: 1, max: 5000, help: 'Motor turns per telescope turn (the wizard measures it).' }],
      ['motorSteps', 'Motor steps per turn', 'pick', { options: [[200, '200 (1.8°)'], [400, '400 (0.9°)']] }],
      ['microsteps', 'Microsteps', 'pick', { options: [[8, '8'], [16, '16'], [32, '32'], [64, '64']] }],
      ['motorReverse', 'Reverse motor direction', 'bool'],
      ['encReverse', 'Reverse encoder direction', 'bool'],
      ['maxSpeed', 'Top speed', 'num', { unit: '°/s', min: 0.1, max: 20 }],
      ['accel', 'Acceleration', 'num', { unit: '°/s²', min: 0.1, max: 20 }],
      ['switchEnabled', 'Drive switch fitted', 'bool', { help: 'A switch that tells when the tension screw is engaged.' }],
      ['switchEngagedLow', 'Switch reads low when engaged', 'bool'],
    ],
    fields: [
      ['mount.jog.0', 'Fine speed', 'num', { unit: '× sidereal', min: 0.5, max: 64 }],
      ['mount.jog.1', 'Slow speed', 'num', { unit: '× sidereal', min: 1, max: 600 }],
      ['mount.jog.2', 'Medium speed', 'num', { unit: '× sidereal', min: 10, max: 2400, help: '240× sidereal is 1°/s.' }],
      ['mount.jog.3', 'Fast speed', 'num', { unit: '× sidereal', min: 0, max: 5000, help: '0 = the top speed of each axis.' }],
      ['mount.guideRate', 'Guide rate', 'num', { unit: '× sidereal', min: 0.1, max: 2 }],
    ],
  },
  limits: {
    title: 'Limits and park',
    fields: [
      ['axes.1.limits', 'Altitude limits on', 'bool'],
      ['axes.1.limitMin', 'Lowest altitude', 'num', { unit: '°', min: -90, max: 100, help: 'Use the wizard step “Altitude limits” to set it by pointing.' }],
      ['axes.1.limitMax', 'Highest altitude', 'num', { unit: '°', min: -90, max: 100 }],
      ['mount.horizonAlt', 'Horizon for GoTo', 'num', { unit: '°', min: -5, max: 45, help: 'Objects lower than this count as below the horizon. Record your real horizon under More → Your horizon.' }],
      ['mount.parkAlt', 'Park altitude', 'num', { unit: '°', min: -5, max: 90, help: '89-90° = tube straight up (dust stays out, safe to carry).' }],
      ['mount.parkKeepAz', 'Park keeps the azimuth', 'bool', { help: 'Only the tube moves when parking.' }],
      ['mount.parkAz', 'Park azimuth', 'num', { unit: '°', min: -360, max: 360 }],
    ],
  },
  motors: {
    title: 'Motor currents',
    intro: 'Too much current makes the motors hot; too little makes them skip steps. The defaults suit the 2 A motors of the build.',
    perAxis: [
      ['runMa', 'Running current', 'num', { unit: 'mA', min: 50, max: 1700 }],
      ['holdMa', 'Holding current', 'num', { unit: 'mA', min: 0, max: 1700 }],
      ['slewMa', 'Slewing current', 'num', { unit: 'mA', min: 50, max: 1700 }],
    ],
    fields: [
      ['drivers.rsense', 'Sense resistor', 'num', { unit: 'Ω', min: 0.05, max: 1, help: '0.11 Ω on the FYSETC E4.' }],
      ['drivers.stealthChop', 'Silent mode (StealthChop)', 'bool', { help: 'Quieter at low speed, less torque.' }],
    ],
  },
  thermal: {
    title: 'Fan and dew heater',
    fields: [
      ['thermal.deltaHigh', 'Fan full above', 'num', { unit: '°C', min: 0.3, max: 10, help: 'Mirror warmer than the air by this much.' }],
      ['thermal.deltaOff', 'Fan off below', 'num', { unit: '°C', min: 0, max: 5 }],
      ['thermal.fanHigh', 'Fan full power', 'num', { unit: '0-1', min: 0.1, max: 1 }],
      ['thermal.fanQuiet', 'Fan quiet power', 'num', { unit: '0-1', min: 0.1, max: 1 }],
      ['thermal.fanOnOff', 'Fan is on/off only', 'bool', { help: 'For a fan behind a converter: no speed control.' }],
      ['thermal.noSensorMinutes', 'Without a mirror sensor, run the fan for', 'num', { unit: 'min', min: 0, max: 600 }],
      ['thermal.spreadStart', 'Heater starts when air is within', 'num', { unit: '°C of dew point', min: 1, max: 15 }],
      ['thermal.spreadFull', 'Heater at full power within', 'num', { unit: '°C', min: 0, max: 10 }],
      ['thermal.heaterMax', 'Heater maximum', 'num', { unit: '0-1', min: 0, max: 1, help: 'Safe duty of your heater strip.' }],
      ['thermal.mirrorOffset', 'Mirror sensor correction', 'num', { unit: '°C', min: -10, max: 10 }],
      ['thermal.ntc.r25', 'Mirror sensor (NTC) R25', 'num', { unit: 'Ω', min: 100, max: 1e6 }],
      ['thermal.ntc.beta', 'NTC beta', 'num', { unit: 'K', min: 1000, max: 10000 }],
      ['thermal.ntc.rParallel', 'Parallel resistor', 'num', { unit: 'Ω', min: 0, max: 1e6 }],
    ],
  },
  power: {
    title: 'Battery',
    fields: [
      ['power.type', 'Battery type', 'pick', { options: [['makita18', 'Makita 18 V'], ['usbpd20', 'USB-C PD 20 V'], ['lead12', 'Lead 12 V'], ['lifepo4_12', 'LiFePO4 12 V'], ['custom', 'Other']] }],
      ['power.customEmpty', 'Empty at', 'num', { unit: 'V', min: 3, max: 60, help: 'Only for “Other”.' }],
      ['power.customFull', 'Full at', 'num', { unit: 'V', min: 3, max: 60 }],
      ['power.rTop', 'Divider top resistor', 'num', { unit: 'Ω', min: 1000, max: 1e6 }],
      ['power.rBottom', 'Divider bottom resistor', 'num', { unit: 'Ω', min: 100, max: 1e6 }],
    ],
  },
  leds: {
    title: 'LED radar and lights',
    fields: [
      ['leds.radar', 'LED radar', 'pick', { options: [['off', 'Off'], ['auto', 'When asked'], ['always', 'Always']], help: '“When asked” = only while you use Guide me.' }],
      ['leds.brightness', 'Radar brightness', 'num', { min: 1, max: 255, help: 'Keep it low (2-10) to protect your night vision.' }],
      ['leds.rotation', 'Panel rotation', 'pick', { options: [[0, '0°'], [90, '90°'], [180, '180°'], [270, '270°']] }],
      ['leds.flipX', 'Mirror left-right', 'bool'],
      ['leds.flipY', 'Mirror up-down', 'bool'],
      ['leds.serpentine', 'Zig-zag wiring', 'bool'],
      ['leds.trayCount', 'Tray light LEDs', 'num', { min: 0, max: 32 }],
      ['leds.trayLevel', 'Tray light level', 'num', { min: 0, max: 255 }],
    ],
  },
  proto: {
    title: 'Other apps (protocols)',
    fields: [
      ['proto.lx200J2000', 'LX200 uses J2000 coordinates', 'bool', { help: 'Off = JNow (what most apps send). Turn on only if your app sends J2000.' }],
      ['proto.encoderCounts', 'Basic Encoder resolution', 'num', { unit: 'counts/turn', min: 1000, max: 99999, help: 'Use the same number in SkySafari (both axes).' }],
    ],
  },
};

function FieldFor({ s, path, label, kind, extra = {} }) {
  const value = get(s, path);
  const commit = (v) => {
    let patch;
    const jog = path.match(/^mount\.jog\.(\d)$/);
    if (jog) {
      const arr = [...(s.mount.jog || [2, 16, 240, 0])];
      arr[Number(jog[1])] = v;
      patch = { mount: { jog: arr } };
    } else patch = patchFor(path, v);
    return saveSettings(patch).catch((e) => toast(e.message, { error: true }));
  };
  if (kind === 'bool') return html`<${Toggle} label=${label} help=${extra.help} on=${!!value} onChange=${commit} />`;
  if (kind === 'pick') return html`<${Pick} label=${label} value=${value} options=${extra.options} onChange=${commit} help=${extra.help} />`;
  return html`<${Field} label=${label} value=${value} unit=${extra.unit} min=${extra.min} max=${extra.max} help=${extra.help} type=${kind === 'text' ? 'text' : 'number'} onCommit=${commit} />`;
}

function GenericGroup({ id }) {
  const s = useStore((x) => x.settings);
  const g = GROUPS[id];
  if (!s) return html`<div class="empty">Loading settings…</div>`;
  return html`<div class="page">
    <${PageTitle} title=${g.title} onBack=${() => back(['more', 'settings'])} />
    ${g.intro && html`<p class="lead small">${g.intro}</p>`}
    ${g.perAxis && AXES.map(([i, name]) => html`<div class="card fields">
      <h3>${name}</h3>
      ${g.perAxis.map(([k, label, kind, extra]) => html`<${FieldFor} s=${s} path=${`axes.${i}.${k}`} label=${label} kind=${kind} extra=${extra} />`)}
      ${id === 'mount' && html`<p class="small muted">Steps per degree: ${s.axes[i].stepsPerDeg?.toFixed(2)}</p>`}
    </div>`)}
    ${g.fields.length > 0 && html`<div class="card fields">${g.fields.map(([p, label, kind, extra]) => html`<${FieldFor} s=${s} path=${p} label=${label} kind=${kind} extra=${extra} />`)}</div>`}
    ${id === 'power' && html`<${PowerCalib} />`}
    ${id === 'thermal' && html`<div class="card"><h3>Calibrate the mirror sensor</h3><p class="small soft">Only after the telescope has been indoors for hours (mirror and air at the same temperature).</p>
      <${Action} onClick=${async () => { await call('thermal.calibrateMirror'); await refreshSettings(); toast('Mirror sensor calibrated'); }}>Mirror = air now</${Action}></div>`}
    ${id === 'leds' && html`<div class="card"><h3>Test pattern</h3><p class="small soft">Two bright LEDs at the right edge mean “turn right”; at the top, “up”. If they appear elsewhere, change rotation or mirroring above.</p>
      <${Action} onClick=${() => call('leds.test', { seconds: 15 })}>Show the test pattern (15 s)</${Action}></div>`}
    ${id === 'proto' && html`<button class="btn wide" onClick=${() => go(['more', 'apps'])}>How to connect SkySafari, Stellarium, NINA…</button>`}
    ${id === 'limits' && html`<div class="card"><h3>Set limits by pointing</h3><p class="small soft">Move the tube to the lowest safe position and tap “Lowest is here”; likewise for the highest.</p>
      <div class="row-btns"><${Action} onClick=${async () => { await call('wizard.setLimit', { which: 'min' }); await refreshSettings(); toast('Lowest altitude set'); }}>Lowest is here</${Action}>
      <${Action} onClick=${async () => { await call('wizard.setLimit', { which: 'max' }); await refreshSettings(); toast('Highest altitude set'); }}>Highest is here</${Action}></div></div>`}
  </div>`;
}

function PowerCalib() {
  const [v, setV] = useState('');
  const pw = useStore((s) => s.st?.power);
  return html`<div class="card fields"><h3>Calibrate the voltage</h3>
    <p class="small soft">The telescope reads ${pw?.v != null ? `${pw.v.toFixed(2)} V` : 'no voltage'}. Measure the battery with a multimeter and type what it shows.</p>
    <${Field} label="Multimeter shows" value=${v} unit="V" min=${3} max=${60} onCommit=${(x) => setV(x)} />
    <${Action} disabled=${!v} onClick=${async () => { await call('power.calibrate', { volts: Number(v) }); await refreshSettings(); toast('Battery voltage calibrated'); }}>Calibrate</${Action}>
  </div>`;
}

// ---------- location
export function SiteEditor({ onSaved, compact }) {
  const s = useStore((x) => x.settings);
  const [q, setQ] = useState('');
  const [typed, setTyped] = useState('');
  const [err, setErr] = useState(null);
  const site = s?.site;
  const saveSite = async (lat, lon, elev, name) => {
    await call('site.set', { lat, lon, elev, name });
    await refreshSettings();
    toast(`Location: ${name}`);
    onSaved && onSaved();
  };
  const fq = q.trim().toLowerCase().normalize('NFD').replace(/[̀-ͯ]/g, '');
  const cities = CITIES.filter((c) => !fq || c[0].toLowerCase().normalize('NFD').replace(/[̀-ͯ]/g, '').includes(fq) || c[1].toLowerCase().includes(fq)).slice(0, 60);
  const near = site ? nearestCity(site.lat, site.lon) : null;
  return html`<div class="fields">
    ${site && html`<p class="soft">Now: <b>${site.name || 'unnamed place'}</b> (${fmtDeg(site.lat, 2)}, ${fmtDeg(site.lon, 2)})${near && near.km < 60 && near.name !== site.name ? `, near ${near.name}` : ''}.</p>`}
    <p class="small muted">The nearest town is precise enough: the alignment takes care of the rest.</p>
    <label class="search"><${Icon} name="find" /><input value=${q} onInput=${(e) => setQ(e.target.value)} placeholder="Town or country" aria-label="Search towns" /></label>
    <div class="city-list">${cities.map((c) => html`<button class="city" aria-pressed=${String(!!site && site.name === c[0])} onClick=${() => saveSite(c[2], c[3], c[4], c[0]).catch((e) => setErr(e.message))}>
      <span>${c[0]}</span><small>${c[1]}</small></button>`)}</div>
    <details open=${!!compact ? undefined : undefined}><summary class="soft" style="padding:8px 0;cursor:pointer">Type coordinates instead</summary>
      <div class="fields" style="margin-top:8px">
        <${Field} type="text" label="Latitude, longitude" value=${typed} placeholder="44.43, 26.10   or   44°26'N 26°06'E" onCommit=${setTyped}
          help="North and east are positive. Degrees with decimals or degrees, minutes, seconds." />
        <${Action} onClick=${async () => {
          const p = parseLatLon(typed);
          if (!p) throw new Error('Could not read those coordinates.');
          const c = nearestCity(p.lat, p.lon);
          await saveSite(p.lat, p.lon, site?.elev || 0, c && c.km < 30 ? `near ${c.name}` : 'My site');
        }}>Use these coordinates</${Action}>
      </div></details>
    ${err && html`<p class="f-err">${err}</p>`}
  </div>`;
}

function SitePage() {
  const s = useStore((x) => x.settings);
  return html`<div class="page">
    <${PageTitle} title="Location and time" onBack=${() => back(['more', 'settings'])} />
    <div class="card"><${SiteEditor} /></div>
    ${s && html`<div class="card fields">
      <${FieldFor} s=${s} path="site.elev" label="Elevation" kind="num" extra=${{ unit: 'm', min: -500, max: 9000 }} />
      <${FieldFor} s=${s} path="site.name" label="Name" kind="text" />
      <p class="small muted">Time zone: UTC${s.site.tz >= 0 ? '+' : '−'}${Math.abs(s.site.tz / 60)} (taken from this phone). The telescope gets the date and time from the phone every time you connect.</p>
    </div>`}
  </div>`;
}

// ---------- optics and eyepieces
function OpticsPage() {
  const s = useStore((x) => x.settings);
  const [draft, setDraft] = useState({ name: '', focal: '', afov: '' });
  if (!s) return html`<div class="empty">Loading settings…</div>`;
  const o = s.optics;
  const eps = o.eyepieces || [];
  const saveEps = (list, sel = o.eyepiece) => saveSettings({ optics: { eyepieces: list, eyepiece: Math.min(sel, Math.max(0, list.length - 1)) } });
  const tfov = (e) => (e.afov * e.focal) / o.focal; // degrees
  return html`<div class="page">
    <${PageTitle} title="Telescope and eyepieces" onBack=${() => back(['more', 'settings'])} />
    <div class="card fields two">
      <${FieldFor} s=${s} path="optics.aperture" label="Aperture" kind="num" extra=${{ unit: 'mm', min: 20, max: 2000 }} />
      <${FieldFor} s=${s} path="optics.focal" label="Focal length" kind="num" extra=${{ unit: 'mm', min: 100, max: 20000 }} />
    </div>
    <h3 class="section-title">Eyepieces</h3>
    <p class="small muted">The one you use now sets the field circle on the chart, the radar and “In the field!”.</p>
    <ul class="list">${eps.map((e, i) => html`<li key=${i} style="display:flex;align-items:center;gap:8px;padding:8px 0">
      <button class="btn small" style="flex:1;justify-content:flex-start" aria-pressed=${String(i === o.eyepiece)} onClick=${() => saveSettings({ optics: { eyepiece: i } })}>
        ${i === o.eyepiece ? html`<${Icon} name="check" />` : ''}${e.name} · ${Math.round(o.focal / e.focal)}× · field ${(tfov(e) * 60).toFixed(0)}′</button>
      <button class="icon-btn" aria-label=${`Remove ${e.name}`} disabled=${eps.length <= 1} onClick=${() => saveEps(eps.filter((_, k) => k !== i), i < o.eyepiece ? o.eyepiece - 1 : o.eyepiece)}><${Icon} name="trash" size="20" /></button>
    </li>`)}</ul>
    <div class="card fields">
      <h3>Add an eyepiece</h3>
      <${Field} type="text" label="Name" value=${draft.name} placeholder="e.g. 10 mm Plössl" onCommit=${(v) => setDraft({ ...draft, name: v })} />
      <div class="fields two">
        <${Field} label="Focal length" unit="mm" value=${draft.focal} min=${1} max=${100} onCommit=${(v) => setDraft({ ...draft, focal: v })} />
        <${Field} label="Apparent field" unit="°" value=${draft.afov} min=${20} max=${120} onCommit=${(v) => setDraft({ ...draft, afov: v })} help="Printed on it or in its manual (often 50-82°)." />
      </div>
      <${Action} disabled=${!draft.focal || !draft.afov} onClick=${async () => {
        await saveEps([...eps, { name: draft.name || `${draft.focal} mm`, focal: Number(draft.focal), afov: Number(draft.afov) }]);
        setDraft({ name: '', focal: '', afov: '' });
      }}>Add</${Action}>
    </div>
  </div>`;
}

// ---------- WiFi
function WifiPage() {
  const s = useStore((x) => x.settings);
  const [status, setStatus] = useState(null);
  const [scan, setScan] = useState(null);
  const [net, setNet] = useState({ ssid: '', pass: '' });
  if (!s) return html`<div class="empty">Loading settings…</div>`;
  const w = s.wifi;
  return html`<div class="page">
    <${PageTitle} title="WiFi" onBack=${() => back(['more', 'settings'])} />
    <div class="card"><${Action} cls="small" onClick=${async () => setStatus(await call('wifi.status'))}>Show the connection status</${Action}>
      ${status && html`<${KV} rows=${[['Hotspot', status.apOn ? `${status.apSsid} on ${status.apIp} (${status.apClients} connected)` : 'off'], ['Home WiFi', status.staConnected ? `${status.staSsid}, ${status.staIp} (${status.staRssi} dBm)` : 'not connected']]} />`}</div>
    <div class="card fields">
      <h3>The telescope’s own hotspot</h3>
      <p class="small soft">Used in the field. If you change these while connected through it, reconnect your phone with the new name and password.</p>
      <${FieldFor} s=${s} path="wifi.apSsid" label="Name" kind="text" />
      <${Field} type="password" label="Password (8-63 characters)" value=${w.apPass} autocomplete="new-password" onCommit=${(v) => saveSettings({ wifi: { apPass: v } }).catch((e) => toast(e.message, { error: true }))} />
      <${FieldFor} s=${s} path="wifi.apChannel" label="Channel" kind="num" extra=${{ min: 1, max: 13 }} />
      <${FieldFor} s=${s} path="wifi.apAlways" label="Hotspot always on" kind="bool" extra=${{ help: 'Off = only when the home WiFi is not in range.' }} />
      <${FieldFor} s=${s} path="wifi.hostname" label="Network name" kind="text" extra=${{ help: 'At home: http://telescope.local (letters, digits, -).' }} />
    </div>
    <div class="card fields">
      <h3>Home WiFi</h3>
      <p class="small soft">At home the telescope joins your WiFi, so you can use it from the house (up to 3 networks).</p>
      ${w.sta.map((n, i) => html`<div style="display:flex;align-items:center;gap:8px"><span style="flex:1">${n.ssid}</span>
        <button class="icon-btn" aria-label=${`Forget ${n.ssid}`} onClick=${() => saveSettings({ wifi: { sta: w.sta.filter((_, k) => k !== i) } })}><${Icon} name="trash" size="20" /></button></div>`)}
      <${Action} cls="small" busyText="Scanning…" onClick=${async () => setScan(await scanWifi(setScan))}>Scan for networks</${Action}>
      ${scan && (scan.length
        ? html`<div class="chips" style="flex-wrap:wrap">${scan.map((n) => html`<button class="chip" aria-pressed=${String(net.ssid === n.ssid)} onClick=${() => setNet({ ...net, ssid: n.ssid })}>${n.ssid} ${n.rssi} dBm${n.secure ? '' : ' (open)'}</button>`)}</div>`
        : html`<p class="small muted">No networks found.</p>`)}
      <${Field} type="text" label="Network name" value=${net.ssid} onCommit=${(v) => setNet({ ...net, ssid: v })} />
      <${Field} type="password" label="Password" value=${net.pass} autocomplete="new-password" onCommit=${(v) => setNet({ ...net, pass: v })} />
      <${Action} disabled=${!net.ssid || w.sta.length >= 3} onClick=${async () => {
        await saveSettings({ wifi: { sta: [...w.sta, { ssid: net.ssid, pass: net.pass }] } });
        setNet({ ssid: '', pass: '' });
        toast('Saved. The telescope will join it when in range.');
      }}>Add network</${Action}>
    </div>
  </div>`;
}

export function SettingsScreen({ group }) {
  if (group === 'site') return html`<${SitePage} />`;
  if (group === 'optics') return html`<${OpticsPage} />`;
  if (group === 'wifi') return html`<${WifiPage} />`;
  if (group && GROUPS[group]) return html`<${GenericGroup} id=${group} />`;
  const s = useStore((x) => x.settings);
  return html`<div class="page">
    <${PageTitle} title="Settings" onBack=${() => back(['more'])} />
    ${!s && html`<p class="muted">Connecting…</p>`}
    <ul class="list">
      <${MenuItem} icon="horizon" title="Location and time" sub=${s?.site?.name || ''} onClick=${() => go(['more', 'settings', 'site'])} />
      <${MenuItem} icon="eye" title="Telescope and eyepieces" sub=${s ? `${s.optics.aperture} mm f/${(s.optics.focal / s.optics.aperture).toFixed(1)} · ${s.optics.eyepieces[s.optics.eyepiece]?.name || ''}` : ''} onClick=${() => go(['more', 'settings', 'optics'])} />
      <${MenuItem} icon="scope" title="Mount and drives" sub="Gear ratios, directions, speeds" onClick=${() => go(['more', 'settings', 'mount'])} />
      <${MenuItem} icon="park" title="Limits and park" onClick=${() => go(['more', 'settings', 'limits'])} />
      <${MenuItem} icon="bolt" title="Motor currents" sub="Advanced" onClick=${() => go(['more', 'settings', 'motors'])} />
      <${MenuItem} icon="wifi" title="WiFi" sub=${s?.wifi?.apSsid || ''} onClick=${() => go(['more', 'settings', 'wifi'])} />
      <${MenuItem} icon="fan" title="Fan and dew heater" onClick=${() => go(['more', 'settings', 'thermal'])} />
      <${MenuItem} icon="battery" title="Battery" sub=${s?.power?.type || ''} onClick=${() => go(['more', 'settings', 'power'])} />
      <${MenuItem} icon="led" title="LED radar and lights" onClick=${() => go(['more', 'settings', 'leds'])} />
      <${MenuItem} icon="apps" title="Other apps (protocols)" onClick=${() => go(['more', 'settings', 'proto'])} />
      <${MenuItem} icon="wand" title="Setup wizard" sub="Mount checks, step by step" onClick=${() => go(['setup'])} />
      <${MenuItem} icon="save" title="Backup, restore and update" onClick=${() => go(['more', 'update'])} />
      <${MenuItem} icon="pulse" title="Diagnostics" onClick=${() => go(['more', 'diag'])} />
    </ul>
    <div class="card"><h3>Reset</h3>
      <p class="small soft">Settings back to defaults keeps the WiFi. A factory reset erases everything (alignment, calibration, lists, logbook) and restarts.</p>
      <div class="row-btns">
        <${Action} confirm=${{ title: 'Reset settings?', text: 'All settings go back to the defaults; WiFi stays.', ok: 'Reset' }} onClick=${async () => { const r = await call('settings.reset', { keepNetwork: true }); await refreshSettings(); toast('Settings reset'); return r; }}>Reset settings</${Action}>
        <${Action} confirm=${{ title: 'Erase everything?', text: 'Settings, WiFi, alignment, calibration, lists and logbook are erased, then the telescope restarts with its own hotspot. Download a backup first if unsure.', ok: 'Erase', danger: true }}
          onClick=${async () => { await call('system.factoryReset', { confirm: true }); toast('Erasing and restarting…'); }}>Factory reset</${Action}>
      </div>
    </div>
  </div>`;
}

