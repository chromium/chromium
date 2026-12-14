// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  testRunner.log(
      'Tests that Autofill.trigger fails cleanly on an orphaned page session ' +
      'after prerender activation.');

  const browserSession = await testRunner.attachFullBrowserSession();
  const bp = browserSession.protocol;

  const {result: {targetId: tabId}} =
      await bp.Target.createTarget({url: 'about:blank', forTab: true});
  const {result: {sessionId: tabSessionId}} =
      await bp.Target.attachToTarget({targetId: tabId, flatten: true});
  const tp = testRunner.createSessionFor(tabSessionId).protocol;

  const attachedPromise = tp.Target.onceAttachedToTarget(
      event => event.params.targetInfo.type === 'page');
  await tp.Target.setAutoAttach(
      {autoAttach: true, waitForDebuggerOnStart: false, flatten: true});
  const {
    params: {sessionId: pageSessionId, targetInfo: {targetId: oldTargetId}}
  } = await attachedPromise;
  const pageSession = testRunner.createSessionFor(pageSessionId);
  const dp = pageSession.protocol;

  await dp.Page.enable();
  await dp.Preload.enable();

  const readyPromise = dp.Preload.oncePrerenderStatusUpdated(
      event => event.params.status === 'Ready');
  await pageSession.navigate('/resources/prerender.html');
  await readyPromise;

  // Attach a direct session to the old page target after prerender is ready.
  const {result: {sessionId: directSessionId}} =
      await bp.Target.attachToTarget({targetId: oldTargetId, flatten: true});
  const directDp = testRunner.createSessionFor(directSessionId).protocol;

  // Activate the prerender, which disconnects the old target's WebContents.
  const detachedPromise = tp.Target.onceDetachedFromTarget(
      event => event.params.sessionId === pageSessionId);
  dp.Runtime.evaluate({
    expression: `document.getElementById('link').click()`,
    userGesture: true,
  });
  await detachedPromise;

  const triggerResult = await directDp.Autofill.trigger({fieldId: 1});
  testRunner.log(triggerResult, 'Autofill.trigger result: ');

  await bp.Target.detachFromTarget({sessionId: directSessionId});
  await bp.Target.closeTarget({targetId: tabId});
  testRunner.completeTest();
})
