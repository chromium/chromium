// Creates a |worker_type| ("dedicated", "shared" or "service") worker from
// |script_url|, and resolves with the first message it posts, "SCRIPT_RAN"
// from a script which ran. A shared worker gets the name |name|, which should
// be unique, so that an instance from another test isn't reused. A service
// worker is unregistered once it posted.
//
// If the worker's script fails to load, e.g. because the policy of the
// document blocks it, resolves with "LOAD_FAILED". The document may report the
// violation after that, see load_frame().
function create_worker(worker_type, script_url, {name} = {}) {
  return new Promise(resolve => {
    const load_failed = () => resolve('LOAD_FAILED');
    switch (worker_type) {
      case 'dedicated': {
        const worker = new Worker(script_url);
        worker.onmessage = e => resolve(e.data);
        worker.onerror = load_failed;
        break;
      }
      case 'shared': {
        const worker = new SharedWorker(script_url, name);
        worker.port.onmessage = e => resolve(e.data);
        worker.onerror = load_failed;
        break;
      }
      case 'service': {
        // A service worker which doesn't control a document yet posts to all
        // window clients, see workerScript.js.
        const registration = navigator.serviceWorker.register(script_url);
        navigator.serviceWorker.addEventListener('message', async e => {
          await (await registration).unregister();
          resolve(e.data);
        }, {once: true});
        registration.catch(load_failed);
        break;
      }
    }
  });
}
