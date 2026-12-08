(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {page, dp} = await testRunner.startBlank(
      `Tests that resolving a bluetooth prompt in one session cleans up other sessions.`);

  const BluetoothHelper =
      await testRunner.loadScript('resources/bluetooth-test.js')
  const helper = new BluetoothHelper(testRunner, dp);

  await helper.setupFakeBluetooth();
  const dp2 = (await page.createSession()).protocol;

  await dp.DeviceAccess.enable();
  await dp2.DeviceAccess.enable();

  const requestDevicePromise = helper.evaluateRequestDevice();
  const [{params: {id: id1}}, {params: {id: id2}}] = await Promise.all([
    dp.DeviceAccess.onceDeviceRequestPrompted(),
    dp2.DeviceAccess.onceDeviceRequestPrompted(),
  ]);

  // Send both commands without waiting for the first response.
  const [first, second] = await Promise.all([
    dp.DeviceAccess.cancelPrompt({id: id1}),
    dp2.DeviceAccess.cancelPrompt({id: id2}),
  ]);
  testRunner.log(first.result, 'first session cancelPrompt: ');
  testRunner.log(second.error, 'second session cancelPrompt: ');

  testRunner.log(await requestDevicePromise,
                 'navigator.bluetooth.requestDevice: ');

  testRunner.completeTest();
});
