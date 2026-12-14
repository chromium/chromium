function sendMessage(targetWindow, msg) {
  return new Promise((resolve) => {
    const channel = new MessageChannel();
    channel.port1.onmessage = (ev) => resolve(ev.data);
    targetWindow.postMessage(msg, '*', [channel.port2]);
  });
}

function nextRaf() {
  return new Promise((resolve) => requestAnimationFrame(resolve));
}
