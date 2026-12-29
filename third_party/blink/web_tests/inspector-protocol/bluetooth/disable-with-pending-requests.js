(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startBlank(
      'Tests that BluetoothEmulation.disable completes pending GATT requests');
  const bp = testRunner.browserP();

  const BluetoothHelper =
      await testRunner.loadScript('resources/bluetooth-helper.js');
  const helper = new BluetoothHelper(testRunner, dp, session);
  await helper.setupPreconnectedPeripheral();
  await helper.requestDevice({
    acceptAllDevices: true,
    optionalServices: [BluetoothHelper.HEART_RATE_SERVICE_UUID],
  });

  // Respond to the connection request, but leave service discovery pending.
  bp.BluetoothEmulation.onGattOperationReceived(({params: {address, type}}) => {
    if (type === 'connection') {
      return bp.BluetoothEmulation.simulateGATTOperationResponse(
          {address, type, code: BluetoothHelper.HCI_SUCCESS});
    }
  });

  const connected = await session.evaluateAsyncWithUserGesture(async () => {
    window.device = (await navigator.bluetooth.getDevices())[0];
    window.disconnected = new Promise(resolve => {
      window.device.addEventListener('gattserverdisconnected', resolve);
    });
    const server = await window.device.gatt.connect();
    return server.connected;
  });
  testRunner.log(`GATT connect result: ${connected}`);

  await session.evaluateAsync(async () => {
    window.servicesResult = window.device.gatt.getPrimaryServices().then(
        () => 'resolved', e => `${e.name}: ${e.message}`);
    // Round trip over the same Mojo pipe, so that the browser has received
    // the getPrimaryServices() request before emulation is disabled.
    await navigator.bluetooth.getAvailability();
  });

  await bp.BluetoothEmulation.disable();

  const servicesResult =
      await session.evaluateAsync(() => window.servicesResult);
  testRunner.log(`Get primary services result: ${servicesResult}`);
  await session.evaluateAsync(() => window.disconnected);
  const connectedAfterDisable =
      await session.evaluate(() => window.device.gatt.connected);
  testRunner.log(`GATT connected after disable: ${connectedAfterDisable}`);
  testRunner.completeTest();
});
