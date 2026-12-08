(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startURL(
      'http://127.0.0.1:8000/inspector-protocol/resources/empty.html',
      'Tests that a negative virtual time budget is rejected.');

  const response = await dp.Emulation.setVirtualTimePolicy(
      {policy: 'advance', budget: -0.1});
  testRunner.log(response.error ? `Error: ${response.error.message}` :
                                  'FAIL: negative budget was accepted');

  // A cross-process navigation restores the emulation state in the new
  // renderer.
  await session.navigate(
      'http://devtools.oopif.test:8000/inspector-protocol/resources/empty.html');
  await session.navigate(
      'http://127.0.0.1:8000/inspector-protocol/resources/empty.html');
  testRunner.log(`Renderer alive: ${await session.evaluate('1 + 1')}`);

  testRunner.completeTest();
})
