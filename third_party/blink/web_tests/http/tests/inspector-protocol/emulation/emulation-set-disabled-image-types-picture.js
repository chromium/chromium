(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {page, session, dp} =
      await testRunner.startBlank('Tests the Emulation.setDisabledImageTypes method with a <picture> element.');

  await dp.Page.enable();
  await dp.Network.enable();

  let requestEvents = [];
  dp.Network.onRequestWillBeSent(event => requestEvents.push(event));

  async function logImageRequest(expectedType) {
    const src =
        await session.evaluate(() => document.querySelector('img').currentSrc);
    const request =
        requestEvents.map(event => event.params.request)
            .find(request => request.url.endsWith(`test.${expectedType}`));

    testRunner.log(`Expected ${expectedType} image: ${src}`);
    testRunner.log(`Image request Accept header: ${request.headers.Accept}`);
  }

  async function reload() {
    requestEvents = [];
    const loaded = dp.Page.onceLoadEventFired();
    await dp.Page.reload({ignoreCache: true});
    await loaded;
  }

  await dp.Emulation.setDisabledImageTypes({ imageTypes: ['webp'] });

  testRunner.log('With emulation (avif enabled):');
  await page.navigate(testRunner.url('resources/image-fallback-picture.html'));
  await logImageRequest('avif');

  testRunner.log('With emulation (avif disabled):');
  await dp.Emulation.setDisabledImageTypes({ imageTypes: ['avif'] });
  await reload();
  await logImageRequest('png');

  // Invalid input should preserve the previous override.
  testRunner.log('With emulation (invalid input):');
  const {error} = await dp.Emulation.setDisabledImageTypes(
      {imageTypes: ['webp', 'invalid']});
  testRunner.log(`Error: ${error.message}`);
  await reload();
  await logImageRequest('png');

  testRunner.completeTest();
})
