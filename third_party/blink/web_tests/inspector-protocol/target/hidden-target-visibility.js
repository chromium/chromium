// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  await testRunner.startBlank(
      'Tests that hidden targets report visible document state to avoid ' +
      'background timer throttling.');

  // Browser protocol is needed to create and manage a hidden target.
  const bp = testRunner.browserP();

  // Create a hidden target with the default siteless about:blank URL.
  const {result: {targetId}} = await bp.Target.createTarget({
    url: 'about:blank',
    hidden: true,
  });

  // Attach to the hidden target to evaluate document visibility in Blink.
  const {result: {sessionId}} = await bp.Target.attachToTarget({
    targetId,
    flatten: true,
  });
  // Wrap the session ID so we can evaluate JS and navigate inside the target.
  const hiddenSession = testRunner.createSessionFor(sessionId);

  // Confirm Blink sees the initial about:blank hidden target as visible.
  testRunner.log('Initial visibilityState: ' +
                 await hiddenSession.evaluate(() => document.visibilityState));
  testRunner.log('Initial hidden: ' +
                 await hiddenSession.evaluate(() => document.hidden));

  // Navigate to a data: URL to verify visibility persists across navigations.
  await hiddenSession.navigate('data:text/html,hidden');

  // Confirm Blink still sees the hidden target as visible after navigation.
  testRunner.log('After navigation visibilityState: ' +
                 await hiddenSession.evaluate(() => document.visibilityState));
  testRunner.log('After navigation hidden: ' +
                 await hiddenSession.evaluate(() => document.hidden));

  // Dispose the hidden target before finishing the test.
  await bp.Target.closeTarget({targetId});
  testRunner.completeTest();
});
