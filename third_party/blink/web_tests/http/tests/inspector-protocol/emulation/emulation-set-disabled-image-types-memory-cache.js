// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {page, session, dp} = await testRunner.startBlank(
      `Tests that Emulation.setDisabledImageTypes bypasses MemoryCache on reload.`);

  await dp.Page.enable();
  await dp.Network.enable();

  async function reloadAndInspectAvif(label) {
    let avifRequestId = null;
    let avifServedFromCache = false;
    function onRequestWillBeSent(event) {
      if (event.params.request.url.endsWith('/test.avif')) {
        avifRequestId = event.params.requestId;
      }
    }
    function onRequestServedFromCache(event) {
      if (event.params.requestId === avifRequestId) {
        avifServedFromCache = true;
      }
    }

    dp.Network.onRequestWillBeSent(onRequestWillBeSent);
    dp.Network.onRequestServedFromCache(onRequestServedFromCache);
    try {
      const loadPromise = dp.Page.onceLoadEventFired();
      await dp.Page.reload();
      await loadPromise;
    } finally {
      dp.Network.offRequestWillBeSent(onRequestWillBeSent);
      dp.Network.offRequestServedFromCache(onRequestServedFromCache);
    }

    const currentSrc =
        await session.evaluate(() => document.querySelector('img').currentSrc);
    testRunner.log(`${label}: currentSrc=${currentSrc}, ` +
        `avifRequested=${avifRequestId !== null}, ` +
        `avifServedFromCache=${avifServedFromCache}`);
  }

  await page.navigate(testRunner.url('resources/image-fallback-img.html'));
  testRunner.log(
      'Initial (avif enabled): ' +
      await session.evaluate(() => document.querySelector('img').currentSrc));

  await reloadAndInspectAvif('Baseline reload (avif enabled)');

  await dp.Emulation.setDisabledImageTypes({imageTypes: ['avif']});
  await reloadAndInspectAvif('Reload (avif disabled)');

  testRunner.completeTest();
});
