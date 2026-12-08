(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {dp} = await testRunner.startBlank(
      `Tests that resolving a bluetooth prompt via the chooser cleans up CDP prompt ids.`);

  const BluetoothHelper =
      await testRunner.loadScript('resources/bluetooth-test.js')
  const helper = new BluetoothHelper(testRunner, dp);

  const {
    fakeBluetoothChooser,
    chooserClosedPromise,
    simulateAdvertisementReceived,
  } = await helper.setupFakeBluetooth();
  await dp.DeviceAccess.enable();

  const requestDevicePromise = helper.evaluateRequestDevice();
  await dp.DeviceAccess.onceDeviceRequestPrompted();
  simulateAdvertisementReceived();
  const {params: {id, devices: [{id: deviceId}]}} =
      await dp.DeviceAccess.onceDeviceRequestPrompted(({params: {devices}}) =>
                                                          devices.length > 0);

  fakeBluetoothChooser.selectPeripheral(deviceId);
  await chooserClosedPromise;

  const cancel = await dp.DeviceAccess.cancelPrompt({id});
  testRunner.log(cancel.error, 'cancelPrompt: ');

  testRunner.log(await requestDevicePromise,
                 'navigator.bluetooth.requestDevice: ');

  testRunner.completeTest();
});
