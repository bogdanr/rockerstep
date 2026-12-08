// The application shell: status bar, alerts, the current screen, overlays and navigation.
import { useEffect, useLayoutEffect } from 'preact/hooks';
import { html } from './html.js';
import { useStore, forceTheme } from './store.js';
import { useRoute, replace, closeOverlay } from './router.js';
import { StatusBar, Alerts, Tabs, StatusSheet } from './shell.js';
import { DialogHost, ToastHost, Sheet } from './kit.js';
import { FindScreen } from './find.js';
import { ObjectCard } from './card.js';
import { ChartScreen } from './chart.js';
import { RadarOverlay } from './radar.js';
import { ControlPanel, useMoving, stopAll } from './control.js';
import { AlignScreen } from './align.js';
import { MoreScreen, ComfortScreen, HorizonScreen, AppsScreen, UpdateScreen, DiagScreen, AboutScreen } from './more.js';
import { SettingsScreen } from './settings.js';
import { Wizard } from './wizard.js';
import { CalibScreen } from './calib.js';
import { SimPanel } from './simpanel.js';

function Screen({ path, q }) {
  const [a, b, c] = path;
  switch (a) {
    case 'chart': return html`<${ChartScreen} centreKey=${q.c} />`;
    case 'align': return html`<${AlignScreen} sub=${b} />`;
    case 'setup': return html`<${Wizard} step=${b} />`;
    case 'more':
      switch (b) {
        case 'comfort': return html`<${ComfortScreen} />`;
        case 'calib': return html`<${CalibScreen} />`;
        case 'horizon': return html`<${HorizonScreen} />`;
        case 'settings': return html`<${SettingsScreen} group=${c} />`;
        case 'apps': return html`<${AppsScreen} />`;
        case 'update': return html`<${UpdateScreen} />`;
        case 'diag': return html`<${DiagScreen} />`;
        case 'about': return html`<${AboutScreen} />`;
        default: return html`<${MoreScreen} />`;
      }
    default: return html`<${FindScreen} />`;
  }
}

export function App() {
  const { path, q } = useRoute();
  const moving = useMoving();
  const setup = useStore((s) => (s.settings ? !!s.settings.setupDone : null));
  // First run: open the setup wizard (until done, unless postponed for this session).
  useEffect(() => {
    if (setup === false && path[0] !== 'setup' && !sessionStorage.getItem('dob.setupLater')) replace(['setup', 'welcome']);
  }, [setup]);
  // The setup wizard is always in the Dark theme; the user's theme comes back when it closes.
  const inSetup = path[0] === 'setup';
  useLayoutEffect(() => forceTheme(inSetup ? 'dark' : null), [inSetup]);
  const tab = inSetup ? 'more' : path[0];
  const flush = path[0] === 'chart';
  return html`<div class="app">
    <${StatusBar} themeToggle=${!inSetup} />
    <${Alerts} />
    <main class=${'main' + (flush ? ' flush' : '')} id="main">
      <${Screen} path=${path} q=${q} />
    </main>
    ${path[0] !== 'setup' && html`<${Tabs} tab=${tab} moving=${moving} />`}
    ${moving && !q.pad && !inSetup && html`<button class="stop-fab" onClick=${stopAll} aria-label="Stop the telescope">STOP</button>`}
    ${q.o && html`<${ObjectCard} objKey=${q.o} />`}
    ${q.pad && html`<${Sheet} onClose=${() => closeOverlay('pad')} label="Move the telescope"><${ControlPanel} /></${Sheet}>`}
    ${q.radar && html`<${RadarOverlay} />`}
    ${q.status && html`<${StatusSheet} />`}
    <${SimPanel} />
    <${DialogHost} />
    <${ToastHost} />
  </div>`;
}
