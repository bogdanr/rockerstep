// Sky calibration (once): measure 12-16 stars spread over the sky; the telescope fits its small
// mechanical errors and GoTo becomes precise to a few arcminutes everywhere.
import { useMemo, useState } from 'preact/hooks';
import { html, Icon } from './html.js';
import { useStore, useTick, toast } from './store.js';
import { call } from './conn.js';
import { Action, PageTitle, SkyDot } from './kit.js';
import { go, back } from './router.js';
import { useSite, useHorizon, refreshAlign, loadCatalogs } from './data.js';
import { Pad } from './control.js';
import { pickCalibrationStars } from '../lib/calib.js';
import { fmtArcmin, skyPlace, fmtMag } from '../lib/format.js';

export function CalibScreen() {
  const a = useStore((s) => s.align);
  const live = useStore((s) => ({ aligned: !!s.st?.align?.aligned, slewing: !!s.st?.mount?.slewing, free: !!s.st?.mount?.axes?.every((x) => x.free), conn: s.conn.status, az: s.st?.mount?.az ?? 0 }));
  const cat = useStore((s) => s.cat);
  const site = useSite();
  const horizon = useHorizon();
  const tick = useTick(60000);
  const [running, setRunning] = useState(false);
  const [skipped, setSkipped] = useState([]);
  const [current, setCurrent] = useState(null);
  const [preview, setPreview] = useState(null);
  if (!cat) loadCatalogs();
  const points = a?.calib?.list || [];
  const doneNames = new Set(points.map((p) => p.name));
  const plan = useMemo(() => {
    if (!cat || !site) return [];
    return pickCalibrationStars(cat, tick, site, { count: 15, horizonFn: horizon, startAz: live.az })
      .filter((s) => !doneNames.has(s.name) && !skipped.includes(s.name));
  }, [cat, site, tick, horizon, points.length, skipped.length]);
  const target = 12;
  const next = current || plan[0];
  const goTo = async (s) => {
    const st = cat.stars;
    const args = { ra: st.ra[s.index], dec: st.dec[s.index], pmra: st.pmra[s.index], pmdec: st.pmdec[s.index], name: s.name };
    if (live.free) await call('mount.target', { ...args, radar: true });
    else await call('mount.goto', args);
    setCurrent({ ...s, args });
  };
  const record = async () => {
    // Same star as the GoTo: J2000 position with its proper motion (the telescope brings it to date).
    const r = await call('calib.add', { ...current.args, name: current.name });
    await refreshAlign();
    setCurrent(null);
    setPreview(null);
    toast(`${current.name} recorded`);
    return r;
  };
  const fit = async (apply) => {
    const r = await call('calib.fit', { apply });
    await refreshAlign();
    setPreview(r);
    if (apply) toast('Calibration applied');
  };
  return html`<div class="page">
    <${PageTitle} title="Sky calibration" onBack=${() => back(['more'])} />
    ${!running && html`<div class="card">
      <h2>${a?.calibrated ? 'Calibrated' : 'Why calibrate?'}</h2>
      <p class="soft">Every telescope has small mechanical errors: the tube not exactly square to its axis, the base not perfectly flat, the azimuth disc not perfectly round. Measuring about ${target} stars spread over the sky lets the telescope correct them, so GoTo lands within a few arcminutes everywhere. Do it once on a clear night (20-30 minutes); it is kept for good.</p>
      ${a?.calib?.last && html`<p class="soft">Last fit: errors went from ${fmtArcmin(a.calib.last.rmsBefore)} to <b>${fmtArcmin(a.calib.last.rmsAfter)}</b>.</p>`}
    </div>`}
    ${!live.aligned && html`<div class="warn-box"><b>Align first.</b><p class="soft small">Two or three stars are enough; the calibration builds on it.</p>
      <button class="btn small" onClick=${() => go(['align'])}>Align now</button></div>`}
    <div class="card">
      <div style="display:flex;justify-content:space-between;align-items:baseline"><h3>Measured stars</h3><span class="tnum soft">${points.length} of ${target}+</span></div>
      <div class="progress"><i style=${`width:${Math.min(100, (points.length / target) * 100)}%`}></i></div>
      ${points.length > 0 && html`<table class="pts"><thead><tr><th>Star</th><th class="r">Off by</th><th></th></tr></thead><tbody>
        ${points.map((p) => html`<tr key=${p.id}><td>${p.name}</td><td class="r">${p.resAz || p.resAlt ? fmtArcmin(Math.hypot(p.resAz, p.resAlt) / 60) : '—'}</td>
          <td class="r"><button class="icon-btn" aria-label=${`Remove ${p.name}`} onClick=${() => call('calib.remove', { id: p.id }).then(refreshAlign).catch((e) => toast(e.message, { error: true }))}><${Icon} name="trash" size="18" /></button></td></tr>`)}
      </tbody></table>`}
    </div>
    ${live.aligned && !running && html`<button class="btn primary big wide" onClick=${() => setRunning(true)}>${points.length ? 'Continue measuring' : 'Start'}</button>`}
    ${running && next && html`<div class="card">
      <p class="muted small">Next star</p>
      <div class="where"><${SkyDot} az=${next.az} alt=${next.alt} size=${64} />
        <div class="w-text"><b>${next.name}</b><span>${skyPlace(next.az, next.alt)} · ${fmtMag(next.mag)}</span></div></div>
      ${!current ? html`<div class="row-btns">
          <${Action} cls="primary" disabled=${live.conn !== 'open'} onClick=${() => goTo(next)}>${live.free ? 'Guide me there' : 'Go there'}</${Action}>
          <button class="btn" onClick=${() => setSkipped([...skipped, next.name])}>Skip this star</button></div>`
        : html`<div class="fields">
          <p class="soft">${live.slewing ? 'Moving…' : `Centre ${current.name} exactly ${live.free ? 'by hand' : 'with the arrows'}, then tap Done. Use your highest power if you can.`}</p>
          ${!live.free && html`<${Pad} small=${true} />`}
          <div class="row-btns">
            <${Action} cls="primary" disabled=${live.slewing} onClick=${record}>Done</${Action}>
            <button class="btn" onClick=${() => { setSkipped([...skipped, current.name]); setCurrent(null); }}>Skip</button>
          </div></div>`}
    </div>`}
    ${running && !next && html`<div class="empty">No more suitable stars right now. Fit with what you have, or continue later.</div>`}
    ${points.length >= 6 && html`<div class="card">
      <h3>Fit</h3>
      <p class="small soft">${points.length < target ? `Works from 6 stars; ${target} or more spread all around give the best result.` : 'Enough stars for a good fit.'}</p>
      <${Action} onClick=${() => fit(false)}>Preview the result</${Action}>
      ${preview && html`<p>Errors now <b>${fmtArcmin(preview.rmsBefore)}</b>, after calibration <b>${fmtArcmin(preview.rmsAfter)}</b>.</p>`}
      ${preview && !preview.applied && html`<${Action} cls="primary" onClick=${() => fit(true)}>Apply</${Action}>`}
    </div>`}
    ${(points.length > 0 || a?.calibrated) && html`<div class="row-btns">
      ${points.length > 0 && html`<${Action} cls="quiet" confirm=${{ title: 'Clear the measured stars?', text: 'The current calibration stays in use.', ok: 'Clear' }} onClick=${() => call('calib.clear').then(refreshAlign)}>Clear measured stars</${Action}>`}
      ${a?.calibrated && html`<${Action} cls="quiet" confirm=${{ title: 'Remove the calibration?', text: 'GoTo goes back to the plain alignment.', ok: 'Remove' }} onClick=${() => call('calib.reset').then(refreshAlign)}>Remove calibration</${Action}>`}
    </div>`}
  </div>`;
}
