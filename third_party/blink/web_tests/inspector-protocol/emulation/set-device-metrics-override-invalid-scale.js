(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startBlank(
      'Tests that Emulation.setDeviceMetricsOverride validates deviceScaleFactor.');

  for (const deviceScaleFactor of [-1, 1e-45, 1e-300, 1e-4, 0.005, 101, 1e4,
                                   1e100, 0, 0.01, 2, 100]) {
    const result = await dp.Emulation.setDeviceMetricsOverride({
      width: 200,
      height: 200,
      deviceScaleFactor,
      mobile: false,
    });
    testRunner.log(`deviceScaleFactor=${deviceScaleFactor}: ` +
        (result.error ? `error=${result.error.message}` : 'ok'));
  }

  testRunner.completeTest();
})
