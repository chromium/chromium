// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests disabling cache from inspector and seeing that preloads are ' +
      'not evicted from memory cache.');

  await dp.Page.enable();
  await dp.Network.enable();
  await dp.Runtime.enable();

  await session.navigate('resources/disable-cache-preloads.php');
  const disableCacheResult =
      await dp.Network.setCacheDisabled({cacheDisabled: true});
  if (disableCacheResult.error) {
    testRunner.fail(`Network.setCacheDisabled failed: ${
        JSON.stringify(disableCacheResult.error)}`);
    return;
  }

  let reloadDummyRequests = 0;
  let scriptDummyRequests = 0;
  let phase = 'idle';
  const dummyUrl = 'http://127.0.0.1:8000/resources/dummy.js';

  dp.Network.onRequestWillBeSent(event => {
    if (event.params.request.url !== dummyUrl) {
      return;
    }
    if (phase === 'reload') {
      ++reloadDummyRequests;
    } else if (phase === 'script') {
      ++scriptDummyRequests;
    }
  });

  async function verifyReloadAndScriptPreload() {
    reloadDummyRequests = 0;
    scriptDummyRequests = 0;
    phase = 'reload';

    const reloadLoadPromise = dp.Page.onceLoadEventFired();
    const reloadResult = await dp.Page.reload();
    if (reloadResult.error) {
      testRunner.fail(
          `Page.reload failed: ${JSON.stringify(reloadResult.error)}`);
      return false;
    }
    await reloadLoadPromise;
    testRunner.log('Page reloaded.');

    if (reloadDummyRequests !== 1) {
      testRunner.fail(`Expected 1 preload request for dummy.js on reload, got ${
          reloadDummyRequests}`);
      return false;
    }

    phase = 'script';
    const consolePromise = dp.Runtime.onceConsoleAPICalled();
    const evalResult =
        await dp.Runtime.evaluate({expression: 'scheduleScriptLoad()'});
    if (evalResult.error || evalResult.result.exceptionDetails) {
      testRunner.fail(`scheduleScriptLoad() evaluation failed: ${
          JSON.stringify(evalResult)}`);
      return false;
    }

    const consoleEvent = await consolePromise;
    const consoleText =
        consoleEvent.params.args.map(arg => arg.value ?? arg.description)
            .join(' ');
    testRunner.log(consoleText);

    if (scriptDummyRequests !== 0) {
      testRunner.fail(
          `Expected 0 additional requests for dummy.js after script load, got ${
              scriptDummyRequests}`);
      return false;
    }

    phase = 'idle';
    return true;
  }

  for (let i = 0; i < 2; ++i) {
    if (!(await verifyReloadAndScriptPreload())) {
      return;
    }
  }

  testRunner.completeTest();
});
