(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startBlank(
      `Tests that a bluetooth device request prompt cannot be canceled after a device was selected.`);

  const BluetoothHelper =
      await testRunner.loadScript('resources/bluetooth-test.js')
  const helper = new BluetoothHelper(testRunner, dp);

  const {simulateAdvertisementReceived} = await helper.setupFakeBluetooth();
  await dp.DeviceAccess.enable();

  const requestDevicePromise = helper.evaluateRequestDevice();
  await dp.DeviceAccess.onceDeviceRequestPrompted();
  simulateAdvertisementReceived();
  const {params: {id, devices: [{id: deviceId}]}} =
      await dp.DeviceAccess.onceDeviceRequestPrompted(({params: {devices}}) =>
                                                          devices.length > 0);

  // Send both commands without waiting for the first response.
  const [select, cancel] = await Promise.all([
    dp.DeviceAccess.selectPrompt({id, deviceId}),
    dp.DeviceAccess.cancelPrompt({id}),
  ]);
  testRunner.log(select.result, 'selectPrompt: ');
  testRunner.log(cancel.error, 'cancelPrompt: ');

  testRunner.log(await requestDevicePromise,
                 'navigator.bluetooth.requestDevice: ');

  testRunner.completeTest();
});
