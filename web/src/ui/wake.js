// Keep the screen awake while the page is visible, and full-screen mode.
// The Wake Lock API needs a secure context (https), which the telescope's plain-http hotspot is not,
// so the usual path is the fallback: a tiny muted looping video (714-byte black WebM, made with
// ffmpeg), started on the first tap, which keeps Android Chrome from dimming the screen.
import { update } from './store.js';

const VIDEO = 'data:video/webm;base64,GkXfo59ChoEBQveBAULygQRC84EIQoKEd2VibUKHgQJChYECGFOAZwEAAAAAAAKaEU2bdLpNu4tTq4QVSalmU6yBoU27i1OrhBZUrmtTrIHYTbuMU6uEElTDZ1OsggE0TbuMU6uEHFO7a1OsggKE7AEAAAAAAABZAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAVSalmsirXsYMPQkBNgI1MYXZmNjMuMTYuMTAwV0GNTGF2ZjYzLjE2LjEwMESJiECvQAAAAAAAFlSua9euAQAAAAAAAE7XgQFzxYi3n6fsuOwKmpyBACK1nIN1bmSIgQCGhVZfVlA4g4EBI+ODhB3NZQDgkLCBELqBEJqBAlWwhFW5gQFV7oEA7AEAAAAAAAACAAASVMNn/HNzoGPAgGfImkWjh0VOQ09ERVJEh41MYXZmNjMuMTYuMTAwc3PWY8CLY8WIt5+n7LjsCppnyKFFo4dFTkNPREVSRIeUTGF2YzYzLjI0LjEwMCBsaWJ2cHhnyKFFo4hEVVJBVElPTkSHkzAwOjAwOjA0LjAwMDAwMDAwMAAfQ7Z1QMnngQCjo4EAAIAQAgCdASoQABAAAEcIhYWIhYSIAgIADA1gAP7/q1CAo5WBAfQAsQEAARAQABgAGFgv9AAIAACjlYED6ACxAQABEBAAGAAYWC/0AAgAAKOVgQXcALEBAAEQEAAYABhYL/QACAAAo5WBB9AAsQEAARAQABgAGFgv9AAIAACjlYEJxACxAQABEBAAGAAYWC/0AAgAAKOVgQu4ALEBAAEQEAAYABhYL/QACAAAo5WBDawAsQEAARAQFGAAYWC/0AAgAAAcU7trkbuPs4EAt4r3gQHxggG18IED';

let lock = null;
let video = null;
let mode = 'off';

async function requestLock() {
  if (!('wakeLock' in navigator) || document.visibilityState !== 'visible') return false;
  try {
    lock = await navigator.wakeLock.request('screen');
    lock.addEventListener('release', () => {
      lock = null;
    });
    setMode('wakelock');
    return true;
  } catch (e) {
    return false;
  }
}

function setMode(m) {
  mode = m;
  update({ wake: m });
}

function startVideo() {
  if (!video) {
    video = document.createElement('video');
    video.setAttribute('playsinline', '');
    video.setAttribute('muted', '');
    video.setAttribute('aria-hidden', 'true');
    video.muted = true;
    video.loop = true;
    video.className = 'wake-video';
    video.src = VIDEO;
    document.body.appendChild(video);
  }
  const p = video.play();
  if (p && p.then) p.then(() => setMode('video')).catch(() => setMode('off'));
}

export function initWake() {
  requestLock().then((ok) => {
    if (ok) return;
    // Fallback needs a user gesture.
    const first = () => {
      window.removeEventListener('pointerdown', first, true);
      requestLock().then((ok2) => ok2 || startVideo());
    };
    window.addEventListener('pointerdown', first, true);
  });
  document.addEventListener('visibilitychange', () => {
    if (document.visibilityState !== 'visible') return;
    if (mode === 'wakelock' && !lock) requestLock();
    if (mode === 'video' && video && video.paused) video.play().catch(() => {});
  });
}

export const wakeMode = () => mode;

export function toggleFullscreen() {
  const d = document;
  if (d.fullscreenElement) return d.exitFullscreen && d.exitFullscreen();
  const el = d.documentElement;
  if (el.requestFullscreen) return el.requestFullscreen({ navigationUI: 'hide' }).catch(() => {});
}
