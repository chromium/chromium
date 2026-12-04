// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview.metrics;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;

import org.chromium.android_webview.common.PlatformServiceBridge;
import org.chromium.build.annotations.NullMarked;

import java.net.HttpURLConnection;

/** Passes UMA logs from native to the platform logging mechanism. */
@JNINamespace("metrics")
@NullMarked
public class AndroidMetricsLogUploader {
    @CalledByNative
    public static int uploadLog(byte[] data) {
        PlatformServiceBridge.getInstance().logMetrics(data);
        return HttpURLConnection.HTTP_OK;
    }
}
