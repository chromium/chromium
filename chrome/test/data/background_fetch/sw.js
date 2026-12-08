// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Service Worker initialization listeners.
self.addEventListener('install', e => e.waitUntil(skipWaiting()));
self.addEventListener('activate', e => e.waitUntil(clients.claim()));

// Posts |msg| to background_fetch.js.
function postToWindowClients(msg) {
  return clients.matchAll({ type: 'window' }).then(clientWindows => {
    for (const client of clientWindows) client.postMessage(msg);
  });
}

self.addEventListener('message', e => {
  let url = '/background_fetch/types_of_cheese.txt';
  if (e.data && e.data.url) {
    url = e.data.url;
  }
  const id = 'sw-fetch-' + Math.random().toString();
  const fetchPromise = self.registration.backgroundFetch.fetch(id, url);
  if (e.data === 'fetchnowait')
    postToWindowClients('ok');
  else if (e.data === 'fetch' || (e.data && e.data.url))
    fetchPromise.catch(e => {
      postToWindowClients('permissionerror');
    });
  else if (e.data === 'fetch_resolves')
    fetchPromise.then(() => postToWindowClients('resolved'))
                .catch(e => {
                  postToWindowClients(e.name);
                });
  else
    postToWindowClients('unexpected message');
});

// Background Fetch event listeners.
self.addEventListener('backgroundfetchsuccess', e => {
  e.waitUntil(e.updateUI({title: 'New Fetched Title!'}).then(async () => {
    if (e.registration.id === 'check-response-type') {
      const records = await e.registration.matchAll();
      const response = await records[0].responseReady;
      return postToWindowClients(response.type);
    }
    if (e.registration.id === 'check-secret-header') {
      const records = await e.registration.matchAll();
      const response = await records[0].responseReady;
      const val = response.headers.get('X-Secret-Server-Header');
      return postToWindowClients(val ? val : 'null');
    }
    if (e.registration.id.startsWith('check-response-body')) {
      const records = await e.registration.matchAll();
      const response = await records[0].responseReady;
      return postToWindowClients(await response.text());
    }
    if (e.registration.id === 'check-parallel-response-body') {
      const records = await e.registration.matchAll();
      const response = await records[0].responseReady;
      const text = await response.text();
      return postToWindowClients(`${response.type}:len=${text.length}:auth=${
          text.includes('S')}:pub=${text.includes('P')}`);
    }
    return postToWindowClients(e.type);
  }));
});

self.addEventListener('backgroundfetchfail', e => {
  e.waitUntil(e.updateUI({title: 'New Failed Title!'}).then(
      () => postToWindowClients(e.type)));
});

self.addEventListener('backgroundfetchabort', e => {
  e.waitUntil(postToWindowClients(e.type));
});

self.addEventListener('backgroundfetchclick', e => {
  e.waitUntil(clients.openWindow(
      '/background_fetch/background_fetch.html?clickevent'));
});
