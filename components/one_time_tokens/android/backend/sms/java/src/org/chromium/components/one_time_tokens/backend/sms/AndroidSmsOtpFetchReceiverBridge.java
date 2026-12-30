// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.one_time_tokens.backend.sms;

import androidx.annotation.VisibleForTesting;

import com.google.android.gms.common.api.ApiException;
import com.google.android.gms.common.api.CommonStatusCodes;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;
import org.jni_zero.NativeClassQualifiedName;
import org.jni_zero.NativeMethods;

import org.chromium.base.ThreadUtils;
import org.chromium.base.task.PostTask;
import org.chromium.base.task.TaskTraits;
import org.chromium.build.annotations.NullMarked;
import org.chromium.components.one_time_tokens.backend.OneTimeTokensBackendException;

/**
 * Java-counterpart of the native AndroidSmsOtpFetchReceiverBridge. It's part of the OTP value
 * fetching backend that forwards operation callbacks to the native one-time-tokens backend.
 * Callbacks may arrive on any thread; all native calls happen on the UI thread.
 */
@NullMarked
@JNINamespace("one_time_tokens")
class AndroidSmsOtpFetchReceiverBridge {
    // Only accessed on the UI thread.
    private long mNativeReceiverBridge;

    AndroidSmsOtpFetchReceiverBridge(long nativeReceiverBridge) {
        ThreadUtils.assertOnUiThread();
        mNativeReceiverBridge = nativeReceiverBridge;
    }

    @CalledByNative
    static AndroidSmsOtpFetchReceiverBridge create(long nativeReceiverBridge) {
        return new AndroidSmsOtpFetchReceiverBridge(nativeReceiverBridge);
    }

    void onOtpValueRetrieved(String otpValue) {
        PostTask.runOrPostTask(
                TaskTraits.UI_DEFAULT,
                () -> {
                    if (mNativeReceiverBridge == 0) return;
                    AndroidSmsOtpFetchReceiverBridgeJni.get()
                            .onOtpValueRetrieved(mNativeReceiverBridge, otpValue);
                });
    }

    void onOtpValueRetrievalError(Exception exception) {
        int errorCode = toApiErrorCode(exception);
        PostTask.runOrPostTask(
                TaskTraits.UI_DEFAULT,
                () -> {
                    if (mNativeReceiverBridge == 0) return;
                    AndroidSmsOtpFetchReceiverBridgeJni.get()
                            .onOtpValueRetrievalError(mNativeReceiverBridge, errorCode);
                });
    }

    private static int toApiErrorCode(Exception exception) {
        if (exception instanceof OneTimeTokensBackendException backendException) {
            return backendException.getErrorCode();
        }
        if (exception instanceof ApiException apiException) {
            return apiException.getStatusCode();
        }
        return CommonStatusCodes.ERROR;
    }

    @CalledByNative
    @VisibleForTesting
    void destroy() {
        ThreadUtils.assertOnUiThread();
        mNativeReceiverBridge = 0;
    }

    @NativeMethods
    interface Natives {
        @NativeClassQualifiedName("one_time_tokens::AndroidSmsOtpFetchReceiverBridge")
        void onOtpValueRetrieved(
                long nativeAndroidSmsOtpFetchReceiverBridge,
                @JniType("std::string") String otpValue);

        @NativeClassQualifiedName("one_time_tokens::AndroidSmsOtpFetchReceiverBridge")
        void onOtpValueRetrievalError(
                long nativeAndroidSmsOtpFetchReceiverBridge, int apiErrorCode);
    }
}
