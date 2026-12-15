// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.browser_ui.client_certificate;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doThrow;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.mockito.Mockito.when;

import android.content.ActivityNotFoundException;
import android.content.Context;
import android.security.KeyChainAliasCallback;
import android.security.KeyChainException;

import org.jni_zero.JniUniquePtr;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.mockito.quality.Strictness;

import org.chromium.base.task.AsyncTask;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.RobolectricUtil;
import org.chromium.components.browser_ui.client_certificate.SSLClientCertificateRequest.CertAsyncTaskKeyChain;
import org.chromium.components.browser_ui.client_certificate.SSLClientCertificateRequest.CertSelectionFailureDialog;
import org.chromium.components.browser_ui.client_certificate.SSLClientCertificateRequest.KeyChainCertSelectionWrapper;
import org.chromium.components.browser_ui.client_certificate.SSLClientCertificateRequest.KeyChainDelegate;
import org.chromium.components.browser_ui.client_certificate.SSLClientCertificateRequest.NativeClientCertRequest;

import java.security.PrivateKey;
import java.security.cert.X509Certificate;

/** Unit tests for the SSLClientCertificateRequest class. */
@RunWith(BaseRobolectricTestRunner.class)
public class SSLClientCertificateRequestTest {
    private static final String TEST_ALIAS = "test_alias";

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule().strictness(Strictness.STRICT_STUBS);
    @Mock private KeyChainCertSelectionWrapper mKeyChainMock;
    @Mock private KeyChainAliasCallback mCallbackMock;
    @Mock private CertSelectionFailureDialog mFailureDialogMock;
    @Mock private Context mContextMock;
    @Mock private KeyChainDelegate mKeyChainDelegateMock;
    @Mock private SSLClientCertificateRequest.Natives mNativesMock;
    @Mock private JniUniquePtr<NativeClientCertRequest> mNativePtrMock;
    @Mock private PrivateKey mPrivateKeyMock;
    @Mock private X509Certificate mCertificateMock;

    @Before
    public void setUp() {
        SSLClientCertificateRequestJni.setInstanceForTesting(mNativesMock);
    }

    /** Runs a CertAsyncTaskKeyChain for TEST_ALIAS through its background and UI phases. */
    private void runCertAsyncTask() {
        new CertAsyncTaskKeyChain(mContextMock, mNativePtrMock, TEST_ALIAS, mKeyChainDelegateMock)
                .executeOnExecutor(AsyncTask.THREAD_POOL_EXECUTOR);
        RobolectricUtil.runAllBackgroundAndUi();
    }

    @Test
    public void testSelectCertActivityNotFound() {
        doThrow(new ActivityNotFoundException()).when(mKeyChainMock).choosePrivateKeyAlias();

        SSLClientCertificateRequest.maybeShowCertSelection(
                mKeyChainMock, mCallbackMock, mFailureDialogMock);

        verify(mKeyChainMock).choosePrivateKeyAlias();
        verify(mCallbackMock).alias(null);
        verify(mFailureDialogMock).show();
    }

    @Test
    public void testSelectCertActivityFound() {
        SSLClientCertificateRequest.maybeShowCertSelection(
                mKeyChainMock, mCallbackMock, mFailureDialogMock);

        verify(mKeyChainMock).choosePrivateKeyAlias();
        verifyNoMoreInteractions(mFailureDialogMock);
    }

    @Test
    public void testCertAsyncTaskSuccess() throws Exception {
        byte[] encodedCert = new byte[] {1, 2, 3};
        when(mCertificateMock.getEncoded()).thenReturn(encodedCert);
        when(mKeyChainDelegateMock.getPrivateKey(mContextMock, TEST_ALIAS))
                .thenReturn(mPrivateKeyMock);
        when(mKeyChainDelegateMock.getCertificateChain(mContextMock, TEST_ALIAS))
                .thenReturn(new X509Certificate[] {mCertificateMock});

        runCertAsyncTask();

        verify(mNativesMock)
                .onSystemRequestCompletion(
                        eq(mNativePtrMock), eq(new byte[][] {encodedCert}), eq(mPrivateKeyMock));
        verify(mNativePtrMock).destroy();
    }

    @Test
    public void testCertAsyncTaskPrivateKeyAssertionError() throws Exception {
        when(mKeyChainDelegateMock.getPrivateKey(mContextMock, TEST_ALIAS))
                .thenThrow(new AssertionError("binding to KeyChainService timeout"));

        runCertAsyncTask();

        verify(mKeyChainDelegateMock, never()).getCertificateChain(any(), any());
        verify(mNativesMock).onSystemRequestCompletion(mNativePtrMock, null, null);
        verify(mNativePtrMock).destroy();
    }

    @Test
    public void testCertAsyncTaskPrivateKeyIllegalStateException() throws Exception {
        when(mKeyChainDelegateMock.getPrivateKey(mContextMock, TEST_ALIAS))
                .thenThrow(new IllegalStateException("Could not connect to Keystore service"));

        runCertAsyncTask();

        verify(mKeyChainDelegateMock, never()).getCertificateChain(any(), any());
        verify(mNativesMock).onSystemRequestCompletion(mNativePtrMock, null, null);
        verify(mNativePtrMock).destroy();
    }

    @Test
    public void testCertAsyncTaskCertificateChainAssertionError() throws Exception {
        when(mKeyChainDelegateMock.getPrivateKey(mContextMock, TEST_ALIAS))
                .thenReturn(mPrivateKeyMock);
        when(mKeyChainDelegateMock.getCertificateChain(mContextMock, TEST_ALIAS))
                .thenThrow(new AssertionError("binding to KeyChainService timeout"));

        runCertAsyncTask();

        verify(mNativesMock).onSystemRequestCompletion(mNativePtrMock, null, null);
        verify(mNativePtrMock).destroy();
    }

    @Test
    public void testCertAsyncTaskPrivateKeyExceptionShortCircuits() throws Exception {
        when(mKeyChainDelegateMock.getPrivateKey(mContextMock, TEST_ALIAS))
                .thenThrow(new KeyChainException("keychain error"));

        runCertAsyncTask();

        verify(mKeyChainDelegateMock, never()).getCertificateChain(any(), any());
        verify(mNativesMock).onSystemRequestCompletion(mNativePtrMock, null, null);
        verify(mNativePtrMock).destroy();
    }
}
