(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startBlank(
      `Tests that a bluetooth device request prompt can only be canceled once.`);

  const BluetoothHelper =
      await testRunner.loadScript('resources/bluetooth-test.js')
  const helper = new BluetoothHelper(testRunner, dp);

  await helper.setupFakeBluetooth();
  await dp.DeviceAccess.enable();

  const requestDevicePromise = helper.evaluateRequestDevice();
  const {params: {id}} = await dp.DeviceAccess.onceDeviceRequestPrompted();

  // Send both commands without waiting for the first response.
  const [first, second] = await Promise.all([
    dp.DeviceAccess.cancelPrompt({id}),
    dp.DeviceAccess.cancelPrompt({id}),
  ]);
  testRunner.log(first.result, 'first cancelPrompt: ');
  testRunner.log(second.error, 'second cancelPrompt: ');

  testRunner.log(await requestDevicePromise,
                 'navigator.bluetooth.requestDevice: ');

  testRunner.completeTest();
});
