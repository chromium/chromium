const children = new Map();

function defaultChildUrl() {
  return new URL('child-worker-helper.js', self.location.href).href;
}

onconnect = ({ports: [clientPort]}) => {
  clientPort.onmessage = event => {
    const msg = event.data;
    const transferredPorts = event.ports || [];
    const hasReplyPort =
        Boolean(msg && msg.useReplyPort && transferredPorts[0]);
    const replyPort = hasReplyPort ? transferredPorts[0] : clientPort;
    let replied = false;
    const reply = data => {
      if (hasReplyPort) {
        if (replied) {
          return;
        }
        replied = true;
        replyPort.postMessage(data);
        replyPort.close();
      } else {
        replyPort.postMessage(data);
      }
    };

    try {
      if (!msg || typeof msg !== 'object') {
        reply({error: 'invalid command'});
        return;
      }

      if (msg.cmd === 'close-self') {
        reply({closing: true});
        self.close();
        return;
      }

      if (typeof Worker === 'undefined') {
        reply({error: 'Worker is unavailable in SharedWorkerGlobalScope'});
        return;
      }

      const key = msg.key || 'default';

      switch (msg.cmd) {
        case 'spawn': {
          let entry = children.get(key);
          if (!entry || msg.recreate) {
            if (entry) {
              entry.worker.terminate();
              children.delete(key);
            }
            const url = msg.url || defaultChildUrl();
            const worker = new Worker(url, {type: msg.type || 'classic'});
            const newEntry = {
              worker,
              url,
              pendingError: null,
              activeSendCount: 0,
            };
            worker.addEventListener('error', e => {
              e.preventDefault();
              if (newEntry.activeSendCount === 0 &&
                  newEntry.pendingError === null) {
                newEntry.pendingError = e.message || 'child error';
              }
            });
            entry = newEntry;
            children.set(key, entry);
          }
          reply({spawned: true, url: entry.url});
          return;
        }

        case 'send': {
          const entry = children.get(key);
          if (!entry) {
            reply({error: `no child for key ${key}`});
            return;
          }
          if (entry.pendingError !== null) {
            const error = entry.pendingError;
            entry.pendingError = null;
            reply({error});
            return;
          }
          const {worker} = entry;
          const {port1, port2} = new MessageChannel();
          let settled = false;
          entry.activeSendCount++;
          const cleanup = () => {
            entry.activeSendCount--;
            port1.onmessage = null;
            port1.onmessageerror = null;
            port1.close();
            worker.removeEventListener('error', onError);
          };
          const onError = e => {
            if (settled) {
              return;
            }
            settled = true;
            e.preventDefault();
            cleanup();
            reply({error: e.message || 'child error'});
          };
          port1.onmessage = e => {
            if (settled) {
              return;
            }
            settled = true;
            cleanup();
            reply(e.data);
          };
          port1.onmessageerror = () => {
            if (settled) {
              return;
            }
            settled = true;
            cleanup();
            reply({error: 'child reply deserialization error'});
          };
          worker.addEventListener('error', onError);
          try {
            worker.postMessage(msg.payload, [port2]);
          } catch (e) {
            settled = true;
            cleanup();
            port2.close();
            reply({error: String(e)});
          }
          return;
        }

        case 'terminate': {
          const entry = children.get(key);
          if (entry) {
            entry.worker.terminate();
            children.delete(key);
          }
          reply({terminated: Boolean(entry)});
          return;
        }

        default:
          reply({error: `unknown cmd: ${msg.cmd}`});
      }
    } catch (e) {
      reply({error: String(e)});
    }
  };
};
