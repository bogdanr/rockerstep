// Developer helper for the simulator only: window.dobSim in the console, and a small panel with
// ?sim=1 when system.info.simulator is true. Moves the simulated telescope "by hand" (sim.pushTo).
import { useState } from 'preact/hooks';
import { html } from './html.js';
import { store, useStore } from './store.js';
import { call } from './conn.js';
import { search } from '../lib/search.js';
import { keyOfRef, resolveKey } from './objects.js';
import { siteOf, saveSettings } from './data.js';

// Wait until the simulator's "hand" has finished a sim.push / sim.pushTo.
async function handIdle(timeoutMs = 90000) {
  const t0 = Date.now();
  for (;;) {
    const s = await call('sim.state');
    if (s.hand === 'idle') return s;
    if (Date.now() - t0 > timeoutMs) throw new Error('the simulated hand did not finish');
    await new Promise((r) => setTimeout(r, 200));
  }
}

export const dobSim = {
  call,
  // Change settings through the app (its copy updates too): dobSim.saveSettings({axes: [{}, {motorReverse: true}]})
  saveSettings,
  state: (a = {}) => call('sim.state', a),
  // Move the telescope by hand onto a J2000 position and wait until it is there.
  pushTo: async (ra, dec) => {
    await call('sim.pushTo', { ra, dec });
    return handIdle();
  },
  // Push at az/alt degrees per second for ms milliseconds, and wait.
  push: async (az, alt, ms) => {
    await call('sim.push', { az, alt, ms });
    return handIdle(ms + 30000);
  },
  // Push to a catalogue object by name: await dobSim.pushToName('Vega')
  pushToName: async (q) => {
    const r = search(store.cat.index, q)[0];
    if (!r) throw new Error(`not found: ${q}`);
    const o = resolveKey(store.cat, keyOfRef(r.ref), Date.now(), siteOf());
    await dobSim.pushTo(o.ra, o.dec);
    return o.title;
  },
  leds: () => call('sim.leds'),
  set: (a) => call('sim.set', a),
  store, // for tests: read-only look at the app state
};
if (typeof window !== 'undefined') window.dobSim = dobSim;

export function SimPanel() {
  const isSim = useStore((s) => !!(s.sys && s.sys.simulator));
  const [q, setQ] = useState('Vega');
  const [m, setM] = useState('sim.state');
  const [args, setArgs] = useState('{}');
  const [out, setOut] = useState('');
  const [open, setOpen] = useState(true);
  if (!isSim || !/[?&]sim=1/.test(location.search + location.hash)) return null;
  const run = async (fn) => {
    try {
      const r = await fn();
      setOut(typeof r === 'string' ? r : JSON.stringify(r, null, 1).slice(0, 1500));
    } catch (e) {
      setOut(`error: ${e.message}`);
    }
  };
  if (!open) return html`<button class="btn small sim-panel" style="width:auto" onClick=${() => setOpen(true)}>sim</button>`;
  return html`<div class="sim-panel" aria-label="Simulator panel">
    <div style="display:flex;justify-content:space-between"><b>Simulator</b><button class="btn small quiet" onClick=${() => setOpen(false)}>hide</button></div>
    <div style="display:flex;gap:6px"><input class="input-wrap" style="flex:1;padding:6px" value=${q} onInput=${(e) => setQ(e.target.value)} />
      <button class="btn small" onClick=${() => run(() => dobSim.pushToName(q))}>Push to</button></div>
    <div style="display:flex;gap:6px"><input class="input-wrap" style="flex:1;padding:6px" value=${m} onInput=${(e) => setM(e.target.value)} />
      <input class="input-wrap" style="flex:1;padding:6px" value=${args} onInput=${(e) => setArgs(e.target.value)} />
      <button class="btn small" onClick=${() => run(() => call(m, JSON.parse(args || '{}')))}>Call</button></div>
    ${out && html`<pre class="log" style="max-height:30dvh">${out}</pre>`}
  </div>`;
}
