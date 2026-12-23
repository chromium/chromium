// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests content is available for a cross-process iframe.\n');

  const iframeUrl =
      'http://devtools.oopif.test:8000/devtools/resources/cross-origin-iframe.html';

  await dp.Network.enable();
  await dp.Target.setAutoAttach(
      {autoAttach: true, waitForDebuggerOnStart: true, flatten: true});

  let parentRequestId = null;
  let parentResponseStatus = null;
  let parentLoadingFinished = false;

  const parentRequestSeen = new Promise(resolve => {
    dp.Network.onRequestWillBeSent(({params}) => {
      if (params.request.url === iframeUrl) {
        parentRequestId = params.requestId;
        resolve(params);
      }
    });
  });

  dp.Network.onResponseReceived(({params}) => {
    if (params.requestId === parentRequestId) {
      parentResponseStatus = params.response.status;
    }
  });

  dp.Network.onLoadingFinished(({params}) => {
    if (params.requestId === parentRequestId) {
      parentLoadingFinished = true;
    }
  });

  const oopifCompleted = new Promise(resolve => {
    dp.Target.onAttachedToTarget(async ({params}) => {
      if (params.targetInfo.type !== 'iframe') {
        return;
      }
      const childSession = session.createChild(params.sessionId);
      const childDp = childSession.protocol;
      const finishedPromise = new Promise(resolveFinished => {
        childDp.Network.onLoadingFinished(({params: finishedParams}) => {
          resolveFinished(finishedParams.requestId);
        });
      });
      await childDp.Network.enable();
      await childDp.Runtime.runIfWaitingForDebugger();
      const finishedRequestId = await finishedPromise;
      resolve({childDp, finishedRequestId});
    });
  });

  await session.evaluateAsync(url => new Promise(resolve => {
                                const iframe = document.createElement('iframe');
                                iframe.src = url;
                                iframe.onload = () => resolve();
                                document.body.appendChild(iframe);
                              }),
                              iframeUrl);

  const requestParams = await parentRequestSeen;
  const {childDp, finishedRequestId} = await oopifCompleted;

  if (parentResponseStatus !== 200) {
    testRunner.fail(
        `Unexpected parent response status: ${parentResponseStatus}`);
    return;
  }
  if (parentLoadingFinished) {
    testRunner.fail(
        'Expected OOPIF loadingFinished on child session, not parent');
    return;
  }
  if (finishedRequestId !== requestParams.requestId) {
    testRunner.fail(`Request ID mismatch: parent=${
        requestParams.requestId}, child=${finishedRequestId}`);
    return;
  }

  const {result, error} =
      await childDp.Network.getResponseBody({requestId: finishedRequestId});
  if (error) {
    testRunner.fail(`Network.getResponseBody failed: ${JSON.stringify(error)}`);
    return;
  }

  testRunner.log(`parent response status: ${parentResponseStatus}`);
  testRunner.log(`adopted request matches parent requestId: ${
      finishedRequestId === parentRequestId}`);
  testRunner.log(`content: ${result.body}`);
  testRunner.log(`base64Encoded: ${result.base64Encoded}`);
  testRunner.completeTest();
})
