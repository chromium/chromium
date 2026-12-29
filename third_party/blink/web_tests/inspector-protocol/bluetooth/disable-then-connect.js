(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests that GATT connect fails cleanly after BluetoothEmulation.disable');
  const bp = testRunner.browserP();

  const BluetoothHelper =
      await testRunner.loadScript('resources/bluetooth-helper.js');
  const helper = new BluetoothHelper(testRunner, dp, session);
  await helper.setupPreconnectedPeripheral();
  await helper.requestDevice({acceptAllDevices: true});

  // Keep a reference to the device, as getDevices() needs an adapter.
  await session.evaluateAsync(async () => {
    window.device = (await navigator.bluetooth.getDevices())[0];
  });

  await bp.BluetoothEmulation.disable();

  const connectResult = await session.evaluateAsyncWithUserGesture(async () => {
    try {
      await window.device.gatt.connect();
      return 'connected';
    } catch (e) {
      return `${e.name}: ${e.message}`;
    }
  });
  testRunner.log(`GATT connect result: ${connectResult}`);
  testRunner.completeTest();
});
