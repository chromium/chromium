(async function(testRunner) {
  const {dp} = await testRunner.startBlank(
      'Tests Page.startScreenRecording with the webm format.');
  const streamHelper =
      await testRunner.loadScript('./resources/stream-helper.js');
  testRunner.log(await dp.Page.startScreenRecording({format: 'webm'}),
                 undefined, undefined, ['stream']);
  const result = await dp.Page.stopScreenRecording();
  const stream = result.result.stream;
  testRunner.log(stream ? 'stream handle successfully created' :
                          'stream handle missing');
  if (stream) {
    const decoded = await streamHelper.readStream(dp, stream);
    streamHelper.assertWebmStream(testRunner, decoded);
  }
  testRunner.completeTest();
})
