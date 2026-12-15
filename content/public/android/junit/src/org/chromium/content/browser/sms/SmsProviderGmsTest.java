// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.content.browser.sms;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.isNull;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.when;

import android.app.Application;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;

import com.google.android.gms.auth.api.phone.SmsRetriever;
import com.google.android.gms.common.api.CommonStatusCodes;
import com.google.android.gms.common.api.ResolvableApiException;
import com.google.android.gms.common.api.Status;
import com.google.android.gms.tasks.Tasks;

import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentMatchers;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.Shadows;

import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.build.annotations.Nullable;
import org.chromium.ui.base.WindowAndroid;

import java.lang.ref.WeakReference;

/** Unit tests for SmsProviderGms. */
@RunWith(BaseRobolectricTestRunner.class)
public class SmsProviderGmsTest {
    @Rule public final MockitoRule mMockitoRule = MockitoJUnit.rule();
    @Mock private WindowAndroid mWindowAndroid;
    @Mock private SmsUserConsentReceiver mUserConsentReceiver;
    @Mock private SmsVerificationReceiver mVerificationReceiver;
    @Mock private Wrappers.SmsRetrieverClientWrapper mClient;
    @Mock private SmsProviderGms.Natives mSmsProviderGmsJni;
    private Context mContext;
    private SmsProviderGms mProvider;

    @Before
    public void setUp() {
        mContext = RuntimeEnvironment.getApplication();

        when(mWindowAndroid.getContext()).thenReturn(new WeakReference<Context>(mContext));
    }

    private void createSmsProviderGms(@GmsBackend int backend) {
        mProvider =
                new SmsProviderGms(
                        /* smsProviderGmsAndroid= */ 0,
                        backend,
                        /* isVerificationBackendAvailable= */ true);
        mProvider.setUserConsentReceiverForTesting(mUserConsentReceiver);
        mProvider.setVerificationReceiverForTesting(mVerificationReceiver);
    }

    @Test
    public void testVerificationReceiverCreationWithUserConsentBackend() {
        SmsProviderGms provider =
                new SmsProviderGms(
                        /* smsProviderGmsAndroid= */ 0,
                        GmsBackend.USER_CONSENT,
                        /* isVerificationBackendAvailable= */ true);
        assertNotNull(
                "SmsVerificationReceiver should be created regardless of the backend",
                provider.getVerificationReceiverForTesting());
    }

    @Test
    public void testUserConsentBackendWithLocalRequest() {
        createSmsProviderGms(GmsBackend.USER_CONSENT);
        boolean isLocalRequest = true;
        mProvider.listen(mWindowAndroid, isLocalRequest);
        Mockito.verify(mProvider.getUserConsentReceiverForTesting(), times(1))
                .listen(mWindowAndroid);
        Mockito.verify(mProvider.getVerificationReceiverForTesting(), times(0))
                .listen(anyBoolean());
    }

    @Test
    public void testUserConsentBackendWithRemoteRequest() {
        createSmsProviderGms(GmsBackend.USER_CONSENT);
        boolean isLocalRequest = false;
        mProvider.listen(mWindowAndroid, isLocalRequest);
        Mockito.verify(mProvider.getUserConsentReceiverForTesting(), times(0)).listen(any());
        Mockito.verify(mProvider.getVerificationReceiverForTesting(), times(1))
                .listen(isLocalRequest);
    }

    @Test
    public void testVerificationBackendWithLocalRequest() {
        createSmsProviderGms(GmsBackend.VERIFICATION);
        boolean isLocalRequest = true;
        mProvider.listen(mWindowAndroid, isLocalRequest);
        Mockito.verify(mProvider.getUserConsentReceiverForTesting(), times(0)).listen(any());
        Mockito.verify(mProvider.getVerificationReceiverForTesting(), times(1))
                .listen(isLocalRequest);
    }

    @Test
    public void testVerificationBackendWithRemoteRequest() {
        createSmsProviderGms(GmsBackend.VERIFICATION);
        boolean isLocalRequest = false;
        mProvider.listen(mWindowAndroid, isLocalRequest);
        Mockito.verify(mProvider.getUserConsentReceiverForTesting(), times(0)).listen(any());
        Mockito.verify(mProvider.getVerificationReceiverForTesting(), times(1))
                .listen(isLocalRequest);
    }

    @Test
    public void testAutoBackendWithLocalRequest() {
        createSmsProviderGms(GmsBackend.AUTO);
        boolean isLocalRequest = true;
        mProvider.listen(mWindowAndroid, isLocalRequest);
        Mockito.verify(mProvider.getUserConsentReceiverForTesting(), times(1))
                .listen(mWindowAndroid);
        Mockito.verify(mProvider.getVerificationReceiverForTesting(), times(1))
                .listen(isLocalRequest);
    }

    @Test
    public void testAutoBackendWithRemoteRequest() {
        createSmsProviderGms(GmsBackend.AUTO);
        boolean isLocalRequest = false;
        mProvider.listen(mWindowAndroid, isLocalRequest);
        Mockito.verify(mProvider.getUserConsentReceiverForTesting(), times(0)).listen(any());
        Mockito.verify(mProvider.getVerificationReceiverForTesting(), times(1))
                .listen(isLocalRequest);
    }

    @Test
    public void testDestroyUserConsentReceiverWithLocalRequest() {
        createSmsProviderGms(GmsBackend.AUTO);
        boolean isLocalRequest = true;
        mProvider.verificationReceiverSucceeded(isLocalRequest);
        Mockito.verify(mProvider.getUserConsentReceiverForTesting(), times(1)).destroy();
    }

    @Test
    public void testNotDestroyUserConsentReceiverWithRemoteRequest() {
        createSmsProviderGms(GmsBackend.AUTO);
        boolean isLocalRequest = false;
        mProvider.verificationReceiverSucceeded(isLocalRequest);
        Mockito.verify(mProvider.getUserConsentReceiverForTesting(), times(0)).destroy();
    }

    @Test
    public void testDestroyVerificationReceiverWithLocalRequest() {
        createSmsProviderGms(GmsBackend.AUTO);
        boolean isLocalRequest = true;
        mProvider.verificationReceiverFailed(isLocalRequest);
        Mockito.verify(mProvider.getVerificationReceiverForTesting(), times(1)).destroy();
    }

    @Test
    public void testNotDestroyVerificationReceiverWithRemoteRequest() {
        createSmsProviderGms(GmsBackend.AUTO);
        boolean isLocalRequest = false;
        mProvider.verificationReceiverFailed(isLocalRequest);
        Mockito.verify(mProvider.getVerificationReceiverForTesting(), times(0)).destroy();
    }

    @Test
    public void testUserConsentBackendWithoutWindow() {
        createSmsProviderGms(GmsBackend.USER_CONSENT);
        boolean isLocalRequest = true;
        mProvider.listen(/* window= */ null, isLocalRequest);
        Mockito.verify(mProvider.getUserConsentReceiverForTesting(), times(0)).listen(null);
    }

    @Test
    public void testVerificationBackendWithoutWindow() {
        createSmsProviderGms(GmsBackend.VERIFICATION);
        boolean isLocalRequest = true;
        mProvider.listen(/* window= */ null, isLocalRequest);
        Mockito.verify(mProvider.getVerificationReceiverForTesting(), times(1))
                .listen(isLocalRequest);
    }

    @Test
    public void testAutoBackendWithoutWindow() {
        createSmsProviderGms(GmsBackend.AUTO);
        boolean isLocalRequest = true;
        mProvider.listen(/* window= */ null, isLocalRequest);
        Mockito.verify(mProvider.getUserConsentReceiverForTesting(), times(0)).listen(null);
        Mockito.verify(mProvider.getVerificationReceiverForTesting(), times(1))
                .listen(isLocalRequest);
    }

    private Intent createConsentSuccessIntent(@Nullable Intent consentIntent) {
        Intent intent = new Intent(SmsRetriever.SMS_RETRIEVED_ACTION);
        intent.putExtra(SmsRetriever.EXTRA_STATUS, new Status(CommonStatusCodes.SUCCESS));
        if (consentIntent != null) {
            intent.putExtra(SmsRetriever.EXTRA_CONSENT_INTENT, consentIntent);
        }
        return intent;
    }

    private long countReceiverRegistrations(BroadcastReceiver receiver) {
        return Shadows.shadowOf((Application) mContext).getRegisteredReceivers().stream()
                .filter(wrapper -> wrapper.broadcastReceiver == receiver)
                .count();
    }

    private boolean isReceiverRegistered(BroadcastReceiver receiver) {
        return countReceiverRegistrations(receiver) > 0;
    }

    private SmsProviderGms createProviderWithRealUserConsentReceiver(
            boolean isVerificationBackendAvailable) {
        SmsProviderGms provider =
                new SmsProviderGms(
                        /* smsProviderGmsAndroid= */ 0,
                        GmsBackend.USER_CONSENT,
                        isVerificationBackendAvailable);
        provider.setClientForTesting(mClient);
        if (isVerificationBackendAvailable) {
            SmsVerificationReceiver verificationReceiver =
                    provider.getVerificationReceiverForTesting();
            if (verificationReceiver != null) {
                verificationReceiver.destroy();
            }
            provider.setVerificationReceiverForTesting(mVerificationReceiver);
        }
        return provider;
    }

    @Test
    public void testUserConsentReceiverNotRegisteredBeforeListen() {
        SmsProviderGms provider =
                createProviderWithRealUserConsentReceiver(
                        /* isVerificationBackendAvailable= */ false);

        SmsUserConsentReceiver receiver = provider.getUserConsentReceiverForTesting();
        assertNotNull(receiver);
        assertFalse(isReceiverRegistered(receiver));

        // Must not crash when a broadcast arrives before listen() (previously failed assert
        // mProvider.getWindow() != null).
        receiver.onReceive(mContext, createConsentSuccessIntent(new Intent("test.consent")));

        receiver.destroy();
    }

    @Test
    public void testUserConsentReceiverListenAfterDestroyIsNoOp() {
        when(mClient.startSmsUserConsent(any())).thenReturn(Tasks.forResult(null));

        SmsProviderGms provider =
                createProviderWithRealUserConsentReceiver(
                        /* isVerificationBackendAvailable= */ false);

        SmsUserConsentReceiver receiver = provider.getUserConsentReceiverForTesting();
        assertNotNull(receiver);

        provider.listen(mWindowAndroid, /* isLocalRequest= */ true);
        assertTrue(isReceiverRegistered(receiver));

        receiver.destroy();
        assertFalse(isReceiverRegistered(receiver));

        provider.listen(mWindowAndroid, /* isLocalRequest= */ true);
        assertFalse(isReceiverRegistered(receiver));
        Mockito.verify(mClient, times(1)).startSmsUserConsent(any());
    }

    @Test
    public void testUserConsentReceiverPreservesWindowAcrossNullListen() {
        when(mClient.startSmsUserConsent(any())).thenReturn(Tasks.forResult(null));

        SmsProviderGms provider =
                createProviderWithRealUserConsentReceiver(
                        /* isVerificationBackendAvailable= */ true);

        SmsUserConsentReceiver receiver = provider.getUserConsentReceiverForTesting();
        assertNotNull(receiver);

        WindowAndroid secondWindow = Mockito.mock(WindowAndroid.class);
        provider.listen(mWindowAndroid, /* isLocalRequest= */ true);
        provider.listen(secondWindow, /* isLocalRequest= */ true);
        assertEquals(1, countReceiverRegistrations(receiver));

        provider.listen(/* window= */ null, /* isLocalRequest= */ false);
        provider.listen(/* window= */ null, /* isLocalRequest= */ true);
        // SmsProviderGms intentionally clears its shared mWindow on null/remote listens so
        // SmsVerificationReceiver does not reuse a stale window; SmsUserConsentReceiver keeps its
        // own.
        assertNull(provider.getWindow());

        Intent consentIntent = new Intent("test.consent");
        receiver.onReceive(mContext, createConsentSuccessIntent(consentIntent));
        Mockito.verify(secondWindow, times(1)).showIntent(eq(consentIntent), any(), isNull());
        Mockito.verify(mWindowAndroid, times(0))
                .showIntent(ArgumentMatchers.<Intent>any(), any(), any());

        receiver.destroy();
    }

    @Test
    public void testUserConsentReceiverIgnoresMissingConsentIntentAndDestroyedWindow() {
        when(mClient.startSmsUserConsent(any())).thenReturn(Tasks.forResult(null));

        SmsProviderGms provider =
                createProviderWithRealUserConsentReceiver(
                        /* isVerificationBackendAvailable= */ false);

        SmsUserConsentReceiver receiver = provider.getUserConsentReceiverForTesting();
        assertNotNull(receiver);

        provider.listen(mWindowAndroid, /* isLocalRequest= */ true);

        receiver.onReceive(mContext, createConsentSuccessIntent(/* consentIntent= */ null));
        Mockito.verify(mWindowAndroid, times(0))
                .showIntent(ArgumentMatchers.<Intent>any(), any(), any());

        when(mWindowAndroid.isDestroyed()).thenReturn(true);
        receiver.onReceive(mContext, createConsentSuccessIntent(new Intent("test.consent")));
        Mockito.verify(mWindowAndroid, times(0))
                .showIntent(ArgumentMatchers.<Intent>any(), any(), any());

        receiver.destroy();
        assertFalse(isReceiverRegistered(receiver));
    }

    @Test
    public void testVerificationReceiverCancelsRemoteResolutionAfterLocalListen() {
        SmsProviderGmsJni.setInstanceForTesting(mSmsProviderGmsJni);
        when(mClient.startSmsUserConsent(any())).thenReturn(Tasks.forResult(null));
        when(mClient.startSmsCodeBrowserRetriever()).thenReturn(Tasks.forResult(null));

        SmsProviderGms provider =
                new SmsProviderGms(
                        /* smsProviderGmsAndroid= */ 0,
                        GmsBackend.USER_CONSENT,
                        /* isVerificationBackendAvailable= */ true);
        provider.setClientForTesting(mClient);

        SmsVerificationReceiver verificationReceiver = provider.getVerificationReceiverForTesting();
        assertNotNull(verificationReceiver);

        provider.listen(mWindowAndroid, /* isLocalRequest= */ true);
        provider.listen(/* window= */ null, /* isLocalRequest= */ false);

        PendingIntent resolutionIntent =
                PendingIntent.getActivity(
                        mContext, /* requestCode= */ 0, new Intent(), PendingIntent.FLAG_IMMUTABLE);
        ResolvableApiException exception =
                new ResolvableApiException(
                        new Status(
                                CommonStatusCodes.RESOLUTION_REQUIRED,
                                /* statusMessage= */ null,
                                resolutionIntent));

        verificationReceiver.onRetrieverTaskFailure(/* isLocalRequest= */ false, exception);
        Mockito.verify(mWindowAndroid, times(0))
                .showIntent(ArgumentMatchers.<PendingIntent>any(), any(), any());
        Mockito.verify(mSmsProviderGmsJni, times(1)).onCancel(/* nativeSmsProviderGms= */ 0);

        verificationReceiver.destroy();
        SmsUserConsentReceiver userConsentReceiver = provider.getUserConsentReceiverForTesting();
        if (userConsentReceiver != null) {
            userConsentReceiver.destroy();
        }
    }
}
