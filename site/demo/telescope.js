// The demo's stand-in for the telescope: the firmware, compiled to WebAssembly, runs in this page. The web
// interface is the unchanged one from the board; this file gives it a WebSocket and the files it fetches.
(() => {
  const RealDate = Date, realFetch = window.fetch.bind(window);

  // It is always a dark evening here: between 22:00 and 04:00 the real time, otherwise 22:30 today.
  const t0 = new RealDate(), hour = t0.getHours();
  let shift = 0;
  if (hour >= 4 && hour < 22) shift = new RealDate(t0).setHours(22, 30, 0, 0) - t0.getTime();
  if (shift) {
    window.Date = class extends RealDate {
      constructor(...a) {
        if (a.length) super(...a);
        else super(RealDate.now() + shift);
      }
      static now() {
        return RealDate.now() + shift;
      }
    };
  }

  // The place follows the visitor's clock, so evening here is evening there. (Winter time: summer time
  // would put the site 15° too far east.)
  const y = t0.getFullYear();
  const tzWinter = -Math.max(new RealDate(y, 0, 1).getTimezoneOffset(), new RealDate(y, 6, 1).getTimezoneOffset());
  const tzNow = -t0.getTimezoneOffset();
  const lon = Math.max(-179, Math.min(179, tzWinter / 4)), lat = 45;

  const fw = createTelescope().then((m) => {
    const text = (name, ...args) => m.ccall(name, 'string', args.map((a) => (typeof a === 'string' ? 'string' : 'number')), args);
    m.ccall('demo_begin', null, ['number', 'number', 'number', 'number'], [Date.now(), tzNow, lat, lon]);
    let last = performance.now();
    setInterval(() => {
      const now = performance.now();
      // A page in the background gets few timer calls: the telescope sleeps meanwhile.
      m.ccall('demo_step', null, ['number'], [Math.min(0.25, (now - last) / 1000)]);
      last = now;
    }, 20);
    return { text };
  });

  class DemoSocket {
    constructor() {
      this.readyState = 0;
      fw.then(({ text }) => {
        if (this.readyState) return;
        this.text = text;
        this.readyState = 1;
        this.onopen?.({});
        this.give(JSON.stringify({ t: 'hello', fw: text('demo_version'), sim: true }));
        this.timer = setInterval(() => this.give(text('demo_state')), 100);
      }).catch((e) => console.error('demo:', e));
    }
    give(data) {
      if (this.readyState === 1) this.onmessage?.({ data });
    }
    send(data) {
      const reply = this.text('demo_rpc', data);
      setTimeout(() => this.give(reply), 15);
    }
    close() {
      if (this.readyState === 3) return;
      this.readyState = 3;
      clearInterval(this.timer);
      setTimeout(() => this.onclose?.({}), 0);
    }
  }
  window.WebSocket = DemoSocket;

  // Firmware updates are the one upload the interface makes with XMLHttpRequest.
  window.XMLHttpRequest = class {
    constructor() {
      this.upload = {};
      this.status = 501;
      this.responseText = '{"ok":false,"error":"This works on the real telescope, not in the demo."}';
    }
    open() {}
    setRequestHeader() {}
    send() {
      setTimeout(() => this.onload?.(), 100);
    }
  };
  window.fetch = (url, opt) => {
    const u = String(url);
    if (u.startsWith('/cat/')) return realFetch(u.slice(1), opt);
    if (u.startsWith('/api/')) return Promise.resolve(new Response(JSON.stringify({ ok: false, error: 'This works on the real telescope, not in the demo.' }), { status: 501, headers: { 'Content-Type': 'application/json' } }));
    return realFetch(url, opt);
  };
  document.addEventListener('click', (e) => {
    const a = e.target.closest?.('a[href^="/api/"]');
    if (!a) return;
    e.preventDefault();
    fw.then(({ text }) => {
      const link = document.createElement('a');
      link.href = URL.createObjectURL(new Blob([text('demo_file', a.getAttribute('href'))]));
      link.download = a.getAttribute('download') || 'file.txt';
      link.click();
      setTimeout(() => URL.revokeObjectURL(link.href), 10000);
    });
  }, true);

  // Push-to needs a hand on the tube: the strip above the interface lends one.
  document.addEventListener('DOMContentLoaded', () => {
    const push = document.getElementById('push');
    push.onclick = () => {
      const t = window.dobSim?.store.st?.mount?.target;
      if (t) window.dobSim.call('sim.pushTo', { ra: t.raJ, dec: t.decJ }).catch(() => {});
    };
    setInterval(() => {
      const m = window.dobSim?.store.st?.mount;
      push.hidden = !(m?.target && !m.target.inField && m.target.reachable && !m.slewing);
    }, 300);
  });
  fw.catch(() => {
    document.getElementById('app').textContent = 'The demo needs a browser with WebAssembly.';
  });
})();
