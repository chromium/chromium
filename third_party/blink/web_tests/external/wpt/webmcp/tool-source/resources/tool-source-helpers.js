// Helpers for ToolSource tests.

const kToolsFramePath = '/webmcp/tool-source/resources/tools-frame.html';

// Returns the URL of a test frame on `origin` that registers `tools`, exposed
// to `exposedTo`.
function toolsFrameUrl(origin = self.origin, tools = [], exposedTo = []) {
  const params = new URLSearchParams();
  params.set('tools', tools.join(','));
  for (const exposed of exposedTo) {
    params.append('exposedTo', exposed);
  }
  return `${origin}${kToolsFramePath}?${params}`;
}

// Resolves once the test frame in the window `getWin()` returns tells this
// document that its tools are registered. `getWin` is called when the message
// arrives, so the window may be created after this is called.
function toolsFrameReady(getWin) {
  return new Promise(resolve => {
    window.addEventListener('message', function listener(e) {
      if (e.source === getWin() && e.data?.action === 'toolsFrameReady') {
        window.removeEventListener('message', listener);
        resolve();
      }
    });
  });
}

// Adds an iframe that loads the test frame at `url`, and waits for it to
// register its tools. The frame has the `tools` permissions policy for any
// origin it navigates to.
async function addFrame(t, url) {
  const iframe = document.createElement('iframe');
  iframe.allow = 'tools *';
  iframe.src = url;
  const ready = toolsFrameReady(() => iframe.contentWindow);
  document.body.appendChild(iframe);
  t.add_cleanup(() => iframe.remove());
  await ready;
  return iframe;
}

// Navigates `iframe` to the test frame at `url`, and waits for it to register
// its tools.
async function navigateFrame(iframe, url) {
  const ready = toolsFrameReady(() => iframe.contentWindow);
  iframe.src = url;
  await ready;
}

// Opens a popup that loads the test frame at `url`, and waits for it to
// register its tools.
async function openPopup(t, url) {
  let popup;
  const ready = toolsFrameReady(() => popup);
  popup = window.open(url);
  t.add_cleanup(() => popup.close());
  await ready;
  return popup;
}
