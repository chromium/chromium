self.addEventListener('install', () => self.skipWaiting());
self.addEventListener('activate', e => e.waitUntil(self.clients.claim()));
self.addEventListener('fetch', e => {
  if (e.request.url.includes('sw-respond=1')) {
    e.respondWith(
        new Response('from sw', {headers: {'Content-Type': 'text/plain'}}));
  }
});
