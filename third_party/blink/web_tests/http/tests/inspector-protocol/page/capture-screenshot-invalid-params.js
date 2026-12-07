(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests that Page.captureScreenshot rejects invalid clip and oversized dimensions.');

  const clipCases = [
    ['zero width', {x: 0, y: 0, width: 0, height: 10, scale: 1}],
    ['zero height', {x: 0, y: 0, width: 10, height: 0, scale: 1}],
    ['negative width', {x: 0, y: 0, width: -1, height: 10, scale: 1}],
    ['non-positive scale', {x: 0, y: 0, width: 10, height: 10, scale: 0}],
    ['oversized scaled clip', {x: 0, y: 0, width: 1, height: 5, scale: 1e20}],
    ['float-overflow x', {x: 1e100, y: 0, width: 10, height: 10, scale: 1}],
    ['float-overflow y', {x: 0, y: 1e100, width: 10, height: 10, scale: 1}],
    [
      'float-overflow scale',
      {x: 0, y: 0, width: 1e-100, height: 1e-100, scale: 1e100},
    ],
  ];
  for (const [label, clip] of clipCases) {
    testRunner.log(`Clip case: ${label}`);
    const response = await dp.Page.captureScreenshot({clip});
    testRunner.log(response.error || 'FAIL: expected error');
  }

  testRunner.log('Tiny emulation scale overflow:');
  await dp.Emulation.setDeviceMetricsOverride({
    width: 0,
    height: 0,
    deviceScaleFactor: 1,
    mobile: false,
    scale: 1e-30,
  });
  testRunner.log((await dp.Page.captureScreenshot()).error ||
                 'FAIL: expected error');

  testRunner.log('HiDPI full-page screenshot exceeding max pixel area:');
  await dp.Emulation.setDeviceMetricsOverride({
    width: 800,
    height: 600,
    deviceScaleFactor: 2,
    mobile: false,
  });
  await session.evaluateAsync(`
    document.body.style.margin = '0';
    const div = document.createElement('div');
    div.style.cssText = 'width: 12000px; height: 12000px;';
    document.body.appendChild(div);
    new Promise(resolve => {
      function check() {
        div.getBoundingClientRect();
        if (window.devicePixelRatio === 2) {
          requestAnimationFrame(() => requestAnimationFrame(resolve));
          return;
        }
        requestAnimationFrame(check);
      }
      requestAnimationFrame(check);
    });
  `);
  testRunner.log(
      (await dp.Page.captureScreenshot({captureBeyondViewport: true})).error ||
      'FAIL: expected error');

  await dp.Emulation.clearDeviceMetricsOverride();
  testRunner.completeTest();
})
