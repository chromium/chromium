// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.device.bluetooth;

import android.bluetooth.le.ScanFilter;
import android.os.ParcelUuid;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;

import org.chromium.build.annotations.NullMarked;

/**
 * Exposes android.bluetooth.le.ScanFilter.Builder as necessary for C++.
 * This class is used to implement
 * BluetoothAdapterAndroid::CreateAndroidFilter()
 */
@JNINamespace("device")
@NullMarked
final class ChromeBluetoothScanFilterBuilder {
    private final ScanFilter.Builder mBuilder;

    /** Constructs a ChromeBluetoothScanFilter */
    public ChromeBluetoothScanFilterBuilder() {
        mBuilder = new ScanFilter.Builder();
    }

    // Creates and returns a new ChromeBluetoothScanFilterBuilder
    @CalledByNative
    private static ChromeBluetoothScanFilterBuilder create() {
        return new ChromeBluetoothScanFilterBuilder();
    }

    @CalledByNative
    private void setServiceUuid(@JniType("std::string") String uuid) {
        mBuilder.setServiceUuid(ParcelUuid.fromString(uuid));
    }

    @CalledByNative
    private void setDeviceName(@JniType("std::string") String deviceName) {
        mBuilder.setDeviceName(deviceName);
    }

    @CalledByNative
    public ScanFilter build() {
        return mBuilder.build();
    }
}
