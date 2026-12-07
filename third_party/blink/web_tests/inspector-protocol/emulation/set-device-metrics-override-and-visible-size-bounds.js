(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startHTML(
      '<div style="width:100px;height:100px;background:red;filter:blur(1px)"></div>',
      'Tests Emulation.setVisibleSize and Emulation.setDeviceMetricsOverride geometry bounds.');

  testRunner.log('setVisibleSize rejects INT_MAX width:');
  testRunner.log(
      (await dp.Emulation.setVisibleSize({width: 2147483647, height: 1000}))
          .error ||
      'FAIL: expected error');

  testRunner.log('setVisibleSize rejects negative width:');
  testRunner.log(
      (await dp.Emulation.setVisibleSize({width: -1, height: 100})).error ||
      'FAIL: expected error');

  testRunner.log('setVisibleSize rejects width above max:');
  testRunner.log(
      (await dp.Emulation.setVisibleSize({width: 10000001, height: 100}))
          .error ||
      'FAIL: expected error');

  await session.evaluateAsync(
      'new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)))');
  const screenshot = await dp.Page.captureScreenshot();
  testRunner.log(screenshot.result && screenshot.result.data ?
                     'screenshot succeeded' :
                     screenshot.error);

  const invalidCases = [
    [
      'deviceScaleFactor float overflow',
      {width: 100, height: 100, deviceScaleFactor: 1e100, mobile: false},
    ],
    [
      'viewport x float overflow',
      {
        width: 100,
        height: 100,
        deviceScaleFactor: 1,
        mobile: false,
        viewport: {x: 1e100, y: 0, width: 0, height: 0, scale: 1},
      },
    ],
    [
      'viewport scale float overflow',
      {
        width: 100,
        height: 100,
        deviceScaleFactor: 1,
        mobile: false,
        viewport: {x: 0, y: 0, width: 0, height: 0, scale: 1e100},
      },
    ],
    [
      'viewport width exceeds max',
      {
        width: 100,
        height: 100,
        deviceScaleFactor: 1,
        mobile: false,
        viewport: {x: 0, y: 0, width: 1e20, height: 100, scale: 1},
      },
    ],
    [
      'negative viewport width',
      {
        width: 100,
        height: 100,
        deviceScaleFactor: 1,
        mobile: false,
        viewport: {x: 0, y: 0, width: -1, height: 100, scale: 1},
      },
    ],
  ];
  for (const [label, params] of invalidCases) {
    testRunner.log(`setDeviceMetricsOverride ${label}:`);
    testRunner.log(
        (await dp.Emulation.setDeviceMetricsOverride(params)).error ||
        'FAIL: expected error');
  }

  testRunner.log('setDeviceMetricsOverride allows negative viewport x/y:');
  testRunner.log(await dp.Emulation.setDeviceMetricsOverride({
    width: 100,
    height: 100,
    deviceScaleFactor: 1,
    mobile: false,
    viewport: {x: -1, y: -1, width: 100, height: 100, scale: 1},
  }));

  testRunner.completeTest();
})
