(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session} = await testRunner.startBlank(
      'Tests SystemInfo.getSupportedScrollbarTypes');

  const {result} =
      await testRunner.browserP().SystemInfo.getSupportedScrollbarTypes();
  testRunner.log(`scrollbarTypes: ${result.scrollbarTypes.join(', ')}`);

  const {error} =
      await session.protocol.SystemInfo.getSupportedScrollbarTypes();
  testRunner.log(`page target: ${error.message}`);

  testRunner.completeTest();
})
