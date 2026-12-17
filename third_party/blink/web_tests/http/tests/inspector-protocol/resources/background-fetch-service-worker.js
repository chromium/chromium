let releaseCompletion;
const holdPromise = new Promise(resolve => {
  releaseCompletion = resolve;
});

async function notifyClients(message) {
  const matchedClients = await clients.matchAll({includeUncontrolled: true});
  for (const client of matchedClients) {
    client.postMessage(message);
  }
}

self.addEventListener('backgroundfetchsuccess', event => {
  event.waitUntil(notifyClients('fetch success').then(() => holdPromise));
});

self.addEventListener('backgroundfetchfail', event => {
  event.waitUntil(notifyClients('fetch failure'));
});

self.addEventListener('backgroundfetchabort', event => {
  event.waitUntil(notifyClients('fetch abort'));
});

self.addEventListener('message', event => {
  if (event.data === 'release') {
    const port = event.ports[0];
    releaseCompletion();
    holdPromise.then(() => port?.postMessage('released'));
  }
});
