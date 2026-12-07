(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests Page.startScreenRecording with large device metrics.');
  const streamHelper =
      await testRunner.loadScript('./resources/stream-helper.js');

  const metricsResult = await dp.Emulation.setDeviceMetricsOverride(
      {width: 50000, height: 50000, deviceScaleFactor: 1, mobile: false});
  if (metricsResult.error) {
    testRunner.log(metricsResult.error);
  }

  const startResult = await dp.Page.startScreenRecording({
    audio: false,
    maxWidth: 64,
    maxHeight: 64,
    frameRate: 30,
    captureArea: 'target',
  });
  testRunner.log(startResult, undefined, undefined, ['stream']);

  await session.evaluateAsync(`(() => {
    const d = document.createElement('div');
    d.style.cssText = 'width:100px;height:100px;background:red';
    document.body.appendChild(d);
    return new Promise(resolve => {
      let frames = 0;
      requestAnimationFrame(function step() {
        d.style.opacity = String((frames % 2) * 0.5 + 0.5);
        if (++frames >= 3) {
          resolve();
          return;
        }
        requestAnimationFrame(step);
      });
    });
  })()`);

  const stopResult = await dp.Page.stopScreenRecording();
  const stream = stopResult.result && stopResult.result.stream;
  testRunner.log(stream ? 'stream handle successfully created' :
                          'stream handle missing');
  if (stream) {
    const decoded = await streamHelper.readStream(dp, stream);
    streamHelper.assertMp4Stream(testRunner, decoded);
  }

  testRunner.completeTest();
})
