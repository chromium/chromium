(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startHTML(
      `<div id="d" style="width:20px;height:20px;background:red"></div>`,
      'Tests that Animation.setPlaybackRate rejects playback rates that ' +
          'would overflow the document timeline.');

  await dp.Animation.enable();
  await session.evaluateAsync(`
    (() => {
      document.getElementById('d').animate(
          [{opacity: 0}, {opacity: 1}], {duration: 1000, iterations: Infinity});
      return new Promise(r => requestAnimationFrame(() =>
          setTimeout(() => requestAnimationFrame(() => r()), 50)));
    })()
  `);

  function waitForFrames() {
    return session.evaluateAsync(
        `new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)))`);
  }

  async function setPlaybackRate(playbackRate) {
    const response = await dp.Animation.setPlaybackRate({playbackRate});
    testRunner.log(`setPlaybackRate(${playbackRate}): ` +
        (response.error ? `error: ${response.error.message}` : 'success'));
  }

  await setPlaybackRate(1e-308);
  await waitForFrames();
  await setPlaybackRate(1e308);
  await new Promise(r => setTimeout(r, 50));
  await setPlaybackRate(1);
  await waitForFrames();

  await setPlaybackRate(-1e-308);
  await setPlaybackRate(1e-7);
  await setPlaybackRate(-1e7);
  testRunner.log('playbackRate: ' +
                 (await dp.Animation.getPlaybackRate()).result.playbackRate);

  await setPlaybackRate(1e-6);
  await waitForFrames();
  await setPlaybackRate(1e6);
  await waitForFrames();
  await setPlaybackRate(0);
  await waitForFrames();
  await setPlaybackRate(0.5);
  await waitForFrames();
  testRunner.log('playbackRate: ' +
                 (await dp.Animation.getPlaybackRate()).result.playbackRate);

  await setPlaybackRate(1);
  testRunner.completeTest();
});
