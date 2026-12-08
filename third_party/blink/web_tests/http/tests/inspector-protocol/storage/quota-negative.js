(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startBlank(
      `Tests that a negative quota override is rejected.\n`);

  const origin = 'http://localhost';
  const response =
      await dp.Storage.overrideQuotaForOrigin({origin, quotaSize: -1});
  testRunner.log(response.error ? `Error: ${response.error.message}` :
                                  'FAIL: negative quota was accepted');

  const result = await dp.Storage.getUsageAndQuota({origin});
  testRunner.log(
      `overrideActive: ${result.result && result.result.overrideActive}`);

  testRunner.completeTest();
})
