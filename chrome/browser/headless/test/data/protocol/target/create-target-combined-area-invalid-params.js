// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// META: --screen-info={3000x3000}

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startBlank(
      'Tests Target.createTarget rejects combined area overflow.');

  const {result: {windowId}} = await dp.Browser.getWindowForTarget();
  const bp = testRunner.browserP();

  const activeTargets = new Set();
  let initialTargetCount = 0;
  let onTargetsIdle = null;
  const maybeResolveIdle = () => {
    if (onTargetsIdle && activeTargets.size <= initialTargetCount) {
      const resolve = onTargetsIdle;
      onTargetsIdle = null;
      resolve();
    }
  };
  bp.Target.onTargetCreated(event => {
    activeTargets.add(event.params.targetInfo.targetId);
  });
  bp.Target.onTargetDestroyed(event => {
    activeTargets.delete(event.params.targetId);
    maybeResolveIdle();
  });

  await bp.Target.setDiscoverTargets({discover: true});
  initialTargetCount = activeTargets.size;
  const waitForTargetsToClose = () => {
    if (activeTargets.size <= initialTargetCount) {
      return Promise.resolve();
    }
    return new Promise(resolve => {
      onTargetsIdle = resolve;
    });
  };

  await dp.Browser.setWindowBounds(
      {windowId, bounds: {width: 800, height: 3000}});
  const tallWidthRes = await bp.Target.createTarget(
      {url: 'about:blank', newWindow: true, width: 131072});
  testRunner.log(`tall window single width: ${
      tallWidthRes.error ? tallWidthRes.error.code : 'ok'}`);
  await waitForTargetsToClose();

  await dp.Browser.setWindowBounds(
      {windowId, bounds: {width: 3000, height: 800}});
  const wideHeightRes = await bp.Target.createTarget(
      {url: 'about:blank', newWindow: true, height: 131072});
  testRunner.log(`wide window single height: ${
      wideHeightRes.error ? wideHeightRes.error.code : 'ok'}`);
  await waitForTargetsToClose();

  const validRes = await bp.Target.createTarget(
      {url: 'about:blank', newWindow: true, width: 800, height: 600});
  testRunner.log(`valid size: ${validRes.error ? validRes.error.code : 'ok'}`);
  if (validRes.result) {
    await bp.Target.closeTarget({targetId: validRes.result.targetId});
  }
  await waitForTargetsToClose();

  const finalTargets = (await bp.Target.getTargets()).result.targetInfos.length;
  testRunner.log(`target count leaked: ${finalTargets - initialTargetCount}`);

  testRunner.completeTest();
});
