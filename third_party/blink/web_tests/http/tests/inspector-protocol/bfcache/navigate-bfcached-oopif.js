(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startURL(
      'http://localhost:8000/inspector-protocol/bfcache/resources/page-with-oopif.html',
      'Tests that Page.navigate fails on a BFCached OOPIF target.');
  await dp.Page.enable();

  const attachedPromise = dp.Target.onceAttachedToTarget();
  await dp.Target.setAutoAttach(
      {autoAttach: true, waitForDebuggerOnStart: false, flatten: true});
  const oopifTargetId = (await attachedPromise).params.targetInfo.targetId;

  // Keep a browser-level session attached to the OOPIF target across BFCache
  // entry, since the page session detaches its auto-attached child session.
  const bp = testRunner.browserP();
  const oopifSessionId = (await bp.Target.attachToTarget({
                           targetId: oopifTargetId,
                           flatten: true,
                         })).result.sessionId;
  const oopifDp =
      testRunner.browserSession().createChild(oopifSessionId).protocol;

  const detachedPromise = dp.Target.onceDetachedFromTarget();
  await session.navigate(
      'http://devtools.oopif.test:8000/inspector-protocol/resources/test-page.html');
  await detachedPromise;

  const result = await oopifDp.Page.navigate({
    url:
        'http://devtools.oopif.test:8000/inspector-protocol/resources/empty.html',
  });
  testRunner.log(result.error);

  const frameNavigatedPromise = dp.Page.onceFrameNavigated();
  await dp.Runtime.evaluate({expression: 'window.history.back()'});
  const nav = await frameNavigatedPromise;
  testRunner.log('Restored navigation type: ' + nav.params.type);

  testRunner.completeTest();
});
