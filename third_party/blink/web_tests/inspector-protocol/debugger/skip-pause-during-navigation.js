// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests that we skip all pauses during navigation');

  await dp.Page.enable();
  await dp.Runtime.enable();
  await dp.Debugger.enable();

  const fail = message => {
    testRunner.fail(message);
    throw new Error(message);
  };

  const failOnUnexpectedPause = event => {
    const topFrame = event.params.callFrames[0];
    testRunner.fail(`Unexpected pause in ${
        topFrame?.functionName || '<anonymous>'} at ${topFrame?.url}`);
  };

  const scriptsById = new Map();
  const onScriptParsed = event => {
    scriptsById.set(event.params.scriptId, event.params);
  };
  dp.Debugger.onScriptParsed(onScriptParsed);

  // Record default execution contexts independently of Page navigation events
  // so iframe context lookup never assumes cross-domain event ordering.
  const defaultContextsByFrameId = new Map();
  const contextWaiters = new Map();
  const onExecutionContextCreated = event => {
    const context = event.params.context;
    if (!context.auxData?.isDefault || !context.auxData.frameId) {
      return;
    }
    const frameId = context.auxData.frameId;
    defaultContextsByFrameId.set(frameId, context.id);
    const resolve = contextWaiters.get(frameId);
    if (resolve) {
      contextWaiters.delete(frameId);
      resolve(context.id);
    }
  };
  const onExecutionContextDestroyed = event => {
    for (const [frameId, contextId] of defaultContextsByFrameId) {
      if (contextId === event.params.executionContextId) {
        defaultContextsByFrameId.delete(frameId);
      }
    }
  };
  dp.Runtime.onExecutionContextCreated(onExecutionContextCreated);
  dp.Runtime.onExecutionContextDestroyed(onExecutionContextDestroyed);

  function waitForDefaultContextId(frameId) {
    if (defaultContextsByFrameId.has(frameId)) {
      return Promise.resolve(defaultContextsByFrameId.get(frameId));
    }
    return new Promise(resolve => contextWaiters.set(frameId, resolve));
  }

  try {
    dp.Debugger.onPaused(failOnUnexpectedPause);

    const initialLoadEventPromise = dp.Page.onceLoadEventFired();
    const initialReadyPromise = dp.Runtime.onceConsoleAPICalled(
        event => event.params.args[0]?.value === 'ready');
    await Promise.all([
      initialLoadEventPromise,
      initialReadyPromise,
      session.navigate(testRunner.url('resources/page-with-pagehide.html')),
    ]);

    testRunner.log('Navigate page..');
    testRunner.log('Wait for ready message..');
    const mainFrameReloadPromise = dp.Page.onceLoadEventFired();
    const reloadedReadyPromise = dp.Runtime.onceConsoleAPICalled(
        event => event.params.args[0]?.value === 'ready');
    await Promise.all([
      session.evaluate('window.location.href = window.location.href'),
      mainFrameReloadPromise,
      reloadedReadyPromise,
    ]);
    testRunner.log('done!');

    const iframeUrl = testRunner.url('resources/iframe-with-pagehide.html');
    const iframeNavigatedPromise = dp.Page.onceFrameNavigated(
        event => event.params.frame.name === 'myIFrame' &&
            event.params.frame.url === iframeUrl);
    await session.evaluateAsync(
        url => new Promise(resolve => {
          const iframe = document.createElement('iframe');
          iframe.name = 'myIFrame';
          iframe.src = url;
          iframe.addEventListener('load', () => resolve(), {once: true});
          document.body.appendChild(iframe);
        }),
        iframeUrl);

    const iframeFrameId = (await iframeNavigatedPromise).params.frame.id;
    const iframeContextId = await waitForDefaultContextId(iframeFrameId);

    dp.Debugger.offPaused(failOnUnexpectedPause);
    const pausedPromise = dp.Debugger.oncePaused();
    const iframeReloadNavigatedPromise = dp.Page.onceFrameNavigated(
        event => event.params.frame.id === iframeFrameId);
    const evalResult = await dp.Runtime.evaluate({
      contextId: iframeContextId,
      expression: 'window.location.href = window.location.href',
    });
    if (evalResult.error) {
      fail(`Failed to navigate iframe: ${JSON.stringify(evalResult.error)}`);
    }

    const pauseOutcome = await Promise.race([
      pausedPromise.then(paused => ({type: 'paused', paused})),
      iframeReloadNavigatedPromise.then(() =>
                                            ({type: 'navigatedWithoutPause'})),
    ]);
    if (pauseOutcome.type !== 'paused') {
      fail('Expected iframe navigation to pause in onpagehide');
    }
    const topFrame = pauseOutcome.paused.params.callFrames[0];
    const pausedScript =
        topFrame ? scriptsById.get(topFrame.location.scriptId) : null;
    if (topFrame?.functionName !== 'onpagehide' ||
        pausedScript?.url !== iframeUrl ||
        pausedScript?.executionContextId !== iframeContextId) {
      fail(`Expected pause in onpagehide at ${iframeUrl} (context ${
          iframeContextId}), got ${topFrame?.functionName} at ${
          pausedScript?.url} (context ${pausedScript?.executionContextId})`);
    }
    testRunner.log('Script execution paused.');

    dp.Debugger.onPaused(failOnUnexpectedPause);
    const resumedPromise = dp.Debugger.onceResumed();
    await dp.Debugger.resume();
    await resumedPromise;
    testRunner.log('Script execution resumed.');

    await iframeReloadNavigatedPromise;
  } finally {
    dp.Debugger.offPaused(failOnUnexpectedPause);
    dp.Debugger.offScriptParsed(onScriptParsed);
    dp.Runtime.offExecutionContextCreated(onExecutionContextCreated);
    dp.Runtime.offExecutionContextDestroyed(onExecutionContextDestroyed);
  }
  testRunner.completeTest();
});
