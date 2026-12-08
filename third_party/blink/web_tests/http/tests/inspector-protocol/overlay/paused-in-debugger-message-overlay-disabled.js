(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {page, session, dp} = await testRunner.startURL(
      'http://127.0.0.1:8000/inspector-protocol/resources/empty.html',
      `Tests that setting a paused message while the overlay is disabled does not keep the V8 inspector session alive after the page closes.`);
  const bp = testRunner.browserP();

  // Open a same-origin popup that keeps the renderer process alive after
  // the inspected page is closed.
  await bp.Target.setDiscoverTargets({discover: true});
  const popupCreated = bp.Target.onceTargetCreated(
      e => e.params.targetInfo.type === 'page' &&
          e.params.targetInfo.targetId !== page.targetId());
  await session.evaluate(
      `void window.open('http://127.0.0.1:8000/inspector-protocol/resources/empty.html');`);
  const popupTargetId = (await popupCreated).params.targetInfo.targetId;
  const {result: {sessionId: popupSessionId}} =
      await bp.Target.attachToTarget({targetId: popupTargetId, flatten: true});
  const popupSession = testRunner.createSessionFor(popupSessionId);

  await dp.Runtime.enable();
  // The Overlay domain is not enabled, so no paused overlay can be shown.
  await dp.Overlay.setPausedInDebuggerMessage({message: 'Paused'});

  await session.disconnect();
  await bp.Target.closeTarget({targetId: page.targetId()});

  // Run a few garbage collections in the surviving renderer so that any
  // object of the closed page is swept.
  for (let i = 0; i < 3; i++) {
    await popupSession.evaluateAsync(`new Promise(resolve => setTimeout(() => {
      for (let j = 0; j < 2000; j++) {
        document.createElement('div');
      }
      resolve();
    }, 50))`);
    await popupSession.protocol.HeapProfiler.collectGarbage();
  }

  testRunner.log('Popup is alive: ' + await popupSession.evaluate('1 + 1'));
  testRunner.completeTest();
})
