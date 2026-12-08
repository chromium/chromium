(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {page, session, dp} = await testRunner.startBlank(
      `Tests the frameId of Fetch.requestPaused for the main script of a worker.`);

  await dp.Page.enable();
  await dp.Target.setAutoAttach(
      {autoAttach: true, waitForDebuggerOnStart: false, flatten: true});
  await dp.Fetch.enable(
      {patterns: [{urlPattern: '*/fetch/resources/worker.js*'}]});

  // Add a child frame that is in the process of the main frame.
  await session.evaluate(
      `document.body.appendChild(document.createElement('iframe'));`);
  const frameTree = (await dp.Page.getFrameTree()).result.frameTree;
  const mainFrameId = frameTree.frame.id;
  const childFrameId = frameTree.childFrames[0].frame.id;

  const workerUrl = testRunner.url('resources/worker.js');
  let nextWorkerId = 0;

  async function createWorker(description, frame, constructor) {
    const url = `${workerUrl}?${++nextWorkerId}`;
    const isDedicated = constructor === 'Worker';
    const attachedPromise = isDedicated ?
        dp.Target.onceAttachedToTarget(event => event.params.targetInfo.type ===
                                           'worker') :
        null;
    const pausedPromise = dp.Fetch.onceRequestPaused();
    session.evaluate(`window.worker${nextWorkerId} = new ${frame}.${
        constructor}('${url}');`);
    const {requestId, frameId} = (await pausedPromise).params;
    await dp.Fetch.fulfillRequest({
      requestId,
      responseCode: 200,
      responseHeaders:
          [{name: 'Content-Type', value: 'application/javascript'}],
      body: btoa('')
    });
    // Wait for the attach event of each dedicated worker before the next worker
    // starts. If not, the listener of the next worker can get this event.
    const workerTargetId =
        isDedicated ? (await attachedPromise).params.targetInfo.targetId : null;
    let owner = 'unknown';
    if (frameId === mainFrameId) {
      owner = 'main frame';
    } else if (frameId === childFrameId) {
      owner = 'child frame';
    } else if (isDedicated && frameId === workerTargetId) {
      owner = 'worker target';
    }
    testRunner.log(`${description}: ${owner}`);
  }

  // The frameId of a dedicated worker of the main frame is the frame ID. The
  // frameId of a dedicated worker of the child frame is the worker target ID.
  // This difference is existing behavior and not a goal. The expectations
  // record it so that a change of the behavior is visible.
  await createWorker('Dedicated worker of the main frame', 'window', 'Worker');
  await createWorker('Dedicated worker of the child frame', 'frames[0]',
                     'Worker');
  await createWorker('Shared worker of the main frame', 'window',
                     'SharedWorker');
  await createWorker('Shared worker of the child frame', 'frames[0]',
                     'SharedWorker');

  testRunner.completeTest();
})
