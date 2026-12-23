// The Install panel: one cable, four steps (connect, install, WiFi, settings), one screen at a time.
import { Board, BoardError, firmware, loadTools, pickPort, sleep, supported } from './board.js';
import { dobScene, DOB_AZ } from './lib/dob.js';

const panel = document.getElementById('panel'), view = document.getElementById('view'), drawing = document.getElementById('drawing');
const steps = [...document.querySelectorAll('#steps li')];
const fw = firmware();
fw.then((f) => document.querySelectorAll('.version').forEach((e) => (e.textContent = f.version)), () => {});

let board = null, info = null, settings = null;
let hotspotPass = null; // known only after a clean install or when it was just set
let busy = false; // writing: do not close the page

// ---------- small helpers
function h(tag, props, ...kids) {
  const e = document.createElement(tag);
  for (const [k, v] of Object.entries(props || {})) {
    if (k in e && k !== 'list' && k !== 'pattern') e[k] = v;
    else if (v !== false && v != null) e.setAttribute(k, v === true ? '' : v);
  }
  e.append(...kids.flat().filter((x) => x != null && x !== false));
  return e;
}
const button = (text, onclick, cls = '') => h('button', { type: 'button', className: `btn ${cls}`, onclick }, text);
const actions = (...b) => h('div', { className: 'actions' }, b.filter(Boolean));
const newer = (a, b) => {
  const x = a.split('.').map(Number), y = b.split('.').map(Number);
  return x[0] - y[0] || x[1] - y[1] || x[2] - y[2];
};

// The tube of the drawing rises with the progress: level at the start, straight up when done.
let shown = 0, wanted = 0, raf = 0;
const calm = matchMedia('(prefers-reduced-motion: reduce)');
function tube(share) {
  wanted = share * 90;
  if (calm.matches) shown = wanted;
  if (!raf) raf = requestAnimationFrame(rise);
}
function rise() {
  raf = 0;
  shown += (wanted - shown) * 0.12;
  if (Math.abs(wanted - shown) < 0.1) shown = wanted;
  const arcs = [{ from: 0, to: 90, cls: 'track' }];
  if (shown > 0.5) arcs.push({ from: 0, to: shown, cls: 'reached' });
  const s = dobScene({ az: DOB_AZ, alt: shown, arcs });
  drawing.innerHTML = s.faces.map((f) => `<path class="${f.cls}" d="${f.d}"/>${f.e ? `<path class="te" d="${f.e}"/>` : ''}`).join('');
  if (shown !== wanted) raf = requestAnimationFrame(rise);
}

function show(step, title, ...content) {
  steps.forEach((li, i) => {
    li.className = i < step ? 'past' : i === step ? 'now' : '';
    if (i === step) li.setAttribute('aria-current', 'step');
    else li.removeAttribute('aria-current');
  });
  const head = h('h3', { tabIndex: -1 }, title);
  const first = !view.querySelector('h3');
  view.replaceChildren(head, ...content.filter(Boolean));
  if (!first) {
    head.focus({ preventScroll: true });
    if (panel.getBoundingClientRect().top < 0) panel.scrollIntoView({ block: 'start' });
  }
}
const working = (step, title, text) => show(step, title, h('p', { className: 'wait', role: 'status' }, text));

// ---------- 1 connect
function start() {
  tube(0);
  if (!supported) {
    const copied = h('span', { role: 'status', className: 'soft' });
    show(0, 'This browser cannot reach USB',
      h('p', {}, 'Open this page in Chrome, Edge or Firefox on a computer, or in Chrome on an Android phone with a USB adapter. iPhones and iPads cannot install firmware.'),
      actions(button('Copy the link', async () => {
        await navigator.clipboard.writeText(location.href.split('#')[0]).then(() => (copied.textContent = 'Copied'), () => (copied.textContent = location.href));
      }, 'primary'), copied));
    return;
  }
  show(0, 'Connect the board',
    h('ul', { className: 'checks' },
      h('li', {}, 'Turn the 12–24 V motor supply off. USB powers the board.'),
      h('li', {}, 'Use a USB cable that carries data. Many only charge.'),
      h('li', {}, 'The browser shows a list. Choose ', h('b', {}, 'USB Serial'), ' or ', h('b', {}, 'CH340'), '.')),
    actions(button('Choose the board', connect, 'primary')));
}

async function connect() {
  let port;
  try {
    port = await pickPort();
  } catch (e) {
    if (e.name === 'NotFoundError') return missing();
    return failed(e, connect);
  }
  loadTools().catch(() => {});
  board = new Board(port);
  board.onlost = () => !busy && failed(new BoardError('LOST'), start);
  working(0, 'Looking at the board', 'Asking what runs on it. This takes a few seconds.');
  try {
    await board.open();
    info = await board.hello(8);
    await identified();
  } catch (e) {
    failed(e, connect);
  }
}

// The list was closed without a choice: most often because the board was not in it.
function missing() {
  start();
  view.append(h('details', { open: true }, h('summary', {}, 'Was the board not in the list?'), h('ul', {},
    h('li', {}, 'Try another cable, then another USB port.'),
    h('li', {}, 'Windows and older macOS may need the ', h('a', { href: 'https://www.wch-ic.com/downloads/CH341SER_ZIP.html' }, 'CH340 driver'), '.'),
    h('li', {}, 'On Linux, add your user to the ', h('code', {}, 'dialout'), ' group (', h('code', {}, 'uucp'), ' on Arch) and log in again.'))));
}

// ---------- 2 install
async function identified() {
  const { version } = await fw;
  if (!info) {
    const erase = h('input', { type: 'checkbox', checked: true });
    show(1, `Install Rockerstep ${version}`,
      h('p', {}, 'The board answers, but it does not run a Rockerstep that this page knows. Installing replaces what is on it.'),
      h('p', {}, 'Want to be able to go back? ', h('a', { href: 'https://github.com/bogdanr/rockerstep/blob/main/docs/first-flash.md#before-you-flash' }, 'Save a copy of the old firmware'), ' first.'),
      h('label', { className: 'check' }, erase, h('span', {}, h('b', {}, 'Erase the board first'), h('small', {}, 'Old firmware leaves data behind that gets in the way. Untick only to keep the settings of an earlier Rockerstep.'))),
      actions(button('Install', () => install(erase.checked), 'primary'), button('Cancel', disconnect)));
    return;
  }
  settings = await board.call('settings.get');
  const c = newer(version, info.fw);
  if (c > 0) {
    show(1, `Update to ${version}`,
      h('p', {}, `The board runs Rockerstep ${info.fw}. Your settings, alignment and calibration stay.`),
      actions(button('Update', () => install(false), 'primary'), button('Skip', wifi)));
    return;
  }
  tube(1);
  show(1, c === 0 ? 'Up to date' : 'Newer than this page',
    h('p', {}, c === 0 ? `The board runs Rockerstep ${info.fw}, the current version.` : `The board runs Rockerstep ${info.fw}; this page has ${version}.`),
    actions(button('WiFi and settings', wifi, 'primary'), button(c === 0 ? 'Install again' : `Install ${version}`, () => install(false))));
}

async function install(erase) {
  const bar = h('progress', { max: 100, 'aria-label': 'Progress' }), pct = h('b', {}, ''), left = h('span', {}, 'Starting');
  show(1, 'Installing', h('p', {}, 'Leave the cable in and this page open.'), h('div', { className: 'meter' }, bar, h('p', { className: 'nums' }, pct, left)));
  busy = true;
  let lock = null, t0 = 0;
  try {
    lock = await navigator.wakeLock?.request('screen').catch(() => null);
    const files = await (await fw).files();
    await board.install(files, erase, (name, share) => {
      if (name === 'start') left.textContent = 'Starting the installer on the board';
      if (name === 'erase') left.textContent = 'Erasing. About half a minute.';
      if (name !== 'write') return;
      t0 ||= performance.now();
      bar.value = share * 100;
      pct.textContent = `${Math.floor(share * 100)}%`;
      tube(share * 0.95);
      const s = ((performance.now() - t0) / 1000) * (1 / share - 1);
      left.textContent = share < 0.05 ? 'Writing' : s > 90 ? `About ${Math.round(s / 60)} minutes left` : s > 8 ? `About ${Math.ceil(s / 5) * 5} seconds left` : 'Almost done';
    });
    busy = false;
    bar.removeAttribute('value');
    pct.textContent = '';
    left.textContent = 'The board is starting';
    info = await board.hello(erase ? 40 : 20);
    if (!info) throw new BoardError('START');
    settings = await board.call('settings.get');
    if (erase) hotspotPass = 'telescope';
    tube(1);
    await wifi(true);
  } catch (e) {
    busy = false;
    if (e.code === 'KEEP') keep(e.message);
    else failed(e, () => install(erase));
  } finally {
    lock?.release().catch(() => {});
  }
}

// It did not answer, yet there is a Rockerstep in its flash.
function keep(version) {
  tube(0);
  show(1, 'This board already has Rockerstep',
    h('p', {}, `It did not answer over the cable, but version ${version} is on it. Nothing was changed yet. Keep its settings, alignment and calibration?`),
    actions(button('Install and keep them', () => install(false), 'primary'), button('Erase everything', () => install('sure')), button('Cancel', disconnect)));
}

// ---------- 3 WiFi
const bars = (rssi) => {
  const n = rssi >= -55 ? 4 : rssi >= -67 ? 3 : rssi >= -75 ? 2 : 1;
  const e = h('span', { className: 'bars', role: 'img', 'aria-label': ['', 'weak', 'fair', 'good', 'strong'][n] + ' signal' });
  for (let i = 1; i <= 4; i++) e.append(h('i', { className: i <= n ? 'on' : '' }));
  return e;
};

async function wifi(fresh = false) {
  const title = fresh === true ? 'Installed. Now your home WiFi' : 'Home WiFi';
  try {
    const st = await board.call('wifi.status');
    if (st.staConnected && fresh !== 'change') {
      show(2, 'On your WiFi', h('p', {}, 'The telescope is connected to ', h('b', {}, st.staSsid), '.'),
        actions(button('Continue', form, 'primary'), button('Use another network', () => wifi('change'))));
      return;
    }
    working(2, title, 'Looking for networks');
    let list = await board.networks();
    if (!list.length) {
      await sleep(1500); // the radio may still be starting
      list = await board.networks();
    }
    networks(title, list);
  } catch (e) {
    failed(e, () => wifi(fresh));
  }
}

function networks(title, list, chosen = null, problem = '') {
  const pass = h('input', { type: 'password', name: 'pass', maxLength: 63, autocomplete: 'off', required: true });
  const name = h('input', { name: 'ssid', maxLength: 32, autocomplete: 'off', required: true });
  const nameRow = h('label', { hidden: true }, 'Network name', name);
  const passRow = h('label', { hidden: true }, 'Password', h('span', { className: 'reveal' }, pass,
    h('button', { type: 'button', 'aria-pressed': 'false', onclick: (e) => {
      const on = pass.type === 'password';
      pass.type = on ? 'text' : 'password';
      e.target.textContent = on ? 'Hide' : 'Show';
      e.target.setAttribute('aria-pressed', String(on));
    } }, 'Show')));
  const join = h('button', { type: 'submit', className: 'btn primary', disabled: true }, 'Join');
  let net = null;
  const pick = (n, focus) => {
    net = n;
    nameRow.hidden = !!n.ssid;
    name.required = !n.ssid;
    passRow.hidden = !n.secure;
    pass.required = n.secure && !!n.ssid;
    join.disabled = false;
    if (focus) (n.ssid ? pass : name).focus();
  };
  const row = (n) => {
    const r = h('input', { type: 'radio', name: 'net', onchange: () => pick(n, false) });
    if (chosen && n.ssid === chosen) {
      r.checked = true;
      queueMicrotask(() => pick(n, true));
    }
    return h('label', {}, r, h('span', {}, n.ssid || 'Another network'), n.ssid ? h('small', {}, n.secure ? '' : 'open') : '', n.ssid ? bars(n.rssi) : '');
  };
  const f = h('form', { className: 'wifi', onsubmit: async (e) => {
    e.preventDefault();
    const ssid = net.ssid || name.value;
    working(2, `Joining ${ssid}`, 'Checking the password. This can take half a minute.');
    try {
      await board.join(ssid, net.secure ? pass.value : '');
      await form();
    } catch (err) {
      if (err.code === 'WIFI') networks(title, net.ssid ? list : [{ ssid, rssi: -60, secure: true }, ...list], ssid, `The telescope could not join ${ssid}. Check the password and try again.`);
      else failed(err, () => wifi('change'));
    }
  } },
  problem && h('p', { className: 'problem', role: 'alert' }, problem),
  h('div', { className: 'nets', role: 'radiogroup', 'aria-label': 'Networks' }, list.map(row), row({ ssid: '', secure: true })),
  nameRow, passRow,
  actions(join, button('Search again', () => wifi('change')), button('Skip', form)));
  show(2, title, h('p', {}, 'Handy at home: any device in the house can open the telescope’s page. In the field it makes its own WiFi, so you can skip this.'), f);
}

// ---------- 4 settings
const fieldset = (legend, ...kids) => h('fieldset', {}, h('legend', {}, legend), kids);
const row = (...kids) => h('div', { className: 'row' }, kids);
const num = (label, name, value, min, max, step = 'any') => h('label', {}, label, h('input', { type: 'number', name, value, min, max, step, required: true, inputMode: 'decimal' }));

async function form() {
  try {
    await board.call('time.set', { utcMs: Date.now(), tzMin: -new Date().getTimezoneOffset() });
    settings = await board.call('settings.get');
  } catch (e) {
    return failed(e, form);
  }
  const s = settings, was = {
    lat: +s.site.lat.toFixed(5), lon: +s.site.lon.toFixed(5), elev: Math.round(s.site.elev),
    aperture: s.optics.aperture, focal: s.optics.focal, apSsid: s.wifi.apSsid, hostname: s.wifi.hostname,
  };
  const sensors = s.axes.map((a) => a.encoder);
  const note = h('span', { className: 'soft', role: 'status' }, 'North and east are positive.');
  const problem = h('p', { className: 'problem', role: 'alert', hidden: true });
  const radio = (v, text) => h('label', {}, h('input', { type: 'radio', name: 'sensors', value: v, checked: sensors[0] === sensors[1] && sensors[0] === (v === '1') }), text);
  const f = h('form', {},
    fieldset('Where you observe',
      row(num('Latitude', 'lat', was.lat, -90, 90), num('Longitude', 'lon', was.lon, -180, 180), num('Height, m', 'elev', was.elev, -500, 9000, 1)),
      h('div', { className: 'inline' }, button('Use my location', () => locate(f, note)), note)),
    fieldset('Your telescope',
      row(num('Aperture, mm', 'aperture', was.aperture, 20, 2000), num('Focal length, mm', 'focal', was.focal, 100, 20000)),
      h('div', { className: 'choice', role: 'radiogroup', 'aria-label': 'Angle sensors' }, h('span', {}, 'Angle sensors'), radio('1', 'Fitted'), radio('0', 'Not fitted'))),
    fieldset('Its own WiFi, for the field',
      row(h('label', {}, 'Name', h('input', { name: 'apSsid', value: was.apSsid, maxLength: 32, required: true, autocomplete: 'off' })),
        h('label', {}, 'New password', h('input', { name: 'apPass', minLength: 8, maxLength: 63, placeholder: hotspotPass || 'unchanged', autocomplete: 'off' })))),
    fieldset('Its address at home',
      h('label', { className: 'host' }, h('span', { className: 'suffix' }, h('input', { name: 'hostname', value: was.hostname, maxLength: 31, pattern: '[a-z0-9\\-]+', title: 'a–z, 0–9 and -', required: true, autocomplete: 'off', 'aria-label': 'Address at home' }), '.local'))),
    problem,
    actions(h('button', { type: 'submit', className: 'btn primary' }, 'Save'), button('Skip', finish)));
  f.onsubmit = async (e) => {
    e.preventDefault();
    const v = f.elements, p = {};
    const put = (group, key, x) => x !== was[key] && ((p[group] ??= {})[key] = x);
    for (const key of ['lat', 'lon', 'elev']) put('site', key, Number(v[key].value));
    for (const key of ['aperture', 'focal']) put('optics', key, Number(v[key].value));
    put('wifi', 'apSsid', v.apSsid.value.trim());
    put('wifi', 'hostname', v.hostname.value);
    if (v.apPass.value) (p.wifi ??= {}).apPass = v.apPass.value;
    if (v.sensors.value && sensors.some((x) => x !== (v.sensors.value === '1'))) p.axes = [0, 1].map(() => ({ encoder: v.sensors.value === '1' }));
    try {
      if (Object.keys(p).length) {
        const r = await board.call('settings.set', p);
        settings = r.settings;
        if (r.warnings) throw new Error(`Not saved: ${r.warnings}`);
        if (p.wifi?.apPass) hotspotPass = p.wifi.apPass;
      }
      await finish();
    } catch (err) {
      if (err.code === 'LOST') return failed(err, start);
      problem.textContent = err.code === 'SILENT' ? 'The board did not answer. Try again.' : err.message;
      problem.hidden = false;
    }
  };
  show(3, 'A few settings', h('p', {}, 'The setup wizard on the telescope asks for these too. They are quicker to type here.'), f);
}

function locate(f, note) {
  if (!navigator.geolocation) return (note.textContent = 'This browser cannot tell the location. Type it in.');
  note.textContent = 'Looking';
  navigator.geolocation.getCurrentPosition(({ coords: c }) => {
    f.elements.lat.value = +c.latitude.toFixed(5);
    f.elements.lon.value = +c.longitude.toFixed(5);
    if (c.altitude != null) f.elements.elev.value = Math.round(c.altitude);
    note.textContent = `Within ${c.accuracy < 1000 ? `${Math.round(c.accuracy)} m` : `${Math.round(c.accuracy / 1000)} km`}.`;
  }, (e) => (note.textContent = e.code === 1 ? 'The browser did not allow it. Type it in.' : 'No location found. Type it in.'), { timeout: 15000, maximumAge: 600000 });
}

// ---------- done
async function qr(text, label) {
  const { qrEncode } = await loadTools();
  const { data, size } = qrEncode(text, { ecc: 'M', border: 3 });
  let d = '';
  data.forEach((r, y) => r.forEach((on, x) => on && (d += `M${x} ${y}h1v1h-1z`)));
  const e = h('div', { className: 'qr' });
  e.innerHTML = `<svg viewBox="0 0 ${size} ${size}" role="img" shape-rendering="crispEdges"><path fill="#000" d="${d}"/></svg>`;
  e.firstChild.setAttribute('aria-label', label);
  return e;
}
const esc = (s) => s.replace(/([\\;,:"])/g, '\\$1');

async function finish() {
  try {
    const st = await board.call('wifi.status'), ap = settings.wifi.apSsid;
    const home = st.staConnected && h('div', { className: 'way' },
      await qr(`http://${st.staIp}/`, 'QR code that opens the telescope’s page'),
      h('div', {}, h('h4', {}, 'At home'), h('p', {}, 'Scan with a phone on the same WiFi, or open ', h('a', { href: `http://${st.staIp}/`, target: '_blank', rel: 'noopener' }, st.staIp), '.')));
    const field = h('div', { className: 'way' },
      hotspotPass && await qr(`WIFI:T:WPA;S:${esc(ap)};P:${esc(hotspotPass)};;`, 'QR code that joins the telescope’s WiFi'),
      h('div', {}, h('h4', {}, 'In the field'), h('p', {}, hotspotPass ? 'Scan to join the telescope’s own WiFi, ' : 'Join the telescope’s own WiFi, ', h('b', {}, ap),
        hotspotPass ? [' (password ', h('b', {}, hotspotPass), ')'] : ' (with the password you set, or “telescope”)', '. Then open ', h('b', {}, '192.168.4.1'), '.')));
    tube(1);
    show(4, 'Ready', h('p', {}, settings.setupDone ? 'Unplug the cable when you like. The rest happens on your phone.' : 'The rest happens on your phone. A setup wizard there checks the motors and measures how far the tube can swing.'),
      h('div', { className: 'ways' }, home, field), actions(home && h('a', { className: 'btn primary', href: `http://${st.staIp}/`, target: '_blank', rel: 'noopener' }, 'Open the telescope’s page'), button('Disconnect', disconnect)));
  } catch (e) {
    failed(e, finish);
  }
}

async function disconnect() {
  const b = board;
  board = null;
  if (b) b.onlost = null;
  await b?.close();
  start();
}

// ---------- when something goes wrong: what happened, and what to do
const TROUBLE = {
  BUSY: ['The port is in use', 'Another program or tab is using the board. Close it (a serial monitor, a slicer) and try again.'],
  LOST: ['The board was disconnected', 'Check the cable, then connect again.'],
  SILENT: ['The board stopped answering', 'Unplug it, plug it back in and try again.'],
  BOOT: ['The board did not start its installer', 'Hold the BOOT button on the board while you press Try again, and let go when the writing starts.'],
  WRITE: ['Writing stopped', 'The board is not harmed. Try again; if it keeps happening, use a shorter cable or another USB port.'],
  START: ['Installed, but the board does not answer', 'Press its reset button or unplug it for a moment, then connect again.'],
  DOWNLOAD: ['The firmware could not be downloaded', 'Check the internet connection and try again.'],
};
async function failed(e, again) {
  busy = false;
  console.error(e);
  let [title, text] = TROUBLE[e.code] || ['Something went wrong', e.message];
  if (e.code === 'CHIP') [title, text] = ['This is another kind of board', `It has an ${e.message}. Rockerstep runs on the FYSETC E4, which has an ESP32. Nothing was changed.`];
  if (e.code === 'FLASH') [title, text] = ['Not enough memory on this board', `It has ${e.message} of flash and Rockerstep needs 16 MB. Nothing was changed.`];
  const log = board?.log.slice(-120).join('\n');
  const b = board;
  if (b) {
    b.onlost = null;
    // A port still in our hands goes back, so that the next try starts clean.
    if (['LOST', 'START', 'SILENT'].includes(e.code)) {
      board = null;
      await b.close().catch(() => {});
      again = connect;
    }
  }
  const at = steps.findIndex((li) => li.classList.contains('now'));
  show(Math.max(0, at), title, h('p', {}, text), actions(button('Try again', () => {
    if (board) board.onlost = () => !busy && failed(new BoardError('LOST'), start);
    again();
  }, 'primary'), button('Start over', disconnect)),
  log && h('details', {}, h('summary', {}, 'Technical log'), h('pre', { tabIndex: 0 }, `${e.code || e.name}: ${e.message}\n\n${log}`)));
}

addEventListener('beforeunload', (e) => busy && e.preventDefault());
rise();
start();

// ---------- the demo in its phone frame (on small screens the link simply opens it)
const demo = document.getElementById('demo-start');
demo.addEventListener('click', (e) => {
  if (innerWidth < 800 || e.ctrlKey || e.metaKey || e.shiftKey) return;
  e.preventDefault();
  const f = h('iframe', { src: 'demo/', title: 'Rockerstep interface with a simulated telescope' });
  demo.replaceWith(f);
  f.focus();
});
