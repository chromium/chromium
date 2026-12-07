(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests Page.startScreenRecording clamps downscaled odd dimensions to at least 2x2.');
  const streamHelper =
      await testRunner.loadScript('./resources/stream-helper.js');

  for (const [label, metrics, rec] of [
           [
             'wide viewport downscaled to maxWidth=2',
             {width: 1920, height: 1080, deviceScaleFactor: 1, mobile: false},
             {audio: false, maxWidth: 2, maxHeight: 600, frameRate: 30},
           ],
           [
             'tall viewport downscaled to maxHeight=2',
             {width: 1080, height: 1920, deviceScaleFactor: 1, mobile: false},
             {audio: false, maxWidth: 600, maxHeight: 2, frameRate: 30},
           ],
  ]) {
    testRunner.log(label);
    const metricsResult = await dp.Emulation.setDeviceMetricsOverride(metrics);
    if (metricsResult.error) {
      testRunner.log(metricsResult.error);
    }
    const startResult = await dp.Page.startScreenRecording(rec);
    testRunner.log(startResult, undefined, undefined, ['stream']);
    await session.evaluateAsync(`
      document.body.style.backgroundColor = '#654321';
      new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
    `);
    const stopResult = await dp.Page.stopScreenRecording();
    const stream = stopResult.result && stopResult.result.stream;
    testRunner.log(stream ? 'stream handle successfully created' :
                            'stream handle missing');
    if (stream) {
      const decoded = await streamHelper.readStream(dp, stream);
      streamHelper.assertMp4Stream(testRunner, decoded);
    }
  }

  testRunner.completeTest();
})
