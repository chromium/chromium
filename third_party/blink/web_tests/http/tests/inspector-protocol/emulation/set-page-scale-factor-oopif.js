(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startURL(
      'http://127.0.0.1:8000/inspector-protocol/resources/test-page.html',
      'Tests that Emulation.setPageScaleFactor fails on out-of-process iframes.');

  await dp.Target.setAutoAttach(
      {autoAttach: true, waitForDebuggerOnStart: false, flatten: true});

  const createIframe = url => new Promise(resolve => {
    const iframe = document.createElement('iframe');
    iframe.src = url;
    iframe.onload = resolve;
    document.body.appendChild(iframe);
  });

  // Cross-origin OOPIF B inside A.
  const childAttachedPromise = dp.Target.onceAttachedToTarget();
  await session.evaluateAsync(`(${
      createIframe
          .toString()})('http://devtools.oopif.test:8000/inspector-protocol/resources/empty.html')`);
  const childSession =
      session.createChild((await childAttachedPromise).params.sessionId);
  const childDp = childSession.protocol;

  const childResult =
      await childDp.Emulation.setPageScaleFactor({pageScaleFactor: 2});
  testRunner.log(childResult.error, 'Cross-origin OOPIF error:');

  // Nested same-origin frame A' inside B: A(B(A)).
  await childDp.Target.setAutoAttach(
      {autoAttach: true, waitForDebuggerOnStart: false, flatten: true});
  const grandchildAttachedPromise = childDp.Target.onceAttachedToTarget();
  await childSession.evaluateAsync(`(${
      createIframe
          .toString()})('http://127.0.0.1:8000/inspector-protocol/resources/empty.html')`);
  const grandchildSession = childSession.createChild(
      (await grandchildAttachedPromise).params.sessionId);
  const grandchildResult =
      await grandchildSession.protocol.Emulation.setPageScaleFactor(
          {pageScaleFactor: 2});
  testRunner.log(grandchildResult.error, 'Nested same-origin OOPIF error:');

  testRunner.completeTest();
});
