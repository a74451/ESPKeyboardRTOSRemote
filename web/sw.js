// ESPKey Remote — keeps the app working offline. Bump VERSION when any file changes.
const VERSION = 'espkey-remote-v6';
const FILES = [
  './', 'index.html', 'app.css?v=3', 'app.js?v=5', 'manifest.webmanifest', 'help.html',
  'icons/icon.svg', 'icons/icon-192.png', 'icons/icon-512.png', 'icons/icon-maskable-512.png',
];

self.addEventListener('install', (e) => {
  e.waitUntil(caches.open(VERSION).then((c) => c.addAll(FILES)).then(() => self.skipWaiting()));
});

self.addEventListener('activate', (e) => {
  e.waitUntil(caches.keys()
    .then((names) => Promise.all(names.filter((n) => n.startsWith('espkey-remote-') && n !== VERSION).map((n) => caches.delete(n))))
    .then(() => self.clients.claim()));
});

// Pages: network first (to get updates), copy as fallback. Other files: copy first.
self.addEventListener('fetch', (e) => {
  const req = e.request;
  if (req.method !== 'GET' || new URL(req.url).origin !== location.origin) return;
  if (req.mode === 'navigate') {
    e.respondWith(fetch(req).then((r) => {
      const copy = r.clone();
      caches.open(VERSION).then((c) => c.put(req, copy));
      return r;
    }).catch(() => caches.match(req).then((r) => r || caches.match('index.html'))));
    return;
  }
  e.respondWith(caches.match(req).then((r) => r || fetch(req)));
});
