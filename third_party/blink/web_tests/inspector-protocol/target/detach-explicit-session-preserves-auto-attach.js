(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  await testRunner.startBlank(
      'Tests that detaching an explicit session does not remove the auto-attached session or leave a dangling navigation throttle.');

  const bp = testRunner.browserP();

  await bp.Target.setAutoAttach({
    autoAttach: true,
    waitForDebuggerOnStart: true,
    flatten: true,
  });

  // Case 1: Close target after detaching explicit second session while the
  // auto-attached session still holds an active navigation throttle.
  const pageUrl = testRunner.url('../resources/inspector-protocol-page.html');
  const autoAttach1Promise = bp.Target.onceAttachedToTarget(
      e => e.params.targetInfo.type === 'page' && e.params.waitingForDebugger);
  const {result: {targetId: targetId1}} =
      await bp.Target.createTarget({url: pageUrl});
  const autoSession1 = (await autoAttach1Promise).params.sessionId;

  const {result: {sessionId: explicitSession1}} =
      await bp.Target.attachToTarget({
        targetId: targetId1,
        flatten: true,
      });
  await bp.Target.detachFromTarget({sessionId: explicitSession1});

  const autoDetach1Promise = bp.Target.onceDetachedFromTarget(
      e => e.params.sessionId === autoSession1);
  await bp.Target.closeTarget({targetId: targetId1});
  await autoDetach1Promise;
  testRunner.log(
      'Case 1: Auto-attached session detached cleanly on target close.');

  // Case 2: Disabling auto-attach still detaches the auto-attached session
  // after an explicit second session was attached and detached.
  const autoAttach2Promise = bp.Target.onceAttachedToTarget(
      e => e.params.targetInfo.type === 'page' && e.params.waitingForDebugger);
  const {result: {targetId: targetId2}} =
      await bp.Target.createTarget({url: pageUrl});
  const autoSession2 = (await autoAttach2Promise).params.sessionId;

  const {result: {sessionId: explicitSession2}} =
      await bp.Target.attachToTarget({
        targetId: targetId2,
        flatten: true,
      });
  await bp.Target.detachFromTarget({sessionId: explicitSession2});

  const autoDetach2Promise = bp.Target.onceDetachedFromTarget(
      e => e.params.sessionId === autoSession2);
  await bp.Target.setAutoAttach({
    autoAttach: false,
    waitForDebuggerOnStart: false,
    flatten: true,
  });
  await autoDetach2Promise;
  testRunner.log(
      'Case 2: Auto-attached session detached when auto-attach disabled.');

  await bp.Target.closeTarget({targetId: targetId2});
  testRunner.completeTest();
});
