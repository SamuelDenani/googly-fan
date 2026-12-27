// Network first, so an update is never stuck; the cache only keeps the shell openable
// (it then says "Sem conexão"). The fan's state is never cached: it arrives over /ws.
const CACHE = 'googly-fan-v1';
const SHELL = ['/', '/app.css', '/app.js', '/icon.svg', '/icon-192.png', '/manifest.webmanifest'];

self.addEventListener('install', (event) => {
  event.waitUntil(caches.open(CACHE).then((cache) => cache.addAll(SHELL)).then(() => self.skipWaiting()));
});

self.addEventListener('activate', (event) => {
  event.waitUntil(
    caches.keys()
      .then((keys) => Promise.all(keys.filter((key) => key !== CACHE).map((key) => caches.delete(key))))
      .then(() => self.clients.claim()),
  );
});

self.addEventListener('fetch', (event) => {
  const { pathname, origin } = new URL(event.request.url);
  if (event.request.method !== 'GET' || origin !== location.origin || !SHELL.includes(pathname)) return;
  event.respondWith(
    fetch(event.request)
      .then((response) => {
        // Behind a proxy a stopped server is a 502, not a failed request.
        if (response.status >= 502) return caches.match(event.request).then((hit) => hit ?? response);
        if (response.ok) {
          const copy = response.clone();
          event.waitUntil(caches.open(CACHE).then((cache) => cache.put(event.request, copy)));
        }
        return response;
      })
      .catch(() => caches.match(event.request)),
  );
});
