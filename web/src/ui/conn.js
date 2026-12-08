// The one WebSocket to the telescope: JSON-RPC calls, the state stream, reconnects.
// Nothing is queued while offline: calls fail at once with a plain message, so nothing moves later
// by surprise.
import { store, update } from './store.js';

let ws = null;
let nextId = 1;
const pending = new Map();
let retry = 0;
let retryTimer = 0;
let watchdog = 0;
let lastMsg = 0;
const listeners = { open: new Set(), state: new Set() };

export const isOpen = () => !!ws && ws.readyState === 1;
export function on(evt, fn) {
  listeners[evt].add(fn);
  return () => listeners[evt].delete(fn);
}

function wsUrl() {
  const proto = location.protocol === 'https:' ? 'wss:' : 'ws:';
  return `${proto}//${location.host}/ws`;
}

export function connect() {
  clearTimeout(retryTimer);
  if (ws && (ws.readyState === 0 || ws.readyState === 1)) return;
  let sock;
  try {
    sock = new WebSocket(wsUrl());
  } catch (e) {
    scheduleRetry();
    return;
  }
  ws = sock;
  update({ conn: { ...store.conn, status: store.conn.everOpen ? 'reconnecting' : 'connecting' } });
  sock.onopen = () => {
    if (ws !== sock) return;
    retry = 0;
    lastMsg = Date.now();
    update({ conn: { ...store.conn, status: 'open', since: Date.now(), everOpen: true } });
    sendTime();
    for (const fn of listeners.open) fn();
  };
  sock.onmessage = (ev) => {
    if (ws !== sock) return;
    lastMsg = Date.now();
    let msg;
    try {
      msg = JSON.parse(ev.data);
    } catch (e) {
      return;
    }
    if (msg.t === 'state') {
      update({ st: msg });
      for (const fn of listeners.state) fn(msg);
    } else if (msg.t === 'res') {
      const p = pending.get(msg.id);
      if (!p) return;
      pending.delete(msg.id);
      clearTimeout(p.timer);
      if (msg.ok) p.resolve(msg.r);
      else p.reject(rpcError(msg.code, msg.text || msg.code));
    } else if (msg.t === 'hello') {
      update({ conn: { ...store.conn, fw: msg.fw, sim: !!msg.sim } });
    }
  };
  sock.onclose = () => {
    if (ws !== sock) return;
    ws = null;
    failAll('The connection to the telescope was lost.');
    update({ conn: { ...store.conn, status: 'reconnecting', since: Date.now() } });
    scheduleRetry();
  };
  sock.onerror = () => {
    /* onclose follows */
  };
  clearInterval(watchdog);
  watchdog = setInterval(() => {
    // Half-open sockets (phone switched networks): no state for 4 s means dead.
    if (ws === sock && sock.readyState === 1 && Date.now() - lastMsg > 4000) {
      try {
        sock.close();
      } catch (e) {
        /* ignore */
      }
      sock.onclose();
    }
  }, 1000);
}

function scheduleRetry() {
  clearTimeout(retryTimer);
  const delay = [300, 700, 1200, 2000, 3000][Math.min(retry++, 4)];
  retryTimer = setTimeout(connect, delay);
}

function failAll(text) {
  for (const [id, p] of pending) {
    clearTimeout(p.timer);
    p.reject(rpcError('OFFLINE', text));
    pending.delete(id);
  }
}

function rpcError(code, text) {
  const e = new Error(text);
  e.code = code;
  return e;
}

// Call a method. Rejects with Error(text) carrying .code.
export function call(m, a = {}, { timeout = 8000 } = {}) {
  if (!isOpen()) return Promise.reject(rpcError('OFFLINE', 'Not connected to the telescope.'));
  const id = nextId++;
  return new Promise((resolve, reject) => {
    const timer = setTimeout(() => {
      pending.delete(id);
      reject(rpcError('TIMEOUT', 'The telescope did not answer.'));
    }, timeout);
    pending.set(id, { resolve, reject, timer });
    try {
      ws.send(JSON.stringify({ id, m, a }));
    } catch (e) {
      pending.delete(id);
      clearTimeout(timer);
      reject(rpcError('OFFLINE', 'Not connected to the telescope.'));
    }
  });
}

// Fire-and-forget (joystick): no reply tracking needed beyond errors.
export function send(m, a = {}) {
  if (!isOpen()) return false;
  call(m, a).catch(() => {});
  return true;
}

export function sendTime() {
  return call('time.set', { utcMs: Date.now(), tzMin: -new Date().getTimezoneOffset() }).catch(() => {});
}

// Reconnect quickly when the page comes back (phone unlocked, tab switched back).
if (typeof document !== 'undefined') {
  document.addEventListener('visibilitychange', () => {
    if (document.visibilityState === 'visible') {
      if (!isOpen()) {
        retry = 0;
        connect();
      } else sendTime();
    }
  });
  window.addEventListener('online', () => {
    if (!isOpen()) connect();
  });
}
