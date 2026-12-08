(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests that a negative small viewport height difference is rejected.');

  const response = await dp.Emulation.setSmallViewportHeightDifferenceOverride(
      {difference: -1});
  testRunner.log(response.error ? `Error: ${response.error.message}` :
                                  'FAIL: negative difference was accepted');

  // Produce a frame to make sure that the renderer is still alive.
  await session.evaluate(`document.body.textContent = 'x';`);
  await dp.Page.captureScreenshot();
  testRunner.log(`Renderer alive: ${await session.evaluate('1 + 1')}`);

  testRunner.completeTest();
})
