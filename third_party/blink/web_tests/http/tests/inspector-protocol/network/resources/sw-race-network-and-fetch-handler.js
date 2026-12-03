self.addEventListener('install', event => {
  // Each rule starts a network load and the fetch event at the same time.
  event.waitUntil(event.addRoutes([
    {
      condition: {urlPattern: '/**/resource.php??*'},
      source: 'race-network-and-fetch-handler'
    },
    {
      condition: {urlPattern: '/**/hello-world.html??race-network-wins'},
      source: 'race-network-and-fetch-handler'
    },
    {
      condition: {urlPattern: '/**/image-404.php??race-network-404'},
      source: 'race-network-and-fetch-handler'
    },
  ]));
  self.skipWaiting();
});
self.addEventListener('activate', e => e.waitUntil(self.clients.claim()));
self.addEventListener('fetch', e => {
  const url = e.request.url;
  if (url.includes('resource.php')) {
    // The server delays before it sends headers, so this response wins.
    e.respondWith(new Response('from fetch handler',
                               {headers: {'Content-Type': 'text/plain'}}));
  } else if (url.includes('race-network-wins')) {
    // This response is slow, so the network response wins the race.
    e.respondWith(new Promise(
        resolve => setTimeout(() => resolve(new Response('late fetch handler')),
                              1500)));
  } else if (url.includes('race-network-404')) {
    // The network returns HTTP 404 over HTTPS, so the race client rejects it
    // and waits for this handler. Awaiting fetch(e.request) consumes the
    // deduped network response so that the network load finishes before this
    // synthetic response returns to the page.
    e.respondWith((async () => {
      const networkResponse = await fetch(e.request);
      await networkResponse.text();
      return new Response(
          `from fetch handler after network ${networkResponse.status}`,
          {headers: {'Content-Type': 'text/plain'}});
    })());
  }
});
