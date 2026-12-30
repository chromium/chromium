// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.device.bluetooth;

import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothGatt;
import android.os.ParcelUuid;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniPtr;
import org.jni_zero.JniRawPtr;
import org.jni_zero.JniType;
import org.jni_zero.JniTypeToken;
import org.jni_zero.NativeMethods;

import org.chromium.base.ContextUtils;
import org.chromium.base.Log;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.device.bluetooth.wrapper.BluetoothDeviceWrapper;
import org.chromium.device.bluetooth.wrapper.BluetoothGattCallbackWrapper;
import org.chromium.device.bluetooth.wrapper.BluetoothGattCharacteristicWrapper;
import org.chromium.device.bluetooth.wrapper.BluetoothGattDescriptorWrapper;
import org.chromium.device.bluetooth.wrapper.BluetoothGattServiceWrapper;
import org.chromium.device.bluetooth.wrapper.BluetoothGattWrapper;
import org.chromium.device.bluetooth.wrapper.BluetoothSocketWrapper;
import org.chromium.device.bluetooth.wrapper.ThreadUtilsWrapper;

import java.io.IOException;
import java.util.HashMap;
import java.util.UUID;

/**
 * Exposes android.bluetooth.BluetoothDevice as necessary for C++ device::BluetoothDeviceAndroid.
 *
 * <p>Lifetime is controlled by device::BluetoothDeviceAndroid.
 */
@JNINamespace("device")
@NullMarked
final class ChromeBluetoothDevice {
    @JniType("::device::BluetoothDeviceAndroid")
    interface NativeBluetoothDeviceAndroid extends JniTypeToken {}

    private static final String TAG = "Bluetooth";

    private @Nullable JniRawPtr<NativeBluetoothDeviceAndroid> mNativeBluetoothDeviceAndroid;
    final BluetoothDeviceWrapper mDevice;
    @Nullable BluetoothGattWrapper mBluetoothGatt;
    private boolean mPendingGattConnection;
    private final BluetoothGattCallbackImpl mBluetoothGattCallbackImpl;
    final HashMap<BluetoothGattCharacteristicWrapper, ChromeBluetoothRemoteGattCharacteristic>
            mWrapperToChromeCharacteristicsMap;
    final HashMap<BluetoothGattDescriptorWrapper, ChromeBluetoothRemoteGattDescriptor>
            mWrapperToChromeDescriptorsMap;

    private ChromeBluetoothDevice(
            JniRawPtr<NativeBluetoothDeviceAndroid> nativeBluetoothDeviceAndroid,
            BluetoothDeviceWrapper deviceWrapper) {
        mNativeBluetoothDeviceAndroid = nativeBluetoothDeviceAndroid;
        mDevice = deviceWrapper;
        mBluetoothGattCallbackImpl = new BluetoothGattCallbackImpl();
        mWrapperToChromeCharacteristicsMap = new HashMap<>();
        mWrapperToChromeDescriptorsMap = new HashMap<>();
        Log.v(TAG, "ChromeBluetoothDevice created.");
    }

    /** Handles C++ object being destroyed. */
    @CalledByNative
    private void onBluetoothDeviceAndroidDestruction() {
        if (mBluetoothGatt != null) {
            mBluetoothGatt.close();
            mBluetoothGatt = null;
        }
        if (mNativeBluetoothDeviceAndroid != null) {
            mNativeBluetoothDeviceAndroid.release();
            mNativeBluetoothDeviceAndroid = null;
        }
    }

    // ---------------------------------------------------------------------------------------------
    // BluetoothDeviceAndroid methods implemented in java:

    // Implements BluetoothDeviceAndroid::Create.
    @CalledByNative
    static ChromeBluetoothDevice create(
            JniRawPtr<NativeBluetoothDeviceAndroid> nativeBluetoothDeviceAndroid,
            BluetoothDeviceWrapper deviceWrapper) {
        return new ChromeBluetoothDevice(nativeBluetoothDeviceAndroid, deviceWrapper);
    }

    // Implements BluetoothDeviceAndroid::GetBluetoothClass.
    @CalledByNative
    private int getBluetoothClass() {
        return mDevice.getBluetoothClass_getDeviceClass();
    }

    // Implements BluetoothDeviceAndroid::GetType.
    @CalledByNative
    private int getType() {
        return mDevice.getType();
    }

    // Implements BluetoothDeviceAndroid::GetAddress.
    @CalledByNative
    private @JniType("std::string") String getAddress() {
        return mDevice.getAddress();
    }

    // Implements BluetoothDeviceAndroid::GetName.
    @CalledByNative
    private @JniType("std::optional<std::string>") @Nullable String getName() {
        return mDevice.getName();
    }

    // Implements BluetoothDeviceAndroid::IsPaired.
    @CalledByNative
    private boolean isPaired() {
        return mDevice.getBondState() == BluetoothDevice.BOND_BONDED;
    }

    // Implements BluetoothDeviceAndroid::GetUUIDs for classic devices.
    @CalledByNative
    @JniType("std::vector<std::string>")
    private String[] getUuids() {
        ParcelUuid[] uuids = mDevice.getUuids();
        if (uuids == null) {
            return new String[0];
        }
        String[] uuidStrings = new String[uuids.length];
        for (int i = 0; i < uuids.length; i++) {
            uuidStrings[i] = uuids[i].getUuid().toString();
        }
        return uuidStrings;
    }

    // Implements BluetoothDeviceAndroid::ConnectToService.
    @CalledByNative
    @Nullable
    private Outcome<BluetoothSocketWrapper> connectToService(
            @JniType("std::string") String uuidString) {
        try {
            return new Outcome<>(
                    mDevice.createRfcommSocketToServiceRecord(UUID.fromString(uuidString)));
        } catch (IOException e) {
            return new Outcome<>(e);
        }
    }

    // Implements BluetoothDeviceAndroid::ConnectToServiceInsecurely.
    @CalledByNative
    @Nullable
    private Outcome<BluetoothSocketWrapper> connectToServiceInsecurely(
            @JniType("std::string") String uuidString) {
        try {
            return new Outcome<>(
                    mDevice.createInsecureRfcommSocketToServiceRecord(UUID.fromString(uuidString)));
        } catch (IOException e) {
            return new Outcome<>(e);
        }
    }

    // Implements BluetoothDeviceAndroid::CreateGattConnectionImpl.
    @CalledByNative
    private void createGattConnectionImpl() {
        Log.i(TAG, "connectGatt");

        if (mBluetoothGatt != null) mBluetoothGatt.close();

        // autoConnect set to false as under experimentation using autoConnect failed to complete
        // connections.
        mPendingGattConnection = true;
        mBluetoothGatt =
                mDevice.connectGatt(
                        ContextUtils.getApplicationContext(),
                        /* autoConnect= */ false,
                        mBluetoothGattCallbackImpl,
                        // Prefer LE for dual-mode devices due to lower energy consumption.
                        BluetoothDevice.TRANSPORT_LE);
        if (mBluetoothGatt == null) {
            mBluetoothGattCallbackImpl.onConnectionStateChange(
                    BluetoothGatt.GATT_FAILURE,
                    android.bluetooth.BluetoothProfile.STATE_DISCONNECTED);
        }
    }

    // Implements BluetoothDeviceAndroid::DisconnectGatt.
    @CalledByNative
    private void disconnectGatt() {
        Log.i(TAG, "BluetoothGatt.disconnect");
        if (mBluetoothGatt == null) return;

        boolean pendingGattConnection = mPendingGattConnection;
        mBluetoothGatt.disconnect();
        if (pendingGattConnection) {
            // Some Android Bluetooth stacks do not report a callback when disconnect() cancels a
            // pending connectGatt(); see
            // https://android-review.googlesource.com/c/platform/packages/modules/Bluetooth/+/4105933.
            mPendingGattConnection = false;
            mBluetoothGatt.close();
            mBluetoothGatt = null;
            if (mNativeBluetoothDeviceAndroid != null) {
                ChromeBluetoothDeviceJni.get()
                        .onConnectionStateChange(
                                mNativeBluetoothDeviceAndroid,
                                BluetoothGatt.GATT_FAILURE,
                                /* connected= */ false);
            }
        }
    }

    // Implements callbacks related to a GATT connection.
    private class BluetoothGattCallbackImpl implements BluetoothGattCallbackWrapper {
        @Override
        public void onConnectionStateChange(int status, int newState) {
            Log.i(
                    TAG,
                    "onConnectionStateChange status:%d newState:%s",
                    status,
                    (newState == android.bluetooth.BluetoothProfile.STATE_CONNECTED)
                            ? "Connected"
                            : "Disconnected");

            ThreadUtilsWrapper.getInstance()
                    .runOnUiThread(() -> onConnectionStateChangeUiThread(status, newState));
        }

        private void onConnectionStateChangeUiThread(int status, int newState) {
            mPendingGattConnection = false;
            if (newState == android.bluetooth.BluetoothProfile.STATE_CONNECTED) {
                if (mBluetoothGatt == null) {
                    return;
                }
                BluetoothGattWrapper bluetoothGatt = mBluetoothGatt;
                // Try requesting for a larger ATT MTU so that more information can be exchanged per
                // transmission.
                if (!bluetoothGatt.requestMtu(517)) {
                    bluetoothGatt.discoverServices();
                }
            } else if (newState == android.bluetooth.BluetoothProfile.STATE_DISCONNECTED) {
                if (mBluetoothGatt != null) {
                    mBluetoothGatt.close();
                    mBluetoothGatt = null;
                }
            }
            if (mNativeBluetoothDeviceAndroid != null) {
                ChromeBluetoothDeviceJni.get()
                        .onConnectionStateChange(
                                mNativeBluetoothDeviceAndroid,
                                status,
                                newState == android.bluetooth.BluetoothProfile.STATE_CONNECTED);
            }
        }

        @Override
        public void onMtuChanged(final int mtu, final int status) {
            final boolean success = status == android.bluetooth.BluetoothGatt.GATT_SUCCESS;
            Log.i(TAG, "onMtuChanged mtu:%d status:%d==%s", mtu, status, success ? "OK" : "Error");
            ThreadUtilsWrapper.getInstance()
                    .runOnUiThread(
                            () -> {
                                if (mNativeBluetoothDeviceAndroid == null
                                        || mBluetoothGatt == null) {
                                    return;
                                }
                                ChromeBluetoothDeviceJni.get()
                                        .onMtuChanged(mNativeBluetoothDeviceAndroid, mtu, success);
                                mBluetoothGatt.discoverServices();
                            });
        }

        @Override
        public void onServicesDiscovered(final int status) {
            Log.i(
                    TAG,
                    "onServicesDiscovered status:%d==%s",
                    status,
                    status == android.bluetooth.BluetoothGatt.GATT_SUCCESS ? "OK" : "Error");
            ThreadUtilsWrapper.getInstance()
                    .runOnUiThread(() -> onServicesDiscoveredUiThread());
        }

        private void onServicesDiscoveredUiThread() {
            if (mNativeBluetoothDeviceAndroid != null) {
                // When the device disconnects it deletes mBluetoothGatt, so we need to check it's
                // not null.
                if (mBluetoothGatt == null) {
                    return;
                }

                // TODO(crbug.com/40452041): Update or replace existing GATT objects if they change
                // after initial discovery.
                for (BluetoothGattServiceWrapper service : mBluetoothGatt.getServices()) {
                    // Create an adapter unique service ID. getInstanceId only differs between
                    // service instances with the same UUID on this device.
                    String serviceInstanceId =
                            getAddress()
                                    + "/"
                                    + service.getUuid().toString()
                                    + ","
                                    + service.getInstanceId();
                    ChromeBluetoothDeviceJni.get()
                            .createGattRemoteService(
                                    mNativeBluetoothDeviceAndroid, serviceInstanceId, service);
                }
                ChromeBluetoothDeviceJni.get()
                        .onGattServicesDiscovered(mNativeBluetoothDeviceAndroid);
            }
        }

        @Override
        public void onCharacteristicChanged(
                final BluetoothGattCharacteristicWrapper characteristic) {
            Log.i(TAG, "device onCharacteristicChanged.");
            // Copy the characteristic's value for this event so that new notifications that
            // arrive before the posted task runs do not affect this event's value.
            byte[] value = characteristic.getValue();
            ThreadUtilsWrapper.getInstance()
                    .runOnUiThread(
                            () -> {
                                ChromeBluetoothRemoteGattCharacteristic chromeCharacteristic =
                                        mWrapperToChromeCharacteristicsMap.get(characteristic);
                                if (chromeCharacteristic == null) {
                                    // Android events arriving with no Chrome object is expected
                                    // rarely only when the event races object destruction.
                                    Log.v(
                                            TAG,
                                            "onCharacteristicChanged when chromeCharacteristic"
                                                    + " == null.");
                                } else {
                                    chromeCharacteristic.onCharacteristicChanged(value);
                                }
                            });
        }

        @Override
        public void onCharacteristicRead(
                final BluetoothGattCharacteristicWrapper characteristic,
                final int status) {
            ThreadUtilsWrapper.getInstance()
                    .runOnUiThread(
                            () -> {
                                ChromeBluetoothRemoteGattCharacteristic chromeCharacteristic =
                                        mWrapperToChromeCharacteristicsMap.get(characteristic);
                                if (chromeCharacteristic == null) {
                                    // Android events arriving with no Chrome object is expected
                                    // rarely: only when the event races object destruction.
                                    Log.v(
                                            TAG,
                                            "onCharacteristicRead when chromeCharacteristic =="
                                                    + " null.");
                                } else {
                                    chromeCharacteristic.onCharacteristicRead(status);
                                }
                            });
        }

        @Override
        public void onCharacteristicWrite(
                final BluetoothGattCharacteristicWrapper characteristic,
                final int status) {
            ThreadUtilsWrapper.getInstance()
                    .runOnUiThread(
                            () -> {
                                ChromeBluetoothRemoteGattCharacteristic chromeCharacteristic =
                                        mWrapperToChromeCharacteristicsMap.get(characteristic);
                                if (chromeCharacteristic == null) {
                                    // Android events arriving with no Chrome object is expected
                                    // rarely: only when the event races object destruction.
                                    Log.v(
                                            TAG,
                                            "onCharacteristicWrite when chromeCharacteristic =="
                                                    + " null.");
                                } else {
                                    chromeCharacteristic.onCharacteristicWrite(status);
                                }
                            });
        }

        @Override
        public void onDescriptorRead(
                final BluetoothGattDescriptorWrapper descriptor, final int status) {
            ThreadUtilsWrapper.getInstance()
                    .runOnUiThread(
                            () -> {
                                ChromeBluetoothRemoteGattDescriptor chromeDescriptor =
                                        mWrapperToChromeDescriptorsMap.get(descriptor);
                                if (chromeDescriptor == null) {
                                    // Android events arriving with no Chrome object is expected
                                    // rarely: only when the event races object destruction.
                                    Log.v(TAG, "onDescriptorRead when chromeDescriptor == null.");
                                } else {
                                    chromeDescriptor.onDescriptorRead(status);
                                }
                            });
        }

        @Override
        public void onDescriptorWrite(
                final BluetoothGattDescriptorWrapper descriptor, final int status) {
            ThreadUtilsWrapper.getInstance()
                    .runOnUiThread(
                            () -> {
                                ChromeBluetoothRemoteGattDescriptor chromeDescriptor =
                                        mWrapperToChromeDescriptorsMap.get(descriptor);
                                if (chromeDescriptor == null) {
                                    // Android events arriving with no Chrome object is expected
                                    // rarely: only when the event races object destruction.
                                    Log.v(TAG, "onDescriptorWrite when chromeDescriptor == null.");
                                } else {
                                    chromeDescriptor.onDescriptorWrite(status);
                                }
                            });
        }
    }

    @NativeMethods
    interface Natives {
        // Binds to BluetoothDeviceAndroid::OnConnectionStateChange.
        void onConnectionStateChange(
                JniPtr<NativeBluetoothDeviceAndroid> self, int status, boolean connected);

        // Binds to BluetoothDeviceAndroid::OnMtuChanged.
        void onMtuChanged(JniPtr<NativeBluetoothDeviceAndroid> self, int mtu, boolean success);

        // Binds to BluetoothDeviceAndroid::CreateGattRemoteService.
        void createGattRemoteService(
                JniPtr<NativeBluetoothDeviceAndroid> self,
                @JniType("std::string") String instanceId,
                BluetoothGattServiceWrapper serviceWrapper);

        // Binds to BluetoothDeviceAndroid::GattServicesDiscovered.
        void onGattServicesDiscovered(JniPtr<NativeBluetoothDeviceAndroid> self);
    }
}
