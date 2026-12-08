(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startBlank(
      'Tests that an empty list of display features is rejected.');

  const response =
      await dp.Emulation.setDisplayFeaturesOverride({features: []});
  testRunner.log(response.error ? `Error: ${response.error.message}` :
                                  'FAIL: empty features were accepted');

  testRunner.completeTest();
})
