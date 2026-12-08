// Entry point. Paint first, then connect, then fetch the catalogues in the background.
import { render } from 'preact';
import { html } from './ui/html.js';
import { App } from './ui/app.js';
import { applyTheme } from './ui/store.js';
import { connect } from './ui/conn.js';
import { startSync, loadCatalogs } from './ui/data.js';
import { initWake } from './ui/wake.js';

applyTheme();
startSync();
connect();
render(html`<${App} />`, document.getElementById('app'));
initWake();
// Catalogues (~480 KB gzipped) after first paint; the HTTP cache keeps them for next time.
const idle = window.requestIdleCallback || ((f) => setTimeout(f, 200));
idle(() => loadCatalogs(), { timeout: 1500 });
