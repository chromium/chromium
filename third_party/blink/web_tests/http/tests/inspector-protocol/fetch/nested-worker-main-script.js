(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {page, session, dp} = await testRunner.startBlank(
      `Tests Fetch.requestPaused and the parent worker session for the main script of a nested dedicated worker.`);

  const parentWorkerUrl =
      testRunner.url('../network/resources/parent-worker.js');
  const nestedWorkerUrl = testRunner.url('resources/worker.js');

  // A session of a dedicated worker has no Fetch domain. Use the browser
  // session to pause the main script of the nested worker.
  const bp = testRunner.browserP();
  await bp.Fetch.enable(
      {patterns: [{urlPattern: '*/fetch/resources/worker.js*'}]});

  await dp.Target.setAutoAttach(
      {autoAttach: true, waitForDebuggerOnStart: false, flatten: true});
  const parentAttachedPromise = dp.Target.onceAttachedToTarget(
      event => event.params.targetInfo.type === 'worker');
  session.evaluate(`window.parentWorker = new Worker('${parentWorkerUrl}');`);
  const parentAttached = (await parentAttachedPromise).params;
  const parentTargetId = parentAttached.targetInfo.targetId;
  const wdp = session.createChild(parentAttached.sessionId).protocol;

  await wdp.Network.enable();
  await wdp.Network.setExtraHTTPHeaders(
      {headers: {'X-Parent-Worker': 'parent-worker-value'}});
  await wdp.Target.setAutoAttach(
      {autoAttach: true, waitForDebuggerOnStart: false, flatten: true});

  const nestedAttachedPromise = wdp.Target.onceAttachedToTarget();
  const requestWillBeSentPromise = wdp.Network.onceRequestWillBeSent(
      event => event.params.request.url === nestedWorkerUrl);
  const pausedPromise = bp.Fetch.onceRequestPaused();
  session.evaluate(`window.parentWorker.postMessage('${nestedWorkerUrl}');`);

  await requestWillBeSentPromise;
  testRunner.log('Parent worker session got Network.requestWillBeSent');

  const {requestId, frameId, request} = (await pausedPromise).params;
  testRunner.log(`Header of the parent worker session: ${
      request.headers['X-Parent-Worker']}`);
  await bp.Fetch.fulfillRequest({
    requestId,
    responseCode: 200,
    responseHeaders: [{name: 'Content-Type', value: 'application/javascript'}],
    body: btoa('')
  });

  const nestedTargetInfo = (await nestedAttachedPromise).params.targetInfo;
  testRunner.log(`Nested worker target type: ${nestedTargetInfo.type}`);
  testRunner.log(`Parent of the nested worker is the parent worker: ${
      nestedTargetInfo.parentId === parentTargetId}`);
  testRunner.log(`frameId of Fetch.requestPaused is the nested worker: ${
      frameId === nestedTargetInfo.targetId}`);

  testRunner.completeTest();
})
