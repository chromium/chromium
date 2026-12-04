// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.one_time_tokens.backend.sms;

import static android.os.Looper.getMainLooper;

import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.robolectric.Shadows.shadowOf;

import com.google.android.gms.common.api.ApiException;
import com.google.android.gms.common.api.CommonStatusCodes;
import com.google.android.gms.common.api.Status;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;

import org.chromium.base.JavaUtils;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.components.one_time_tokens.backend.OneTimeTokensBackendErrorCode;
import org.chromium.components.one_time_tokens.backend.OneTimeTokensBackendException;

import java.util.concurrent.atomic.AtomicReference;

@RunWith(BaseRobolectricTestRunner.class)
public class AndroidSmsOtpFetchReceiverBridgeTest {

    private static final long S_FAKE_NATIVE_POINTER = 7;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private AndroidSmsOtpFetchReceiverBridge.Natives mReceiverBridgeJniMock;

    private AndroidSmsOtpFetchReceiverBridge mReceiverBridge;

    @Before
    public void setUp() {
        AndroidSmsOtpFetchReceiverBridgeJni.setInstanceForTesting(mReceiverBridgeJniMock);
        mReceiverBridge = new AndroidSmsOtpFetchReceiverBridge(S_FAKE_NATIVE_POINTER);
    }

    @Test
    public void testOnOtpValueRetrieved() {
        mReceiverBridge.onOtpValueRetrieved("123456");
        verify(mReceiverBridgeJniMock).onOtpValueRetrieved(S_FAKE_NATIVE_POINTER, "123456");
    }

    @Test
    public void testOnOtpValueRetrievalError() {
        ApiException receivedException = new ApiException(new Status(CommonStatusCodes.TIMEOUT));
        mReceiverBridge.onOtpValueRetrievalError(receivedException);
        verify(mReceiverBridgeJniMock)
                .onOtpValueRetrievalError(S_FAKE_NATIVE_POINTER, receivedException.getStatusCode());
    }

    @Test
    public void testOnOtpValueRetrievalError_backendException() {
        OneTimeTokensBackendException receivedException =
                new OneTimeTokensBackendException(
                        "test", OneTimeTokensBackendErrorCode.GMSCORE_VERSION_NOT_SUPPORTED);
        mReceiverBridge.onOtpValueRetrievalError(receivedException);
        verify(mReceiverBridgeJniMock)
                .onOtpValueRetrievalError(S_FAKE_NATIVE_POINTER, receivedException.getErrorCode());
    }

    // Tests that an unrecognized exception is reported with CommonStatusCodes.ERROR.
    @Test
    public void testOnOtpValueRetrievalError_genericException() {
        mReceiverBridge.onOtpValueRetrievalError(new Exception("test"));
        verify(mReceiverBridgeJniMock)
                .onOtpValueRetrievalError(S_FAKE_NATIVE_POINTER, CommonStatusCodes.ERROR);
    }

    // Tests that OTP values reported from a background thread are forwarded to JNI on the UI
    // thread.
    @Test
    public void testOnOtpValueRetrieved_fromBackgroundThread_dispatchesOnUiThread()
            throws InterruptedException {
        doAnswer(
                        invocation -> {
                            assertTrue(ThreadUtils.runningOnUiThread());
                            return null;
                        })
                .when(mReceiverBridgeJniMock)
                .onOtpValueRetrieved(anyLong(), anyString());

        runOnBackgroundThread(() -> mReceiverBridge.onOtpValueRetrieved("123456"));
        verify(mReceiverBridgeJniMock, never()).onOtpValueRetrieved(anyLong(), anyString());

        shadowOf(getMainLooper()).idle();

        verify(mReceiverBridgeJniMock).onOtpValueRetrieved(S_FAKE_NATIVE_POINTER, "123456");
    }

    // Tests that errors reported from a background thread are forwarded to JNI on the UI thread.
    @Test
    public void testOnOtpValueRetrievalError_fromBackgroundThread_dispatchesOnUiThread()
            throws InterruptedException {
        doAnswer(
                        invocation -> {
                            assertTrue(ThreadUtils.runningOnUiThread());
                            return null;
                        })
                .when(mReceiverBridgeJniMock)
                .onOtpValueRetrievalError(anyLong(), anyInt());

        OneTimeTokensBackendException receivedException =
                new OneTimeTokensBackendException(
                        "test", OneTimeTokensBackendErrorCode.GMSCORE_VERSION_NOT_SUPPORTED);

        runOnBackgroundThread(() -> mReceiverBridge.onOtpValueRetrievalError(receivedException));
        verify(mReceiverBridgeJniMock, never()).onOtpValueRetrievalError(anyLong(), anyInt());

        shadowOf(getMainLooper()).idle();

        verify(mReceiverBridgeJniMock)
                .onOtpValueRetrievalError(S_FAKE_NATIVE_POINTER, receivedException.getErrorCode());
    }

    // Tests that OTP values reported after destroy() are not forwarded to JNI.
    @Test
    public void testOnOtpValueRetrieved_afterDestroy_ignored() {
        mReceiverBridge.destroy();
        mReceiverBridge.onOtpValueRetrieved("123456");
        shadowOf(getMainLooper()).idle();
        verify(mReceiverBridgeJniMock, never()).onOtpValueRetrieved(anyLong(), anyString());
    }

    // Tests that errors reported after destroy() are not forwarded to JNI.
    @Test
    public void testOnOtpValueRetrievalError_afterDestroy_ignored() {
        OneTimeTokensBackendException receivedException =
                new OneTimeTokensBackendException(
                        "test", OneTimeTokensBackendErrorCode.GMSCORE_VERSION_NOT_SUPPORTED);
        mReceiverBridge.destroy();
        mReceiverBridge.onOtpValueRetrievalError(receivedException);
        shadowOf(getMainLooper()).idle();
        verify(mReceiverBridgeJniMock, never()).onOtpValueRetrievalError(anyLong(), anyInt());
    }

    // Tests that a queued background OTP value is not forwarded if destroy() runs before UI
    // dispatch.
    @Test
    public void testOnOtpValueRetrieved_destroyedBeforeUiDispatch_ignored()
            throws InterruptedException {
        runOnBackgroundThread(() -> mReceiverBridge.onOtpValueRetrieved("123456"));

        mReceiverBridge.destroy();
        shadowOf(getMainLooper()).idle();

        verify(mReceiverBridgeJniMock, never()).onOtpValueRetrieved(anyLong(), anyString());
    }

    // Tests that a queued background error is not forwarded if destroy() runs before UI dispatch.
    @Test
    public void testOnOtpValueRetrievalError_destroyedBeforeUiDispatch_ignored()
            throws InterruptedException {
        OneTimeTokensBackendException receivedException =
                new OneTimeTokensBackendException(
                        "test", OneTimeTokensBackendErrorCode.GMSCORE_VERSION_NOT_SUPPORTED);

        runOnBackgroundThread(() -> mReceiverBridge.onOtpValueRetrievalError(receivedException));

        mReceiverBridge.destroy();
        shadowOf(getMainLooper()).idle();

        verify(mReceiverBridgeJniMock, never()).onOtpValueRetrievalError(anyLong(), anyInt());
    }

    private static void runOnBackgroundThread(Runnable action) throws InterruptedException {
        AtomicReference<Throwable> thrown = new AtomicReference<>();
        Thread backgroundThread = new Thread(action);
        backgroundThread.setUncaughtExceptionHandler((thread, e) -> thrown.set(e));
        backgroundThread.start();
        backgroundThread.join(5000);
        assertFalse(backgroundThread.isAlive());
        Throwable failure = thrown.get();
        if (failure != null) {
            throw JavaUtils.throwUnchecked(failure);
        }
    }
}
