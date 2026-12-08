// Minimal Chrome DevTools Protocol client for headless Chromium (node built-ins + global WebSocket).
import { spawn } from 'node:child_process';
import { mkdtempSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

export async function launch({ port = 9333, chromium = process.env.CHROMIUM || '/usr/bin/chromium', profileDir } = {}) {
  const dir = profileDir || mkdtempSync(join(process.env.SCRATCH || tmpdir(), 'chr-'));
  const proc = spawn(chromium, [
    '--headless=new', `--remote-debugging-port=${port}`, `--user-data-dir=${dir}`, '--no-first-run',
    '--no-default-browser-check', '--disable-extensions', '--disable-background-networking', '--disable-sync',
    '--hide-scrollbars', '--mute-audio', '--autoplay-policy=no-user-gesture-required', '--disable-features=Translate',
    'about:blank',
  ], { stdio: ['ignore', 'ignore', 'pipe'] });
  let stderr = '';
  proc.stderr.on('data', (d) => (stderr += d));
  let wsUrl = null;
  for (let i = 0; i < 100 && !wsUrl; i++) {
    await sleep(100);
    try {
      const r = await fetch(`http://127.0.0.1:${port}/json/version`);
      wsUrl = (await r.json()).webSocketDebuggerUrl;
    } catch (e) {
      /* not yet */
    }
  }
  if (!wsUrl) {
    proc.kill('SIGKILL');
    throw new Error(`chromium did not start: ${stderr.slice(0, 500)}`);
  }
  const cdp = await connectCdp(wsUrl);
  return {
    cdp,
    async close() {
      try {
        await cdp.send('Browser.close');
      } catch (e) {
        /* ignore */
      }
      await sleep(200);
      proc.kill('SIGKILL');
      if (!profileDir) rmSync(dir, { recursive: true, force: true });
    },
    newPage: (opts) => newPage(cdp, opts),
  };
}

async function connectCdp(url) {
  const ws = new WebSocket(url);
  await new Promise((res, rej) => {
    ws.onopen = res;
    ws.onerror = rej;
  });
  let id = 0;
  const pending = new Map();
  const handlers = new Set();
  ws.onmessage = (ev) => {
    const msg = JSON.parse(ev.data);
    if (msg.id && pending.has(msg.id)) {
      const p = pending.get(msg.id);
      pending.delete(msg.id);
      if (msg.error) p.reject(new Error(`${p.method}: ${msg.error.message}`));
      else p.resolve(msg.result);
    } else if (msg.method) for (const h of handlers) h(msg);
  };
  return {
    send(method, params = {}, sessionId) {
      const mid = ++id;
      ws.send(JSON.stringify({ id: mid, method, params, ...(sessionId ? { sessionId } : {}) }));
      return new Promise((resolve, reject) => pending.set(mid, { resolve, reject, method }));
    },
    on(fn) {
      handlers.add(fn);
      return () => handlers.delete(fn);
    },
    close: () => ws.close(),
  };
}

async function newPage(cdp, { width = 412, height = 915, dpr = 2.625, mobile = true, clockMs = null } = {}) {
  const { targetId } = await cdp.send('Target.createTarget', { url: 'about:blank' });
  const { sessionId } = await cdp.send('Target.attachToTarget', { targetId, flatten: true });
  const s = (m, p) => cdp.send(m, p, sessionId);
  const errors = [];
  const logs = [];
  let navCount = 0;
  cdp.on((msg) => {
    if (msg.sessionId !== sessionId) return;
    if (msg.method === 'Runtime.exceptionThrown') errors.push(msg.params.exceptionDetails.exception?.description || msg.params.exceptionDetails.text);
    if (msg.method === 'Runtime.consoleAPICalled') {
      const text = msg.params.args.map((a) => a.value ?? a.description ?? '').join(' ');
      logs.push(`${msg.params.type}: ${text}`);
      if (msg.params.type === 'error') errors.push(text);
    }
    if (msg.method === 'Log.entryAdded' && msg.params.entry.level === 'error') errors.push(`${msg.params.entry.text} ${msg.params.entry.url || ''}`);
  });
  await s('Page.enable');
  await s('Runtime.enable');
  await s('Log.enable');
  await s('Emulation.setDeviceMetricsOverride', { width, height, deviceScaleFactor: dpr, mobile });
  if (mobile) await s('Emulation.setTouchEmulationEnabled', { enabled: true, maxTouchPoints: 5 });
  if (clockMs != null) {
    // Pretend it is `clockMs` now (the clock keeps running): same shift as the mock server's --at.
    await s('Page.addScriptToEvaluateOnNewDocument', {
      source: `(() => { const off = ${clockMs} - Date.now(); const RD = Date;
        class D extends RD { constructor(...a) { if (a.length) super(...a); else super(RD.now() + off); } static now() { return RD.now() + off; } }
        D.UTC = RD.UTC; D.parse = RD.parse; window.Date = D; })();`,
    });
  }
  const page = {
    sessionId, errors, logs, send: s,
    // Full navigation (a query string that changes each time forces a new document even when only
    // the #hash differs, which would otherwise be a same-document navigation without a load event).
    async goto(url, waitMs = 0) {
      let off;
      const loaded = new Promise((res) => {
        off = cdp.on((msg) => {
          if (msg.sessionId === sessionId && msg.method === 'Page.loadEventFired') res();
        });
      });
      const u = new URL(url);
      u.searchParams.set('nav', String(++navCount));
      await s('Page.navigate', { url: u.toString() });
      await Promise.race([loaded, sleep(10000)]);
      off();
      if (waitMs) await sleep(waitMs);
    },
    async eval(expr) {
      const r = await s('Runtime.evaluate', { expression: expr, awaitPromise: true, returnByValue: true });
      if (r.exceptionDetails) throw new Error(`eval failed: ${r.exceptionDetails.exception?.description || r.exceptionDetails.text}\n${expr.slice(0, 200)}`);
      return r.result.value;
    },
    async waitFor(expr, timeout = 8000) {
      const t0 = Date.now();
      for (;;) {
        let v = null;
        try {
          v = await page.eval(expr);
        } catch (e) {
          /* not yet */
        }
        if (v) return v;
        if (Date.now() - t0 > timeout) throw new Error(`timeout waiting for ${expr}`);
        await sleep(100);
      }
    },
    // Click the first element matching a selector whose text includes `text` (optional).
    async click(selector, text = null) {
      const ok = await page.eval(`(() => { const els = [...document.querySelectorAll(${JSON.stringify(selector)})];
        const el = els.find((e) => ${text == null ? 'true' : `e.textContent.includes(${JSON.stringify(text)})`});
        if (!el) return false; el.scrollIntoView({block:'center'}); el.click(); return true; })()`);
      if (!ok) throw new Error(`click: no ${selector}${text ? ` with text "${text}"` : ''}`);
      await sleep(150);
    },
    async screenshot(file, { full = false } = {}) {
      const r = await s('Page.captureScreenshot', { format: 'png', captureBeyondViewport: full });
      writeFileSync(file, Buffer.from(r.data, 'base64'));
      return file;
    },
    sleep,
    close: () => cdp.send('Target.closeTarget', { targetId }),
  };
  return page;
}

export { sleep };
