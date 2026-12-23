(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests BuiltInAI.enable and BuiltInAI.disable on page and worker targets.');

  async function enableAndDisable(name, protocol) {
    const enableResult = await protocol.BuiltInAI.enable();
    testRunner.log(`${name} enable ok: ${!enableResult.error}`);
    const disableResult = await protocol.BuiltInAI.disable();
    testRunner.log(`${name} disable ok: ${!disableResult.error}`);
  }

  await enableAndDisable('page', dp);

  await dp.Target.setAutoAttach(
      {autoAttach: true, waitForDebuggerOnStart: false, flatten: true});
  const attached = dp.Target.onceAttachedToTarget();
  await session.evaluate(
      `window.worker = new Worker('${testRunner.url('../resources/blank.js')}')`);
  const workerSession = session.createChild((await attached).params.sessionId);
  await enableAndDisable('worker', workerSession.protocol);

  testRunner.completeTest();
})
