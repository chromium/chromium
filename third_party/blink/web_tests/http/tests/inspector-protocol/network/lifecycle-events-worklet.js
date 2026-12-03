(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      `Tests the connection and security fields of a script loaded on an ` +
      `audio worklet target.`);

  const base = 'https://127.0.0.1:8443/inspector-protocol/network/resources/';

  await dp.Page.enable();
  await session.navigate(base + 'hello-world.html');
  await dp.Target.setAutoAttach(
      {autoAttach: true, waitForDebuggerOnStart: true, flatten: true});

  const attached = dp.Target.onceAttachedToTarget(
      event => event.params.targetInfo.type === 'worklet');
  const addModule =
      session.evaluateAsync(`new AudioContext().audioWorklet.addModule('${
          base}audio-worklet-processor.js')`);

  const workletSession = session.createChild((await attached).params.sessionId);
  const wdp = workletSession.protocol;
  await wdp.Network.enable();
  await wdp.Network.setCacheDisabled({cacheDisabled: true});
  let scriptId;
  const response = wdp.Network.onceResponseReceived(event => {
    if (!event.params.response.url.endsWith('audio-worklet-processor.js')) {
      return false;
    }
    scriptId = event.params.requestId;
    return true;
  });
  const finished = wdp.Network.onceLoadingFinished(
      event => event.params.requestId === scriptId);
  await wdp.Runtime.runIfWaitingForDebugger();

  const r = (await response).params.response;
  await finished;
  await addModule;

  testRunner.log(`status: ${r.status}`);
  testRunner.log(`securityState: ${r.securityState}`);
  testRunner.log(`has securityDetails: ${!!r.securityDetails}`);
  testRunner.log(`remoteIPAddress: ${r.remoteIPAddress}`);
  testRunner.log(`remotePort: ${r.remotePort}`);
  testRunner.log(`protocol: ${r.protocol}`);

  testRunner.completeTest();
})
