(function() {

class BluetoothHelper {
  constructor(testRunner, protocol) {
    this._testRunner = testRunner;
    this._protocol = protocol;
  }

  async setupFakeBluetooth() {
    const bluetoothMojom = await import(
        '/gen/device/bluetooth/public/mojom/emulation/fake_bluetooth.mojom.m.js');
    const contentMojom = await import(
        '/gen/content/web_test/common/fake_bluetooth_chooser.mojom.m.js');

    const fakeBluetooth = new bluetoothMojom.FakeBluetoothRemote();
    fakeBluetooth.$.bindNewPipeAndPassReceiver().bindInBrowser('process');
    await fakeBluetooth.setLESupported(true);

    const {fakeCentral: fakeBluetoothCentral} =
        await fakeBluetooth.simulateCentral(
            bluetoothMojom.CentralState.POWERED_ON);
    const simulateAdvertisementReceived = () =>
        (fakeBluetoothCentral.simulateAdvertisementReceived({
          deviceAddress: '01:23:45:67:89:AB',
          rssi: 127,
          scanRecord: {
            name: 'Device',
            appearance: {hasValue: false, value: 0},
            txPower: {hasValue: false, value: 0},
          }
        }));

    // Create a FakeBluetoothChooser to override the default chooser
    // WebTestContentBrowserClient would create.
    {
      const fakeBluetoothChooserFactoryRemote =
          new contentMojom.FakeBluetoothChooserFactoryRemote();
      fakeBluetoothChooserFactoryRemote.$.bindNewPipeAndPassReceiver()
          .bindInBrowser('process');

      const fakeBluetoothChooserPtr =
          new contentMojom.FakeBluetoothChooserRemote();
      let resolveChooserClosed;
      const chooserClosedPromise = new Promise(resolve => {
        resolveChooserClosed = resolve;
      });
      const fakeBluetoothChooserClientReceiver =
          new contentMojom.FakeBluetoothChooserClientReceiver({
            onEvent(event) {
              if (event.type === contentMojom.ChooserEventType.CHOOSER_CLOSED) {
                resolveChooserClosed();
              }
            }
          });
      await fakeBluetoothChooserFactoryRemote.createFakeBluetoothChooser(
          fakeBluetoothChooserPtr.$.bindNewPipeAndPassReceiver(),
          fakeBluetoothChooserClientReceiver.$.associateAndPassRemote());
      return {
        fakeBluetooth,
        fakeBluetoothCentral,
        fakeBluetoothChooser: fakeBluetoothChooserPtr,
        chooserClosedPromise,
        simulateAdvertisementReceived,
      };
    }
  }

  async evaluateRequestDevice() {
    // Trigger transient user activation and wait for a CDP round-trip over the
    // channel-associated DevToolsSessionHost before calling requestDevice(),
    // so LocalFrameHost::UpdateUserActivationState reaches the browser process
    // before WebBluetoothService::RequestDevice (on a separate Mojo pipe).
    await this._protocol.Runtime.evaluate({
      expression: 'void 0',
      userGesture: true,
    });
    const device = await this._protocol.Runtime.evaluate({
      expression: 'navigator.bluetooth.requestDevice({acceptAllDevices: true})',
      awaitPromise: true,
      userGesture: true
    });
    return device.result.result;
  }
}

return BluetoothHelper;
})()
