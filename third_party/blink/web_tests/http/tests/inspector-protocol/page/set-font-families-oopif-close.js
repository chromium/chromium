(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {page, session, dp} = await testRunner.startURL(
      'http://127.0.0.1:8000/inspector-protocol/resources/empty.html',
      `Tests that closing a page resets font overrides of an OOPIF session without crashing.`);
  const bp = testRunner.browserP();

  const attachedPromise = dp.Target.onceAttachedToTarget(
      e => e.params.targetInfo.type === 'iframe');
  await dp.Target.setAutoAttach(
      {autoAttach: true, waitForDebuggerOnStart: false, flatten: true});
  await session.evaluateAsync(`new Promise(resolve => {
    const frame = document.createElement('iframe');
    frame.onload = resolve;
    frame.src = 'http://devtools.oopif.test:8000/inspector-protocol/resources/empty.html';
    document.body.appendChild(frame);
  })`);
  const {sessionId: childSessionId, targetInfo: {targetId: childTargetId}} =
      (await attachedPromise).params;
  const childSession = session.createChild(childSessionId);
  const childDp = childSession.protocol;

  testRunner.log(
      await childDp.Page.setFontFamilies({fontFamilies: {cursive: 'Ahem'}}),
      'setFontFamilies: ');
  testRunner.log(await childDp.Page.setFontSizes({fontSizes: {standard: 20}}),
                 'setFontSizes: ');

  // Open a same-site popup from the OOPIF, which shares the OOPIF's renderer
  // process and keeps it alive, so that a renderer crash during the close is
  // observable.
  await bp.Target.setDiscoverTargets({discover: true});
  const keepAliveCreated =
      bp.Target.onceTargetCreated(e => e.params.targetInfo.type === 'page' &&
                                      !!e.params.targetInfo.openerId);
  await childSession.evaluate(
      `void window.open('http://devtools.oopif.test:8000/inspector-protocol/resources/empty.html');`);
  const keepAliveTargetId = (await keepAliveCreated).params.targetInfo.targetId;
  const {result: {sessionId: keepAliveSessionId}} =
      await bp.Target.attachToTarget(
          {targetId: keepAliveTargetId, flatten: true});
  const keepAliveSession = testRunner.createSessionFor(keepAliveSessionId);
  await keepAliveSession.protocol.Runtime.enable();

  const destroyedPromise =
      bp.Target.onceTargetDestroyed(e => e.params.targetId === childTargetId);
  await bp.Target.closeTarget({targetId: page.targetId()});
  await destroyedPromise;
  testRunner.log('OOPIF target destroyed');

  testRunner.log('OOPIF process is alive: ' +
                 await keepAliveSession.evaluate('1 + 1'));
  testRunner.completeTest();
})
