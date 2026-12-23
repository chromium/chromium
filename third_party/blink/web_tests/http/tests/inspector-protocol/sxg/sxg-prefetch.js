// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session} = await testRunner.startBlank(
      'Tests the signed exchange information are available when the prefetch succeeded.\n');
  const SXGHelper = await testRunner.loadScript('resources/sxg-helper.js');
  const helper = new SXGHelper(testRunner, session);
  await helper.enable();
  const innerResponseFinished =
      helper.waitForRequestFinished(/loading\/sxg\/resources\/inner-url\.html/);
  await helper.addPrefetch('/loading/sxg/resources/sxg-location.sxg');
  await innerResponseFinished;
  helper.dumpLogEntries();
  helper.dumpRequestsWithSignedExchangeInfo();
  testRunner.completeTest();
})
