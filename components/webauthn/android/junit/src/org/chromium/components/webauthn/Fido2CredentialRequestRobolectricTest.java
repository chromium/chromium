// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.webauthn;

import static com.google.common.truth.Truth.assertThat;

import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyBoolean;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.anyLong;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.ArgumentMatchers.notNull;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.doReturn;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.verifyNoInteractions;
import static org.mockito.Mockito.verifyNoMoreInteractions;
import static org.robolectric.Shadows.shadowOf;

import static org.chromium.blink.mojom.AuthenticatorConstants.MAX_LARGE_BLOB_WRITE_SIZE;

import android.app.Activity;
import android.app.Application;
import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.credentials.CredentialManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.ResultReceiver;
import android.util.Pair;

import androidx.test.core.app.ApplicationProvider;

import com.google.android.gms.tasks.OnFailureListener;
import com.google.android.gms.tasks.OnSuccessListener;
import com.google.common.collect.ImmutableList;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Mock;
import org.mockito.Mockito;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.annotation.Config;
import org.robolectric.shadow.api.Shadow;
import org.robolectric.shadows.ShadowApplication;
import org.robolectric.shadows.ShadowLooper;

import org.chromium.base.Callback;
import org.chromium.base.TriState;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.blink.mojom.AuthenticatorStatus;
import org.chromium.blink.mojom.GetAssertionResponse;
import org.chromium.blink.mojom.GetCredentialOptions;
import org.chromium.blink.mojom.GetCredentialResponse;
import org.chromium.blink.mojom.Mediation;
import org.chromium.blink.mojom.PaymentOptions;
import org.chromium.blink.mojom.PublicKeyCredentialCreationOptions;
import org.chromium.blink.mojom.PublicKeyCredentialDescriptor;
import org.chromium.blink.mojom.PublicKeyCredentialReportOptions;
import org.chromium.blink.mojom.PublicKeyCredentialRequestOptions;
import org.chromium.blink.mojom.ResidentKeyRequirement;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.webauthn.AndroidApiCallMetrics.ApiCallEvent;
import org.chromium.components.webauthn.Fido2CredentialRequest.Fido2ApiRequestType;
import org.chromium.components.webauthn.cred_man.CredManHelper;
import org.chromium.components.webauthn.cred_man.CredManSupportProvider;
import org.chromium.components.webauthn.cred_man.ShadowCredentialManager;
import org.chromium.content_public.browser.LifecycleState;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.RenderFrameHost.WebAuthSecurityChecksResults;
import org.chromium.content_public.browser.WebContents;
import org.chromium.net.GURLUtils;
import org.chromium.net.GURLUtilsJni;
import org.chromium.ui.test.util.MockitoHelper;
import org.chromium.ui.util.RunnableTimer;
import org.chromium.url.GURL;
import org.chromium.url.Origin;

import java.security.NoSuchAlgorithmException;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.atomic.AtomicReference;

@RunWith(BaseRobolectricTestRunner.class)
@Config(shadows = {ShadowCredentialManager.class})
@DisableFeatures({WebauthnFeatures.WEBAUTHN_ANDROID_CRED_MAN_FOR_DEV})
public class Fido2CredentialRequestRobolectricTest {
    private static final String REGISTER_INTENT_HISTOGRAM =
            "WebAuthentication.Android.GmsCoreApiCall.RegisterPendingIntent";
    private static final String SIGN_INTENT_HISTOGRAM =
            "WebAuthentication.Android.GmsCoreApiCall.SignPendingIntent";
    private static final String HYBRID_SIGN_INTENT_HISTOGRAM =
            "WebAuthentication.Android.GmsCoreApiCall.HybridSignPendingIntent";
    private static final String TEST_CHANNEL_EXTRA = "stable";
    private static final Boolean TEST_INCOGNITO_EXTRA = true;
    private static final String TEST_CLIENT_DATA_JSON = "{ClientDataJSON}";
    private static final int UNHANDLED_ERROR = -1;

    private Fido2CredentialRequest mRequest;
    private PublicKeyCredentialCreationOptions mCreationOptions;
    private GetCredentialOptions mRequestOptions;
    private Fido2ApiTestHelper.AuthenticatorCallback mCallback;
    private Origin mOrigin;
    private Bundle mBrowserOptions;
    private FakeFido2ApiCallHelper mFido2ApiCallHelper;

    @Mock private RenderFrameHost mFrameHost;
    @Mock private WebauthnRequestCallback mRequestCallbackMock;
    @Mock GURLUtils.Natives mGURLUtilsJniMock;
    @Mock WebauthnBrowserBridge mBrowserBridgeMock;
    @Mock CredManHelper mCredManHelperMock;
    @Mock Barrier mBarrierMock;
    @Mock WebauthnModeProvider mModeProviderMock;
    @Mock AuthenticationContextProvider mAuthenticationContextProviderMock;
    @Mock GmsCoreGetCredentialsHelper mGmsCoreGetCredentialsHelperMock;
    private Activity mActivity;
    private WebauthnRequestCallback mRequestCallbackForTesting;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    @Before
    public void setUp() throws Exception {
        ((ShadowApplication) shadowOf((Application) ApplicationProvider.getApplicationContext()))
                .setSystemService(
                        Context.CREDENTIAL_SERVICE, Shadow.newInstanceOf(CredentialManager.class));

        GURL gurl =
                new GURL(
                        "https://subdomain.example.test:443/content/test/data/android/authenticator.html");
        mOrigin = Origin.create(gurl);

        mBrowserOptions = new Bundle();
        mBrowserOptions.putString("com.android.chrome.CHANNEL", TEST_CHANNEL_EXTRA);
        mBrowserOptions.putBoolean("com.android.chrome.INCOGNITO", TEST_INCOGNITO_EXTRA);

        GURLUtilsJni.setInstanceForTesting(mGURLUtilsJniMock);
        Mockito.when(mGURLUtilsJniMock.getOrigin(any(String.class)))
                .thenReturn("https://subdomain.example.test:443");

        mFido2ApiCallHelper = new FakeFido2ApiCallHelper();
        mFido2ApiCallHelper.setArePlayServicesAvailable(true);
        Fido2ApiCallHelper.overrideInstanceForTesting(mFido2ApiCallHelper);
        GmsCoreGetCredentialsHelper.overrideInstanceForTesting(mGmsCoreGetCredentialsHelperMock);

        mCreationOptions = Fido2ApiTestHelper.createDefaultMakeCredentialOptions();
        // Set rk=required and empty allowlist on the assumption that most test cases care about
        // exercising the passkeys case.
        mCreationOptions.authenticatorSelection.residentKey = ResidentKeyRequirement.REQUIRED;
        mRequestOptions = new GetCredentialOptions();
        mRequestOptions.publicKey = Fido2ApiTestHelper.createDefaultGetAssertionOptions();
        mRequestOptions.publicKey.allowCredentials = new PublicKeyCredentialDescriptor[0];
        WebauthnModeProvider.setInstanceForTesting(mModeProviderMock);
        Mockito.when(mModeProviderMock.getWebauthnMode(any())).thenReturn(WebauthnMode.CHROME);
        Mockito.when(mModeProviderMock.getGlobalWebauthnMode()).thenReturn(WebauthnMode.CHROME);
        Mockito.when(mAuthenticationContextProviderMock.getIntentSender()).thenReturn(null);
        mActivity = Robolectric.buildActivity(Activity.class).get();
        Mockito.when(mAuthenticationContextProviderMock.getContext()).thenReturn(mActivity);
        Mockito.when(mAuthenticationContextProviderMock.getRenderFrameHost())
                .thenReturn(mFrameHost);
        mRequest = new Fido2CredentialRequest(mAuthenticationContextProviderMock);

        Fido2ApiTestHelper.mockFido2CredentialRequestJni();
        Fido2ApiTestHelper.mockClientDataJson(TEST_CLIENT_DATA_JSON);

        mCallback = Fido2ApiTestHelper.getAuthenticatorCallback();

        Mockito.when(mFrameHost.getLastCommittedURL()).thenReturn(gurl);
        Mockito.when(mFrameHost.getLastCommittedOrigin()).thenReturn(mOrigin);
        Mockito.when(mFrameHost.getLifecycleState()).thenReturn(LifecycleState.ACTIVE);
        Mockito.when(mFrameHost.isOutermostMainFrame()).thenReturn(true);
        Mockito.when(mBrowserBridgeMock.isPasswordFillingEnabled(any())).thenReturn(true);
        Mockito.doAnswer(
                        (invocation) -> {
                            Callback<WebAuthSecurityChecksResults> cb = invocation.getArgument(5);
                            cb.onResult(
                                    new WebAuthSecurityChecksResults(
                                            AuthenticatorStatus.SUCCESS, false));
                            return null;
                        })
                .when(mFrameHost)
                .performMakeCredentialWebAuthSecurityChecks(
                        any(String.class),
                        any(Origin.class),
                        anyBoolean(),
                        Mockito.nullable(Origin.class),
                        Mockito.nullable(String.class),
                        MockitoHelper.anyCallback());
        Mockito.doAnswer(
                        (invocation) -> {
                            Callback<WebAuthSecurityChecksResults> cb = invocation.getArgument(5);
                            cb.onResult(
                                    new WebAuthSecurityChecksResults(
                                            AuthenticatorStatus.SUCCESS, false));
                            return null;
                        })
                .when(mFrameHost)
                .performGetAssertionWebAuthSecurityChecks(
                        any(String.class),
                        any(Origin.class),
                        anyBoolean(),
                        Mockito.nullable(Origin.class),
                        Mockito.nullable(String.class),
                        MockitoHelper.anyCallback());

        CredManSupportProvider.setupForTesting(
                /* overrideAndroidVersion= */ Build.VERSION_CODES.UPSIDE_DOWN_CAKE,
                /* overrideForcesGpm= */ TriState.TRUE);
        mRequest.overrideBrowserBridgeForTesting(mBrowserBridgeMock);
        Mockito.when(mBrowserBridgeMock.isInitialized()).thenReturn(true);
        mRequest.setCredManHelperForTesting(mCredManHelperMock);
        mRequest.setBarrierForTesting(mBarrierMock);
        doAnswer(
                        invocation -> {
                            if (mRequestCallbackForTesting != null) {
                                int status = AuthenticatorStatus.NOT_ALLOWED_ERROR;
                                if (mRequestCallbackForTesting.getCallbackType()
                                        == WebauthnRequestCallback.CallbackType.GET_CREDENTIAL) {
                                    mRequestCallbackForTesting.onComplete(
                                            WebauthnRequestResponse.forFailedGetCredential(
                                                    status, new RequestMetrics.Builder().build()));
                                } else if (mRequestCallbackForTesting.getCallbackType()
                                        == WebauthnRequestCallback.CallbackType.MAKE_CREDENTIAL) {
                                    mRequestCallbackForTesting.onComplete(
                                            WebauthnRequestResponse.forFailedMakeCredential(
                                                    status, new RequestMetrics.Builder().build()));
                                } else {
                                    mRequestCallbackForTesting.onComplete(
                                            WebauthnRequestResponse.forReport(status));
                                }
                            }
                            return null;
                        })
                .when(mBarrierMock)
                .onFido2ApiCancelled();
        doAnswer(
                        invocation -> {
                            if (mRequestCallbackForTesting != null) {
                                int status = invocation.getArgument(0);
                                if (mRequestCallbackForTesting.getCallbackType()
                                        == WebauthnRequestCallback.CallbackType.GET_CREDENTIAL) {
                                    mRequestCallbackForTesting.onComplete(
                                            WebauthnRequestResponse.forFailedGetCredential(
                                                    status, new RequestMetrics.Builder().build()));
                                } else if (mRequestCallbackForTesting.getCallbackType()
                                        == WebauthnRequestCallback.CallbackType.MAKE_CREDENTIAL) {
                                    mRequestCallbackForTesting.onComplete(
                                            WebauthnRequestResponse.forFailedMakeCredential(
                                                    status, new RequestMetrics.Builder().build()));
                                } else {
                                    mRequestCallbackForTesting.onComplete(
                                            WebauthnRequestResponse.forReport(status));
                                }
                            }
                            return null;
                        })
                .when(mBarrierMock)
                .onFido2ApiCancelled(anyInt());
        GmsCoreUtils.setGmsCoreVersionForTesting(2024000000);
    }

    @After
    public void tearDown() {
        WebauthnModeProvider.setInstanceForTesting(null);
        GmsCoreUtils.setGmsCoreVersionForTesting(0);
    }

    @Test
    public void testMakeCredential() {
        handleMakeCredentialRequest(/* browserOptions= */ null);

        verify(mCredManHelperMock, times(1)).startMakeRequest(any(), any(), any(), any());
    }

    @Test
    public void testMakeCredential_rkDiscouraged_goesToPlayServices() {
        mCreationOptions.authenticatorSelection.residentKey = ResidentKeyRequirement.DISCOURAGED;

        handleMakeCredentialRequest(mBrowserOptions);

        assertThat(mFido2ApiCallHelper.mMakeCredentialCalled).isTrue();
        assertThat(mFido2ApiCallHelper.getChannelExtraOrNull()).isEqualTo(TEST_CHANNEL_EXTRA);
        assertThat(mFido2ApiCallHelper.getIncognitoExtraOrNull()).isTrue();
        verify(mCredManHelperMock, times(0)).startMakeRequest(any(), any(), any(), any());
    }

    @Test
    public void testMakeCredential_paymentsEnabled_goesToPlayServices() {
        mCreationOptions.isPaymentCredentialCreation = true;

        handleMakeCredentialRequest(mBrowserOptions);

        assertThat(mFido2ApiCallHelper.mMakeCredentialCalled).isTrue();
        verifyNoInteractions(mCredManHelperMock);
    }

    @Test
    public void testMakeCredential_webauthnModeAppAndBelowAndroid14_goesToPlayServices() {
        Mockito.when(mModeProviderMock.getWebauthnMode(any())).thenReturn(WebauthnMode.APP);
        Mockito.when(mModeProviderMock.getGlobalWebauthnMode()).thenReturn(WebauthnMode.NONE);
        CredManSupportProvider.setupForTesting(
                /* overrideAndroidVersion= */ Build.VERSION_CODES.TIRAMISU,
                /* overrideForcesGpm= */ TriState.FALSE);

        handleMakeCredentialRequest(mBrowserOptions);

        assertThat(mFido2ApiCallHelper.mMakeCredentialCalled).isTrue();
        verifyNoInteractions(mCredManHelperMock);
    }

    @Test
    public void testMakeCredential_webauthnModeAppAndAboveAndroid14_goesToCredMan() {
        Mockito.when(mModeProviderMock.getWebauthnMode(any())).thenReturn(WebauthnMode.APP);
        Mockito.when(mModeProviderMock.getGlobalWebauthnMode()).thenReturn(WebauthnMode.NONE);

        handleMakeCredentialRequest(mBrowserOptions);

        assertThat(mFido2ApiCallHelper.mMakeCredentialCalled).isFalse();
        verify(mCredManHelperMock)
                .startMakeRequest(
                        any(),
                        any(),
                        /* clientDataJson= */ eq(null),
                        /* clientDataHash= */ eq(null));
    }

    @Test
    public void testConvertError() {
        final String prefix = "[12345] ";
        // Pass null for cases where the error message is not used by the mapping logic,
        // or to verify the null-safety of our error message guards.

        assertThat(Fido2CredentialRequest.convertError(new Pair<>(Fido2Api.SECURITY_ERR, null)))
                .isEqualTo(AuthenticatorStatus.INVALID_DOMAIN);

        assertThat(Fido2CredentialRequest.convertError(new Pair<>(Fido2Api.TIMEOUT_ERR, null)))
                .isEqualTo(AuthenticatorStatus.NOT_ALLOWED_ERROR);

        assertThat(Fido2CredentialRequest.convertError(new Pair<>(Fido2Api.ENCODING_ERR, null)))
                .isEqualTo(AuthenticatorStatus.UNKNOWN_ERROR);

        assertThat(
                        Fido2CredentialRequest.convertError(
                                new Pair<>(
                                        Fido2Api.NOT_ALLOWED_ERR,
                                        prefix
                                                + Fido2CredentialRequest
                                                        .NON_EMPTY_ALLOWLIST_ERROR_MSG)))
                .isEqualTo(AuthenticatorStatus.EMPTY_ALLOW_CREDENTIALS);

        assertThat(
                        Fido2CredentialRequest.convertError(
                                new Pair<>(
                                        Fido2Api.NOT_ALLOWED_ERR,
                                        prefix
                                                + Fido2CredentialRequest
                                                        .NON_VALID_ALLOWED_CREDENTIALS_ERROR_MSG)))
                .isEqualTo(AuthenticatorStatus.EMPTY_ALLOW_CREDENTIALS);

        assertThat(
                        Fido2CredentialRequest.convertError(
                                new Pair<>(
                                        Fido2Api.NOT_ALLOWED_ERR,
                                        prefix + Fido2CredentialRequest.CANCELLED_ERROR_MSG)))
                .isEqualTo(AuthenticatorStatus.NOT_ALLOWED_ERROR);

        assertThat(Fido2CredentialRequest.convertError(new Pair<>(Fido2Api.NOT_ALLOWED_ERR, null)))
                .isEqualTo(AuthenticatorStatus.NOT_ALLOWED_ERROR);

        assertThat(Fido2CredentialRequest.convertError(new Pair<>(Fido2Api.DATA_ERR, null)))
                .isEqualTo(AuthenticatorStatus.ANDROID_NOT_SUPPORTED_ERROR);

        assertThat(
                        Fido2CredentialRequest.convertError(
                                new Pair<>(Fido2Api.NOT_SUPPORTED_ERR, null)))
                .isEqualTo(AuthenticatorStatus.ANDROID_NOT_SUPPORTED_ERROR);

        assertThat(
                        Fido2CredentialRequest.convertError(
                                new Pair<>(
                                        Fido2Api.CONSTRAINT_ERR,
                                        prefix + Fido2CredentialRequest.NO_SCREENLOCK_ERROR_MSG)))
                .isEqualTo(AuthenticatorStatus.USER_VERIFICATION_UNSUPPORTED);

        assertThat(Fido2CredentialRequest.convertError(new Pair<>(Fido2Api.CONSTRAINT_ERR, null)))
                .isEqualTo(AuthenticatorStatus.UNKNOWN_ERROR);

        assertThat(
                        Fido2CredentialRequest.convertError(
                                new Pair<>(
                                        Fido2Api.INVALID_STATE_ERR,
                                        prefix
                                                + Fido2CredentialRequest
                                                        .CREDENTIAL_EXISTS_ERROR_MSG)))
                .isEqualTo(AuthenticatorStatus.CREDENTIAL_EXCLUDED);

        assertThat(
                        Fido2CredentialRequest.convertError(
                                new Pair<>(Fido2Api.INVALID_STATE_ERR, null)))
                .isEqualTo(AuthenticatorStatus.UNKNOWN_ERROR);

        assertThat(
                        Fido2CredentialRequest.convertError(
                                new Pair<>(
                                        Fido2Api.UNKNOWN_ERR,
                                        prefix + Fido2CredentialRequest.LOW_LEVEL_ERROR_MSG)))
                .isEqualTo(AuthenticatorStatus.NOT_ALLOWED_ERROR);

        assertThat(Fido2CredentialRequest.convertError(new Pair<>(Fido2Api.UNKNOWN_ERR, null)))
                .isEqualTo(AuthenticatorStatus.UNKNOWN_ERROR);

        assertThat(Fido2CredentialRequest.convertError(new Pair<>(UNHANDLED_ERROR, null)))
                .isEqualTo(AuthenticatorStatus.UNKNOWN_ERROR);
    }

    @Test
    public void testMakeCredentialOutcomeCodeFromFidoError() {
        final String prefix = "[12345] ";
        // Pass null for cases where the error message is not used by the mapping logic,
        // or to verify the null-safety of our error message guards.

        assertThat(
                        mRequest.makeCredentialOutcomeCodeFromFidoError(
                                new Pair<>(Fido2Api.SECURITY_ERR, null)))
                .isEqualTo(MakeCredentialOutcome.SECURITY_ERROR);

        assertThat(
                        mRequest.makeCredentialOutcomeCodeFromFidoError(
                                new Pair<>(Fido2Api.TIMEOUT_ERR, null)))
                .isEqualTo(MakeCredentialOutcome.UI_TIMEOUT);

        assertThat(
                        mRequest.makeCredentialOutcomeCodeFromFidoError(
                                new Pair<>(
                                        Fido2Api.NOT_ALLOWED_ERR,
                                        prefix
                                                + Fido2CredentialRequest
                                                        .NON_EMPTY_ALLOWLIST_ERROR_MSG)))
                .isEqualTo(MakeCredentialOutcome.RK_NOT_SUPPORTED);

        assertThat(
                        mRequest.makeCredentialOutcomeCodeFromFidoError(
                                new Pair<>(
                                        Fido2Api.NOT_ALLOWED_ERR,
                                        prefix
                                                + Fido2CredentialRequest
                                                        .NON_VALID_ALLOWED_CREDENTIALS_ERROR_MSG)))
                .isEqualTo(MakeCredentialOutcome.RK_NOT_SUPPORTED);

        assertThat(
                        mRequest.makeCredentialOutcomeCodeFromFidoError(
                                new Pair<>(
                                        Fido2Api.NOT_ALLOWED_ERR,
                                        prefix + Fido2CredentialRequest.CANCELLED_ERROR_MSG)))
                .isEqualTo(MakeCredentialOutcome.USER_CANCELLATION);

        assertThat(
                        mRequest.makeCredentialOutcomeCodeFromFidoError(
                                new Pair<>(Fido2Api.NOT_ALLOWED_ERR, null)))
                .isEqualTo(MakeCredentialOutcome.PLATFORM_NOT_ALLOWED);

        assertThat(
                        mRequest.makeCredentialOutcomeCodeFromFidoError(
                                new Pair<>(
                                        Fido2Api.CONSTRAINT_ERR,
                                        prefix + Fido2CredentialRequest.NO_SCREENLOCK_ERROR_MSG)))
                .isEqualTo(MakeCredentialOutcome.UV_NOT_SUPPORTED);

        assertThat(
                        mRequest.makeCredentialOutcomeCodeFromFidoError(
                                new Pair<>(Fido2Api.CONSTRAINT_ERR, null)))
                .isEqualTo(MakeCredentialOutcome.OTHER_FAILURE);

        assertThat(
                        mRequest.makeCredentialOutcomeCodeFromFidoError(
                                new Pair<>(
                                        Fido2Api.INVALID_STATE_ERR,
                                        prefix
                                                + Fido2CredentialRequest
                                                        .CREDENTIAL_EXISTS_ERROR_MSG)))
                .isEqualTo(MakeCredentialOutcome.CREDENTIAL_EXCLUDED);

        assertThat(
                        mRequest.makeCredentialOutcomeCodeFromFidoError(
                                new Pair<>(Fido2Api.INVALID_STATE_ERR, null)))
                .isEqualTo(MakeCredentialOutcome.OTHER_FAILURE);

        assertThat(
                        mRequest.makeCredentialOutcomeCodeFromFidoError(
                                new Pair<>(Fido2Api.UNKNOWN_ERR, null)))
                .isEqualTo(MakeCredentialOutcome.OTHER_FAILURE);
    }

    @Test
    public void testGetCredential_credManEnabledGpmInCredMan_success() {
        setGetCredentialRequestOptions(/* hasAllowList= */ false);
        handleGetCredentialRequest();

        verify(mGmsCoreGetCredentialsHelperMock, never())
                .getCredentials(
                        any(),
                        any(),
                        eq(GmsCoreGetCredentialsHelper.Reason.CHECK_FOR_MATCHING_CREDENTIALS),
                        any(),
                        any());

        String originString = Fido2CredentialRequest.convertOriginToString(mOrigin);
        verify(mCredManHelperMock)
                .startGetRequest(
                        eq(mRequestOptions),
                        eq(originString),
                        eq(TEST_CLIENT_DATA_JSON.getBytes()),
                        /* clientDataHash= */ notNull(),
                        /* ignoreGpm= */ eq(false));

        assertThat(mFido2ApiCallHelper.mPasskeyCacheGetCredentialsCalled).isFalse();
    }

    @Test
    public void testGetCredential_GpmNotInCredMan_callCredManGetCredentialsAndGmsCoreInParallel() {
        setGetCredentialRequestOptions(/* hasAllowList= */ false);
        CredManSupportProvider.setupForTesting(
                /* overrideAndroidVersion= */ Build.VERSION_CODES.UPSIDE_DOWN_CAKE,
                /* overrideForcesGpm= */ TriState.FALSE);

        handleGetCredentialRequest();

        verifyGetCredentialsAndTriggerSuccess(
                GmsCoreGetCredentialsHelper.Reason.GET_ASSERTION_NON_GOOGLE,
                Collections.emptyList());

        runFido2ApiSuccessfulCallback();

        String originString = Fido2CredentialRequest.convertOriginToString(mOrigin);
        verify(mCredManHelperMock)
                .startPrefetchRequest(
                        eq(mRequestOptions),
                        eq(originString),
                        eq(TEST_CLIENT_DATA_JSON.getBytes()),
                        /* clientDataHash= */ any(),
                        /* barrier= */ any(),
                        /* stopImmediateTimer= */ any(),
                        /* ignoreGpm= */ eq(true));
        verify(mBrowserBridgeMock)
                .onCredentialsDetailsListReceived(
                        eq(mFrameHost),
                        eq(Collections.emptyList()),
                        eq(AssertionMediationType.MODAL),
                        any(),
                        any(),
                        any());
        assertThat(mFido2ApiCallHelper.mGetAssertionCalled).isFalse();
    }

    @Test
    public void testGetCredential_hybridCancel_parallelMode_failsRequest() {
        setGetCredentialRequestOptions(/* hasAllowList= */ false);
        CredManSupportProvider.setupForTesting(
                /* overrideAndroidVersion= */ Build.VERSION_CODES.UPSIDE_DOWN_CAKE,
                /* overrideForcesGpm= */ TriState.FALSE);

        handleGetCredentialRequest();

        // Verify parallel execution
        verifyGetCredentialsAndTriggerSuccess(
                GmsCoreGetCredentialsHelper.Reason.GET_ASSERTION_NON_GOOGLE,
                Collections.emptyList());

        runFido2ApiSuccessfulCallback();

        ArgumentCaptor<Runnable> hybridCallbackCaptor = ArgumentCaptor.forClass(Runnable.class);
        verify(mBrowserBridgeMock)
                .onCredentialsDetailsListReceived(
                        eq(mFrameHost),
                        eq(Collections.emptyList()),
                        eq(AssertionMediationType.MODAL),
                        any(),
                        hybridCallbackCaptor.capture(),
                        any());

        // Trigger hybrid
        hybridCallbackCaptor.getValue().run();
        assertThat(mFido2ApiCallHelper.mHybridGetAssertionCalled).isTrue();

        // Simulate Cancel
        mRequest.onResult(
                new Pair<>(Activity.RESULT_CANCELED, null),
                Fido2CredentialRequest.Fido2ApiRequestType.GET_ASSERTION_HYBRID);

        // Should return error
        assertThat(mCallback.getStatus())
                .isEqualTo(Integer.valueOf(AuthenticatorStatus.NOT_ALLOWED_ERROR));
    }

    @Test
    public void testGetCredential_allowListMatchWithExplicitHash_goesToGmsCore() {
        setGetCredentialRequestOptions(/* hasAllowList= */ true);

        handleGetCredentialRequest();

        verifyGetCredentialsAndTriggerSuccess(
                GmsCoreGetCredentialsHelper.Reason.CHECK_FOR_MATCHING_CREDENTIALS,
                ImmutableList.of(createWebauthnCredential()));
        verify(mCredManHelperMock).setNoCredentialsFallback(any());
        verifyNoMoreInteractions(mCredManHelperMock);
        assertThat(mFido2ApiCallHelper.mGetAssertionCalled).isTrue();
    }

    @Test
    public void testGetCredential_NoCredentials_fallbackToPlayServices() {
        setGetCredentialRequestOptions(/* hasAllowList= */ false);
        mFido2ApiCallHelper.mCredentialsError = new IllegalStateException("injected error");

        handleGetCredentialRequest();

        verify(mGmsCoreGetCredentialsHelperMock, never())
                .getCredentials(
                        any(),
                        any(),
                        eq(GmsCoreGetCredentialsHelper.Reason.CHECK_FOR_MATCHING_CREDENTIALS),
                        any(),
                        any());

        ArgumentCaptor<Runnable> setNoCredentialsParamCaptor =
                ArgumentCaptor.forClass(Runnable.class);
        verify(mCredManHelperMock).setNoCredentialsFallback(setNoCredentialsParamCaptor.capture());
        verify(mCredManHelperMock)
                .startGetRequest(any(), any(), any(), any(), /* ignoreGpm= */ eq(false));

        // Now run the no credentials fallback action:
        setNoCredentialsParamCaptor.getValue().run();

        assertThat(mFido2ApiCallHelper.mGetAssertionCalled).isTrue();
        assertThat(mCallback.getStatus())
                .isEqualTo(Integer.valueOf(AuthenticatorStatus.NOT_ALLOWED_ERROR));
        verify(mBrowserBridgeMock, never()).onCredManUiClosed(any(), anyBoolean());
    }

    @Test
    public void testGetCredential_allowListNoMatch_goesToCredMan() {
        setGetCredentialRequestOptions(/* hasAllowList= */ true);
        handleGetCredentialRequest();

        verifyGetCredentialsAndTriggerSuccess(
                GmsCoreGetCredentialsHelper.Reason.CHECK_FOR_MATCHING_CREDENTIALS,
                Collections.emptyList());
        verify(mCredManHelperMock)
                .startGetRequest(any(), any(), any(), any(), /* ignoreGpm= */ eq(false));
        assertThat(mFido2ApiCallHelper.mGetAssertionCalled).isFalse();
    }

    @Test
    public void testGetCredential_allowListEnumerationFails_goesToCredMan() {
        setGetCredentialRequestOptions(/* hasAllowList= */ true);
        handleGetCredentialRequest();

        verifyGetCredentialsAndTriggerFailure(
                GmsCoreGetCredentialsHelper.Reason.CHECK_FOR_MATCHING_CREDENTIALS,
                new IllegalStateException("injected error"));

        verify(mCredManHelperMock)
                .startGetRequest(any(), any(), any(), any(), /* ignoreGpm= */ eq(false));
        verify(mCredManHelperMock).setNoCredentialsFallback(any());
        assertThat(mFido2ApiCallHelper.mGetAssertionCalled).isFalse();
    }

    @Test
    public void testGetCredential_allowListMatch_goesToPlayServices() {
        setGetCredentialRequestOptions(/* hasAllowList= */ true);

        handleGetCredentialRequest();

        verifyGetCredentialsAndTriggerSuccess(
                GmsCoreGetCredentialsHelper.Reason.CHECK_FOR_MATCHING_CREDENTIALS,
                ImmutableList.of(createWebauthnCredential()));
        verify(mCredManHelperMock).setNoCredentialsFallback(any());
        verifyNoMoreInteractions(mCredManHelperMock);
        assertThat(mFido2ApiCallHelper.mGetAssertionCalled).isTrue();
    }

    @Test
    public void testGetCredential_allowListNoMatchAndGpmNotInCredMan_goesToCredMan() {
        CredManSupportProvider.setupForTesting(
                /* overrideAndroidVersion= */ Build.VERSION_CODES.UPSIDE_DOWN_CAKE,
                /* overrideForcesGpm= */ TriState.FALSE);
        setGetCredentialRequestOptions(/* hasAllowList= */ true);

        handleGetCredentialRequest();

        verifyGetCredentialsAndTriggerSuccess(
                GmsCoreGetCredentialsHelper.Reason.CHECK_FOR_MATCHING_CREDENTIALS,
                Collections.emptyList());
        verify(mCredManHelperMock)
                .startGetRequest(any(), any(), any(), any(), /* ignoreGpm= */ eq(true));
        verify(mCredManHelperMock).setNoCredentialsFallback(any());
        assertThat(mFido2ApiCallHelper.mGetAssertionCalled).isFalse();
    }

    @Test
    public void testGetCredential_WebAuthnModeApp_GoesToPlayServices() {
        setGetCredentialRequestOptions(/* hasAllowList= */ false);
        CredManSupportProvider.setupForTesting(
                /* overrideAndroidVersion= */ Build.VERSION_CODES.TIRAMISU,
                /* overrideForcesGpm= */ TriState.FALSE);

        Mockito.when(mModeProviderMock.getWebauthnMode(any())).thenReturn(WebauthnMode.APP);
        Mockito.when(mModeProviderMock.getGlobalWebauthnMode()).thenReturn(WebauthnMode.NONE);

        handleGetCredentialRequest();

        verifyNoInteractions(mCredManHelperMock);
        assertThat(mFido2ApiCallHelper.mGetAssertionCalled).isTrue();
    }

    @Test
    public void testGetCredential_WebAuthnModeApp_failsIfGmscoreNotAvailable() {
        setGetCredentialRequestOptions(/* hasAllowList= */ false);
        CredManSupportProvider.setupForTesting(
                /* overrideAndroidVersion= */ Build.VERSION_CODES.TIRAMISU,
                /* overrideForcesGpm= */ TriState.FALSE);

        Mockito.when(mModeProviderMock.getWebauthnMode(any())).thenReturn(WebauthnMode.APP);
        Mockito.when(mModeProviderMock.getGlobalWebauthnMode()).thenReturn(WebauthnMode.NONE);
        mFido2ApiCallHelper.setArePlayServicesAvailable(false);
        Fido2CredentialRequest request =
                new Fido2CredentialRequest(mAuthenticationContextProviderMock);

        setUpGetCredentialCallback();
        request.handleGetCredentialRequest(mRequestOptions, mOrigin, mOrigin, /* payment= */ null);

        verifyNoInteractions(mCredManHelperMock);
        assertThat(mFido2ApiCallHelper.mGetAssertionCalled).isFalse();
        assertThat(mCallback.getStatus())
                .isEqualTo(Integer.valueOf(AuthenticatorStatus.UNKNOWN_ERROR));
    }

    @Test
    public void testConditionalGetCredential_success() {
        setGetCredentialRequestOptions(/* hasAllowList= */ false);
        mRequestOptions.mediation = Mediation.CONDITIONAL;

        handleGetCredentialRequest();

        String originString = Fido2CredentialRequest.convertOriginToString(mOrigin);
        verify(mCredManHelperMock, times(1))
                .startPrefetchRequest(
                        eq(mRequestOptions),
                        eq(originString),
                        eq(TEST_CLIENT_DATA_JSON.getBytes()),
                        /* clientDataHash= */ notNull(),
                        /* barrier= */ any(),
                        /* stopImmediateTimer= */ any(),
                        /* ignoreGpm= */ eq(false));
        verify(mBrowserBridgeMock, never()).onCredManUiClosed(any(), anyBoolean());
    }

    @Test
    public void testConditionalGetCredential_GpmNotInCredMan_success() {
        setGetCredentialRequestOptions(/* hasAllowList= */ false);
        mRequestOptions.mediation = Mediation.CONDITIONAL;
        CredManSupportProvider.setupForTesting(
                /* overrideAndroidVersion= */ Build.VERSION_CODES.UPSIDE_DOWN_CAKE,
                /* overrideForcesGpm= */ TriState.FALSE);

        handleGetCredentialRequest();

        verifyGetCredentialsAndTriggerSuccess(
                GmsCoreGetCredentialsHelper.Reason.GET_ASSERTION_NON_GOOGLE,
                Collections.emptyList());
        runFido2ApiSuccessfulCallback();

        String originString = Fido2CredentialRequest.convertOriginToString(mOrigin);
        verify(mCredManHelperMock, times(1))
                .startPrefetchRequest(
                        eq(mRequestOptions),
                        eq(originString),
                        eq(TEST_CLIENT_DATA_JSON.getBytes()),
                        /* clientDataHash= */ notNull(),
                        /* barrier= */ any(),
                        /* stopImmediateTimer= */ any(),
                        /* ignoreGpm= */ eq(true));
        verify(mBrowserBridgeMock, times(1))
                .onCredentialsDetailsListReceived(
                        any(), any(), eq(AssertionMediationType.CONDITIONAL), any(), any(), any());
        verify(mBrowserBridgeMock, never()).onCredManUiClosed(any(), anyBoolean());
    }

    @Test
    public void testConditionalGetCredential_webauthnModeNotChrome_notImplemented() {
        setGetCredentialRequestOptions(/* hasAllowList= */ false);
        mRequestOptions.mediation = Mediation.CONDITIONAL;
        Mockito.when(mModeProviderMock.getWebauthnMode(any())).thenReturn(WebauthnMode.APP);
        Mockito.when(mModeProviderMock.getGlobalWebauthnMode()).thenReturn(WebauthnMode.NONE);

        handleGetCredentialRequest();

        assertThat(mCallback.getStatus()).isEqualTo(AuthenticatorStatus.NOT_IMPLEMENTED);
        verifyNoInteractions(mCredManHelperMock);
    }

    @Test
    public void testConditionalGetCredential_RpCancelWhileIdleWithGpmInCredMan_notAllowedError() {
        setGetCredentialRequestOptions(/* hasAllowList= */ false);
        mRequestOptions.mediation = Mediation.CONDITIONAL;

        handleGetCredentialRequest();

        mRequest.cancelGetAssertion();

        // CredManHelper class is responsible to return the status.
        assertThat(mCallback.getStatus()).isEqualTo(null);
        verify(mCredManHelperMock).cancelGetAssertion(AuthenticatorStatus.ABORT_ERROR);
        verify(mBrowserBridgeMock, never()).cleanupRequest(any());
        verify(mBrowserBridgeMock, never()).onCredManUiClosed(any(), anyBoolean());
    }

    @Test
    public void
            testConditionalGetCredential_RpCancelWhileIdleWithGpmNotInCredMan_notAllowedError() {
        setGetCredentialRequestOptions(/* hasAllowList= */ false);
        mRequestOptions.mediation = Mediation.CONDITIONAL;
        CredManSupportProvider.setupForTesting(
                /* overrideAndroidVersion= */ Build.VERSION_CODES.UPSIDE_DOWN_CAKE,
                /* overrideForcesGpm= */ TriState.FALSE);

        handleGetCredentialRequest();

        verifyGetCredentialsAndTriggerSuccess(
                GmsCoreGetCredentialsHelper.Reason.GET_ASSERTION_NON_GOOGLE,
                Collections.emptyList());

        runFido2ApiSuccessfulCallback();

        mRequest.cancelGetAssertion();

        verify(mBarrierMock).onFido2ApiCancelled();
        verify(mCredManHelperMock).cancelGetAssertion(AuthenticatorStatus.ABORT_ERROR);
        verify(mBrowserBridgeMock).cleanupRequest(any());
        verify(mBrowserBridgeMock, never()).onCredManUiClosed(any(), anyBoolean());
    }

    @Test
    public void testConditionalGetCredential_abortedWhileWaitingForRpIdValidation_aborted() {
        setGetCredentialRequestOptions(/* hasAllowList= */ false);
        // Capture the RP ID validation callback and let the request sit
        // waiting for it.
        var rpIdValidationCallback = new AtomicReference<Callback<WebAuthSecurityChecksResults>>();
        Mockito.doAnswer(
                        (invocation) -> {
                            rpIdValidationCallback.set(invocation.getArgument(5));
                            return null;
                        })
                .when(mFrameHost)
                .performGetAssertionWebAuthSecurityChecks(
                        any(String.class),
                        any(Origin.class),
                        anyBoolean(),
                        Mockito.nullable(Origin.class),
                        Mockito.nullable(String.class),
                        MockitoHelper.anyCallback());

        handleGetCredentialRequest();

        // The request should have requested RP ID validation.
        assertThat(rpIdValidationCallback.get()).isNotNull();
        // Aborting the request shouldn't do anything yet because it's waiting
        // for RP ID validation.
        mRequest.cancelGetAssertion();
        assertThat(mCallback.getStatus()).isEqualTo(null);
        // When the RP ID validation completes, the overall request should then
        // be canceled. Any RP ID validation error should be ignored in favour
        // of `ABORT_ERROR`.
        rpIdValidationCallback
                .get()
                .onResult(
                        new WebAuthSecurityChecksResults(
                                AuthenticatorStatus.NOT_ALLOWED_ERROR, false));
        assertThat(mCallback.getStatus()).isEqualTo(AuthenticatorStatus.ABORT_ERROR);
    }

    @Test
    public void testConditionalGetCredential_webauthnModeChrome3pp_goesToCredMan() {
        setGetCredentialRequestOptions(/* hasAllowList= */ false);
        mRequestOptions.mediation = Mediation.CONDITIONAL;
        Mockito.when(mModeProviderMock.getWebauthnMode(any()))
                .thenReturn(WebauthnMode.CHROME_3PP_ENABLED);
        Mockito.when(mModeProviderMock.getGlobalWebauthnMode())
                .thenReturn(WebauthnMode.CHROME_3PP_ENABLED);

        handleGetCredentialRequest();

        assertThat(mCallback.getStatus()).isNull();
        verify(mCredManHelperMock, times(1))
                .startPrefetchRequest(any(), any(), any(), any(), any(), any(), anyBoolean());
    }

    @Test
    public void testGetCredential_webauthnModeChrome3pp_goesToCredMan() {
        setGetCredentialRequestOptions(/* hasAllowList= */ false);
        Mockito.when(mModeProviderMock.getWebauthnMode(any()))
                .thenReturn(WebauthnMode.CHROME_3PP_ENABLED);
        Mockito.when(mModeProviderMock.getGlobalWebauthnMode())
                .thenReturn(WebauthnMode.CHROME_3PP_ENABLED);

        handleGetCredentialRequest();

        verify(mCredManHelperMock, times(1))
                .startGetRequest(any(), any(), any(), any(), anyBoolean());
        assertThat(mFido2ApiCallHelper.mGetAssertionCalled).isFalse();
    }

    @Test
    public void testImmediateGetCredential_success() {
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "WebAuthentication.GetAssertion.Immediate.TimeoutWhileWaitingForUi", false);
        setGetCredentialRequestOptions(/* hasAllowList= */ false);
        mRequestOptions.mediation = Mediation.IMMEDIATE;

        handleGetCredentialRequest();

        String originString = Fido2CredentialRequest.convertOriginToString(mOrigin);
        ArgumentCaptor<Callback<Integer>> stopImmediateTimerCaptor = MockitoHelper.callbackCaptor();
        verify(mCredManHelperMock)
                .startPrefetchRequest(
                        eq(mRequestOptions),
                        eq(originString),
                        eq(TEST_CLIENT_DATA_JSON.getBytes()),
                        /* clientDataHash= */ any(),
                        /* barrier= */ any(),
                        /* stopImmediateTimer= */ stopImmediateTimerCaptor.capture(),
                        /* ignoreGpm= */ eq(false));
        stopImmediateTimerCaptor
                .getValue()
                .onResult(Fido2CredentialRequest.StopImmediateTimerBehavior.RECORD_METRIC);
        watcher.assertExpected();
        verify(mBrowserBridgeMock, never()).onCredManUiClosed(any(), anyBoolean());
    }

    @Test
    public void testImmediateGetCredential_error_doesNotRecordTimeoutHistogram() {
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectNoRecords(
                                "WebAuthentication.GetAssertion.Immediate.TimeoutWhileWaitingForUi")
                        .build();
        setGetCredentialRequestOptions(/* hasAllowList= */ false);
        mRequestOptions.mediation = Mediation.IMMEDIATE;
        RunnableTimer timer = Mockito.mock(RunnableTimer.class);
        mRequest.setImmediateTimerForTesting(timer);

        handleGetCredentialRequest();

        String originString = Fido2CredentialRequest.convertOriginToString(mOrigin);
        ArgumentCaptor<Callback<Integer>> stopImmediateTimerCaptor = MockitoHelper.callbackCaptor();
        verify(mCredManHelperMock)
                .startPrefetchRequest(
                        eq(mRequestOptions),
                        eq(originString),
                        eq(TEST_CLIENT_DATA_JSON.getBytes()),
                        /* clientDataHash= */ any(),
                        /* barrier= */ any(),
                        /* stopImmediateTimer= */ stopImmediateTimerCaptor.capture(),
                        /* ignoreGpm= */ eq(false));
        stopImmediateTimerCaptor
                .getValue()
                .onResult(Fido2CredentialRequest.StopImmediateTimerBehavior.DO_NOT_RECORD_METRIC);
        watcher.assertExpected();
        verify(timer).cancelTimer();
    }

    @Test
    public void testImmediateGetCredential_withAllowList_notAllowed() {
        setGetCredentialRequestOptions(/* hasAllowList= */ true);
        mRequestOptions.mediation = Mediation.IMMEDIATE;

        handleGetCredentialRequest();

        verify(mCredManHelperMock, never())
                .startGetRequest(any(), any(), any(), any(), anyBoolean());
        assertThat(mCallback.getStatus())
                .isEqualTo(Integer.valueOf(AuthenticatorStatus.NOT_ALLOWED_ERROR));
    }

    @Test
    public void testGetCredential_largeBlobWriteAtMaxSize_allowed() {
        setGetCredentialRequestOptions(/* hasAllowList= */ true);
        mRequestOptions.publicKey.extensions.largeBlobWrite = new byte[MAX_LARGE_BLOB_WRITE_SIZE];

        handleGetCredentialRequest();

        verify(mFrameHost)
                .performGetAssertionWebAuthSecurityChecks(
                        any(String.class),
                        any(Origin.class),
                        anyBoolean(),
                        Mockito.nullable(Origin.class),
                        Mockito.nullable(String.class),
                        MockitoHelper.anyCallback());
    }

    @Test
    public void testGetCredential_largeBlobWriteExceedsMaxSize_notAllowed() {
        setGetCredentialRequestOptions(/* hasAllowList= */ true);
        mRequestOptions.publicKey.extensions.largeBlobWrite =
                new byte[MAX_LARGE_BLOB_WRITE_SIZE + 1];

        handleGetCredentialRequest();

        verify(mFrameHost, never())
                .performGetAssertionWebAuthSecurityChecks(
                        any(String.class),
                        any(Origin.class),
                        anyBoolean(),
                        Mockito.nullable(Origin.class),
                        Mockito.nullable(String.class),
                        MockitoHelper.anyCallback());
        assertThat(mCallback.getStatus())
                .isEqualTo(Integer.valueOf(AuthenticatorStatus.NOT_ALLOWED_ERROR));
    }

    @Test
    public void testImmediateGetCredential_timeout_notAllowed() {
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        "WebAuthentication.GetAssertion.Immediate.TimeoutWhileWaitingForUi", true);
        CredManSupportProvider.setupForTesting(
                /* overrideAndroidVersion= */ Build.VERSION_CODES.UPSIDE_DOWN_CAKE,
                /* overrideForcesGpm= */ TriState.FALSE);
        setGetCredentialRequestOptions(/* hasAllowList= */ false);
        mRequestOptions.mediation = Mediation.IMMEDIATE;
        RunnableTimer timer = Mockito.mock(RunnableTimer.class);
        mRequest.setImmediateTimerForTesting(timer);

        doAnswer(
                        answer -> {
                            Runnable runnable = answer.getArgument(1);
                            runnable.run();
                            return null;
                        })
                .when(timer)
                .startTimer(anyLong(), any(Runnable.class));

        handleGetCredentialRequest();

        watcher.assertExpected();
        verify(mBarrierMock).onFido2ApiCancelled(eq(AuthenticatorStatus.NOT_ALLOWED_ERROR));
    }

    private static GetCredentialOptions createPasswordOnlyImmediateOptions() {
        GetCredentialOptions options = new GetCredentialOptions();
        options.publicKey = null;
        options.password = true;
        options.mediation = Mediation.IMMEDIATE;
        return options;
    }

    private void stubGetAssertionSecurityChecks(@AuthenticatorStatus.EnumType int status) {
        doAnswer(
                        (invocation) -> {
                            Callback<WebAuthSecurityChecksResults> cb = invocation.getArgument(5);
                            cb.onResult(new WebAuthSecurityChecksResults(status, false));
                            return null;
                        })
                .when(mFrameHost)
                .performGetAssertionWebAuthSecurityChecks(
                        any(String.class),
                        any(Origin.class),
                        anyBoolean(),
                        Mockito.nullable(Origin.class),
                        Mockito.nullable(String.class),
                        MockitoHelper.anyCallback());
    }

    @Test
    public void testImmediateGetCredential_passwordOnly_subframe_fails() {
        GetCredentialOptions options = createPasswordOnlyImmediateOptions();

        RenderFrameHost subframe = Mockito.mock(RenderFrameHost.class);
        doReturn(subframe).when(mAuthenticationContextProviderMock).getRenderFrameHost();
        doReturn(mFrameHost).when(subframe).getMainFrame();
        doReturn(false).when(subframe).isOutermostMainFrame();

        setUpGetCredentialCallback();
        mRequest.handleGetCredentialRequest(options, mOrigin, mOrigin, /* payment= */ null);

        assertThat(mCallback.getStatus())
                .isEqualTo(Integer.valueOf(AuthenticatorStatus.NOT_ALLOWED_ERROR));
        verify(subframe, never())
                .performGetAssertionWebAuthSecurityChecks(
                        any(), any(), anyBoolean(), any(), any(), any());
    }

    @Test
    public void testImmediateGetCredential_passwordOnly_fencedFrame_fails() {
        GetCredentialOptions options = createPasswordOnlyImmediateOptions();

        // A fenced frame's main frame has getMainFrame() == itself, but isOutermostMainFrame()
        // is false.
        doReturn(mFrameHost).when(mFrameHost).getMainFrame();
        doReturn(false).when(mFrameHost).isOutermostMainFrame();

        setUpGetCredentialCallback();
        mRequest.handleGetCredentialRequest(options, mOrigin, mOrigin, /* payment= */ null);

        assertThat(mCallback.getStatus())
                .isEqualTo(Integer.valueOf(AuthenticatorStatus.NOT_ALLOWED_ERROR));
        verify(mFrameHost, never())
                .performGetAssertionWebAuthSecurityChecks(
                        any(), any(), anyBoolean(), any(), any(), any());
        verifyNoInteractions(mCredManHelperMock);
        verify(mBrowserBridgeMock, never())
                .onCredentialsDetailsListReceived(any(), any(), anyInt(), any(), any(), any());
    }

    @Test
    public void testImmediateGetCredential_passwordOnly_opaqueOrigin_touchToFill_fails() {
        CredManSupportProvider.setupForTesting(
                /* overrideAndroidVersion= */ Build.VERSION_CODES.UPSIDE_DOWN_CAKE,
                /* overrideForcesGpm= */ TriState.FALSE);
        stubGetAssertionSecurityChecks(AuthenticatorStatus.OPAQUE_DOMAIN);

        setUpGetCredentialCallback();
        mRequest.handleGetCredentialRequest(
                createPasswordOnlyImmediateOptions(), mOrigin, mOrigin, /* payment= */ null);

        assertThat(mCallback.getStatus())
                .isEqualTo(Integer.valueOf(AuthenticatorStatus.OPAQUE_DOMAIN));
        verifyNoInteractions(mCredManHelperMock);
        verify(mBrowserBridgeMock, never())
                .onCredentialsDetailsListReceived(any(), any(), anyInt(), any(), any(), any());
    }

    @Test
    public void testImmediateGetCredential_passwordOnly_certificateError_touchToFill_fails() {
        CredManSupportProvider.setupForTesting(
                /* overrideAndroidVersion= */ Build.VERSION_CODES.UPSIDE_DOWN_CAKE,
                /* overrideForcesGpm= */ TriState.FALSE);
        stubGetAssertionSecurityChecks(AuthenticatorStatus.CERTIFICATE_ERROR);

        setUpGetCredentialCallback();
        mRequest.handleGetCredentialRequest(
                createPasswordOnlyImmediateOptions(), mOrigin, mOrigin, /* payment= */ null);

        assertThat(mCallback.getStatus())
                .isEqualTo(Integer.valueOf(AuthenticatorStatus.CERTIFICATE_ERROR));
        verifyNoInteractions(mCredManHelperMock);
        verify(mBrowserBridgeMock, never())
                .onCredentialsDetailsListReceived(any(), any(), anyInt(), any(), any(), any());
    }

    @Test
    public void testImmediateGetCredential_passwordOnly_certificateError_credMan_fails() {
        CredManSupportProvider.setupForTesting(
                /* overrideAndroidVersion= */ Build.VERSION_CODES.UPSIDE_DOWN_CAKE,
                /* overrideForcesGpm= */ TriState.TRUE);
        stubGetAssertionSecurityChecks(AuthenticatorStatus.CERTIFICATE_ERROR);

        setUpGetCredentialCallback();
        mRequest.handleGetCredentialRequest(
                createPasswordOnlyImmediateOptions(), mOrigin, mOrigin, /* payment= */ null);

        assertThat(mCallback.getStatus())
                .isEqualTo(Integer.valueOf(AuthenticatorStatus.CERTIFICATE_ERROR));
        verifyNoInteractions(mCredManHelperMock);
        verify(mBrowserBridgeMock, never())
                .onCredentialsDetailsListReceived(any(), any(), anyInt(), any(), any(), any());
    }

    @Test
    public void testImmediateGetCredential_passwordOnly_certificateError_webView_fails() {
        Mockito.when(mModeProviderMock.getWebauthnMode(any())).thenReturn(WebauthnMode.BROWSER);
        Mockito.when(mModeProviderMock.getGlobalWebauthnMode()).thenReturn(WebauthnMode.NONE);
        CredManSupportProvider.setupForTesting(
                /* overrideAndroidVersion= */ Build.VERSION_CODES.UPSIDE_DOWN_CAKE,
                /* overrideForcesGpm= */ TriState.TRUE);
        stubGetAssertionSecurityChecks(AuthenticatorStatus.CERTIFICATE_ERROR);

        setUpGetCredentialCallback();
        mRequest.handleGetCredentialRequest(
                createPasswordOnlyImmediateOptions(), mOrigin, mOrigin, /* payment= */ null);

        assertThat(mCallback.getStatus())
                .isEqualTo(Integer.valueOf(AuthenticatorStatus.CERTIFICATE_ERROR));
        verifyNoInteractions(mCredManHelperMock);
    }

    @Test
    public void testImmediateGetCredential_passwordOnly_fillingDisabled_touchToFill_fails() {
        CredManSupportProvider.setupForTesting(
                /* overrideAndroidVersion= */ Build.VERSION_CODES.UPSIDE_DOWN_CAKE,
                /* overrideForcesGpm= */ TriState.FALSE);
        Mockito.when(mBrowserBridgeMock.isPasswordFillingEnabled(mFrameHost)).thenReturn(false);

        setUpGetCredentialCallback();
        mRequest.handleGetCredentialRequest(
                createPasswordOnlyImmediateOptions(), mOrigin, mOrigin, /* payment= */ null);

        assertThat(mCallback.getStatus())
                .isEqualTo(Integer.valueOf(AuthenticatorStatus.NOT_ALLOWED_ERROR));
        verifyNoInteractions(mCredManHelperMock);
        verify(mBrowserBridgeMock, never())
                .onCredentialsDetailsListReceived(any(), any(), anyInt(), any(), any(), any());
    }

    @Test
    public void testImmediateGetCredential_passwordOnly_fillingDisabled_credMan_fails() {
        CredManSupportProvider.setupForTesting(
                /* overrideAndroidVersion= */ Build.VERSION_CODES.UPSIDE_DOWN_CAKE,
                /* overrideForcesGpm= */ TriState.TRUE);
        Mockito.when(mBrowserBridgeMock.isPasswordFillingEnabled(mFrameHost)).thenReturn(false);

        setUpGetCredentialCallback();
        mRequest.handleGetCredentialRequest(
                createPasswordOnlyImmediateOptions(), mOrigin, mOrigin, /* payment= */ null);

        assertThat(mCallback.getStatus())
                .isEqualTo(Integer.valueOf(AuthenticatorStatus.NOT_ALLOWED_ERROR));
        verifyNoInteractions(mCredManHelperMock);
    }

    @Test
    public void testImmediateGetCredential_passwordOnly_touchToFill_callsBrowserBridge() {
        CredManSupportProvider.setupForTesting(
                /* overrideAndroidVersion= */ Build.VERSION_CODES.UPSIDE_DOWN_CAKE,
                /* overrideForcesGpm= */ TriState.FALSE);

        setUpGetCredentialCallback();
        mRequest.handleGetCredentialRequest(
                createPasswordOnlyImmediateOptions(), mOrigin, mOrigin, /* payment= */ null);

        verify(mFrameHost)
                .performGetAssertionWebAuthSecurityChecks(
                        eq(mOrigin.getHost()),
                        eq(mOrigin),
                        eq(false),
                        eq(null),
                        eq(null),
                        MockitoHelper.anyCallback());
        verify(mBrowserBridgeMock).isPasswordFillingEnabled(mFrameHost);
        verify(mBrowserBridgeMock)
                .onCredentialsDetailsListReceived(
                        eq(mFrameHost),
                        eq(Collections.emptyList()),
                        eq(AssertionMediationType.IMMEDIATE_WITH_PASSWORDS),
                        any(),
                        eq(null),
                        any());
        verifyNoInteractions(mCredManHelperMock);
    }

    @Test
    public void testImmediateGetCredential_passwordOnly_credMan_callsCredManHelper() {
        CredManSupportProvider.setupForTesting(
                /* overrideAndroidVersion= */ Build.VERSION_CODES.UPSIDE_DOWN_CAKE,
                /* overrideForcesGpm= */ TriState.TRUE);
        GetCredentialOptions options = createPasswordOnlyImmediateOptions();

        setUpGetCredentialCallback();
        mRequest.handleGetCredentialRequest(options, mOrigin, mOrigin, /* payment= */ null);

        String originString = Fido2CredentialRequest.convertOriginToString(mOrigin);
        verify(mFrameHost)
                .performGetAssertionWebAuthSecurityChecks(
                        eq(mOrigin.getHost()),
                        eq(mOrigin),
                        eq(false),
                        eq(null),
                        eq(null),
                        MockitoHelper.anyCallback());
        verify(mBrowserBridgeMock).isPasswordFillingEnabled(mFrameHost);
        verify(mCredManHelperMock)
                .startGetRequest(eq(options), eq(originString), eq(null), eq(null), eq(false));
    }

    @Test
    public void testImmediateGetCredential_passwordOnly_cancelledDuringSecurityChecks() {
        AtomicReference<Callback<WebAuthSecurityChecksResults>> securityCheckCallback =
                new AtomicReference<>();
        doAnswer(
                        (invocation) -> {
                            securityCheckCallback.set(invocation.getArgument(5));
                            return null;
                        })
                .when(mFrameHost)
                .performGetAssertionWebAuthSecurityChecks(
                        any(String.class),
                        any(Origin.class),
                        anyBoolean(),
                        Mockito.nullable(Origin.class),
                        Mockito.nullable(String.class),
                        MockitoHelper.anyCallback());

        setUpGetCredentialCallback();
        mRequest.handleGetCredentialRequest(
                createPasswordOnlyImmediateOptions(), mOrigin, mOrigin, /* payment= */ null);
        mRequest.cancelGetAssertion();
        securityCheckCallback
                .get()
                .onResult(new WebAuthSecurityChecksResults(AuthenticatorStatus.SUCCESS, false));

        assertThat(mCallback.getStatus())
                .isEqualTo(Integer.valueOf(AuthenticatorStatus.ABORT_ERROR));
        verify(mCredManHelperMock, never())
                .startGetRequest(any(), any(), any(), any(), anyBoolean());
        verify(mBrowserBridgeMock, never())
                .onCredentialsDetailsListReceived(any(), any(), anyInt(), any(), any(), any());
    }

    @Test
    public void testGetAssertion_passwordOnlyImmediate_closedDuringSecurityChecks_ignored() {
        CredManSupportProvider.setupForTesting(Build.VERSION_CODES.TIRAMISU, TriState.FALSE);
        AtomicReference<Callback<WebAuthSecurityChecksResults>> securityCheckCallback =
                new AtomicReference<>();
        doAnswer(
                        (invocation) -> {
                            securityCheckCallback.set(invocation.getArgument(5));
                            return null;
                        })
                .when(mFrameHost)
                .performGetAssertionWebAuthSecurityChecks(
                        any(String.class),
                        any(Origin.class),
                        anyBoolean(),
                        Mockito.nullable(Origin.class),
                        Mockito.nullable(String.class),
                        MockitoHelper.anyCallback());

        setUpGetCredentialCallback();
        mRequest.handleGetCredentialRequest(
                createPasswordOnlyImmediateOptions(), mOrigin, mOrigin, /* payment= */ null);
        // Simulate AuthenticatorImpl.close() clearing the request callback before security checks
        // complete.
        doReturn(null).when(mAuthenticationContextProviderMock).getRequestCallback();
        securityCheckCallback
                .get()
                .onResult(new WebAuthSecurityChecksResults(AuthenticatorStatus.SUCCESS, false));

        verify(mBrowserBridgeMock, never()).isPasswordFillingEnabled(any());
        verify(mBrowserBridgeMock, never())
                .onCredentialsDetailsListReceived(any(), any(), anyInt(), any(), any(), any());
        verify(mCredManHelperMock, never())
                .startGetRequest(any(), any(), any(), any(), anyBoolean());
    }

    @Test
    public void testGetAssertion_passwordOnlyImmediate_originMismatch_rejected() {
        CredManSupportProvider.setupForTesting(Build.VERSION_CODES.TIRAMISU, TriState.FALSE);
        Origin otherOrigin = Origin.create(new GURL("https://other.example.test:443/"));
        Mockito.when(mFrameHost.getLastCommittedOrigin()).thenReturn(otherOrigin);

        setUpGetCredentialCallback();
        mRequest.handleGetCredentialRequest(
                createPasswordOnlyImmediateOptions(), mOrigin, mOrigin, /* payment= */ null);

        assertThat(mCallback.getStatus())
                .isEqualTo(Integer.valueOf(AuthenticatorStatus.NOT_ALLOWED_ERROR));
        verify(mBrowserBridgeMock, never()).isPasswordFillingEnabled(any());
        verify(mBrowserBridgeMock, never())
                .onCredentialsDetailsListReceived(any(), any(), anyInt(), any(), any(), any());
        verifyNoInteractions(mCredManHelperMock);
    }

    @Test
    public void testGetAssertion_passwordOnlyImmediate_incognitoTouchToFill_rejected() {
        CredManSupportProvider.setupForTesting(Build.VERSION_CODES.TIRAMISU, TriState.FALSE);
        WebContents webContents = Mockito.mock(WebContents.class);
        Mockito.when(webContents.isIncognito()).thenReturn(true);
        doReturn(webContents).when(mAuthenticationContextProviderMock).getWebContents();

        setUpGetCredentialCallback();
        mRequest.handleGetCredentialRequest(
                createPasswordOnlyImmediateOptions(), mOrigin, mOrigin, /* payment= */ null);

        assertThat(mCallback.getStatus())
                .isEqualTo(Integer.valueOf(AuthenticatorStatus.NOT_ALLOWED_ERROR));
        verify(mBrowserBridgeMock, never()).isPasswordFillingEnabled(any());
        verify(mBrowserBridgeMock, never())
                .onCredentialsDetailsListReceived(any(), any(), anyInt(), any(), any(), any());
        verifyNoInteractions(mCredManHelperMock);
    }

    @Test
    public void testGetAssertion_passwordOnlyImmediate_incognitoCredManOnly_rejected() {
        CredManSupportProvider.setupForTesting(Build.VERSION_CODES.UPSIDE_DOWN_CAKE, TriState.TRUE);
        WebContents webContents = Mockito.mock(WebContents.class);
        Mockito.when(webContents.isIncognito()).thenReturn(true);
        doReturn(webContents).when(mAuthenticationContextProviderMock).getWebContents();

        setUpGetCredentialCallback();
        mRequest.handleGetCredentialRequest(
                createPasswordOnlyImmediateOptions(), mOrigin, mOrigin, /* payment= */ null);

        assertThat(mCallback.getStatus())
                .isEqualTo(Integer.valueOf(AuthenticatorStatus.NOT_ALLOWED_ERROR));
        verify(mBrowserBridgeMock, never()).isPasswordFillingEnabled(any());
        verify(mBrowserBridgeMock, never())
                .onCredentialsDetailsListReceived(any(), any(), anyInt(), any(), any(), any());
        verifyNoInteractions(mCredManHelperMock);
    }

    @Test
    public void testImmediateGetCredential_withPassword_originMismatch_passwordDisabled() {
        setGetCredentialRequestOptions(/* hasAllowList= */ false);
        mRequestOptions.mediation = Mediation.IMMEDIATE;
        mRequestOptions.password = true;
        Origin otherOrigin = Origin.create(new GURL("https://other.example.test:443/"));
        Mockito.when(mFrameHost.getLastCommittedOrigin()).thenReturn(otherOrigin);
        CredManSupportProvider.setupForTesting(Build.VERSION_CODES.UPSIDE_DOWN_CAKE, TriState.TRUE);

        handleGetCredentialRequest();

        ArgumentCaptor<GetCredentialOptions> optionsCaptor =
                ArgumentCaptor.forClass(GetCredentialOptions.class);
        verify(mCredManHelperMock)
                .startPrefetchRequest(
                        optionsCaptor.capture(), any(), any(), any(), any(), any(), anyBoolean());
        assertThat(optionsCaptor.getValue().password).isFalse();
        verify(mBrowserBridgeMock, never()).isPasswordFillingEnabled(any());
    }

    @Test
    public void testGetAssertion_passwordOnlyImmediate_inactiveFrame_rejected() {
        CredManSupportProvider.setupForTesting(Build.VERSION_CODES.TIRAMISU, TriState.FALSE);
        Mockito.when(mFrameHost.getLifecycleState())
                .thenReturn(LifecycleState.IN_BACK_FORWARD_CACHE);

        setUpGetCredentialCallback();
        mRequest.handleGetCredentialRequest(
                createPasswordOnlyImmediateOptions(), mOrigin, mOrigin, /* payment= */ null);

        assertThat(mCallback.getStatus())
                .isEqualTo(Integer.valueOf(AuthenticatorStatus.NOT_ALLOWED_ERROR));
        verify(mBrowserBridgeMock, never()).isPasswordFillingEnabled(any());
        verify(mBrowserBridgeMock, never())
                .onCredentialsDetailsListReceived(any(), any(), anyInt(), any(), any(), any());
        verifyNoInteractions(mCredManHelperMock);
    }

    @Test
    public void testGetAssertion_passwordOnlyImmediate_chrome3pp_dispatchesToCredMan() {
        Mockito.when(mModeProviderMock.getWebauthnMode(any()))
                .thenReturn(WebauthnMode.CHROME_3PP_ENABLED);
        Mockito.when(mModeProviderMock.getGlobalWebauthnMode())
                .thenReturn(WebauthnMode.CHROME_3PP_ENABLED);
        // Simulate ChromePasswordManagerClient being absent in 3P PWM mode.
        Mockito.when(mBrowserBridgeMock.isPasswordFillingEnabled(any())).thenReturn(false);
        CredManSupportProvider.setupForTesting(
                Build.VERSION_CODES.UPSIDE_DOWN_CAKE, TriState.FALSE);
        GetCredentialOptions options = createPasswordOnlyImmediateOptions();

        setUpGetCredentialCallback();
        mRequest.handleGetCredentialRequest(options, mOrigin, mOrigin, /* payment= */ null);

        String originString = Fido2CredentialRequest.convertOriginToString(mOrigin);
        verify(mBrowserBridgeMock, never()).isPasswordFillingEnabled(any());
        verify(mCredManHelperMock)
                .startGetRequest(eq(options), eq(originString), eq(null), eq(null), eq(false));
    }

    @Test
    public void testGetAssertion_passwordOnlyImmediate_chrome3pp_certError_rejected() {
        Mockito.when(mModeProviderMock.getWebauthnMode(any()))
                .thenReturn(WebauthnMode.CHROME_3PP_ENABLED);
        Mockito.when(mModeProviderMock.getGlobalWebauthnMode())
                .thenReturn(WebauthnMode.CHROME_3PP_ENABLED);
        CredManSupportProvider.setupForTesting(
                Build.VERSION_CODES.UPSIDE_DOWN_CAKE, TriState.FALSE);
        stubGetAssertionSecurityChecks(AuthenticatorStatus.CERTIFICATE_ERROR);

        setUpGetCredentialCallback();
        mRequest.handleGetCredentialRequest(
                createPasswordOnlyImmediateOptions(), mOrigin, mOrigin, /* payment= */ null);

        assertThat(mCallback.getStatus())
                .isEqualTo(Integer.valueOf(AuthenticatorStatus.CERTIFICATE_ERROR));
        verify(mBrowserBridgeMock, never()).isPasswordFillingEnabled(any());
        verifyNoInteractions(mCredManHelperMock);
    }

    @Test
    public void testImmediateGetCredential_withPassword_chrome3pp_keepsPassword() {
        setGetCredentialRequestOptions(/* hasAllowList= */ false);
        mRequestOptions.mediation = Mediation.IMMEDIATE;
        mRequestOptions.password = true;
        Mockito.when(mModeProviderMock.getWebauthnMode(any()))
                .thenReturn(WebauthnMode.CHROME_3PP_ENABLED);
        Mockito.when(mModeProviderMock.getGlobalWebauthnMode())
                .thenReturn(WebauthnMode.CHROME_3PP_ENABLED);
        // Simulate ChromePasswordManagerClient being absent in 3P PWM mode.
        Mockito.when(mBrowserBridgeMock.isPasswordFillingEnabled(any())).thenReturn(false);
        CredManSupportProvider.setupForTesting(
                Build.VERSION_CODES.UPSIDE_DOWN_CAKE, TriState.FALSE);

        handleGetCredentialRequest();

        ArgumentCaptor<GetCredentialOptions> optionsCaptor =
                ArgumentCaptor.forClass(GetCredentialOptions.class);
        verify(mCredManHelperMock)
                .startPrefetchRequest(
                        optionsCaptor.capture(), any(), any(), any(), any(), any(), anyBoolean());
        assertThat(optionsCaptor.getValue().password).isTrue();
        verify(mBrowserBridgeMock, never()).isPasswordFillingEnabled(any());
    }

    @Test
    public void testImmediateGetCredential_withPassword_fillingDisabled_passwordDisabled() {
        setGetCredentialRequestOptions(/* hasAllowList= */ false);
        mRequestOptions.mediation = Mediation.IMMEDIATE;
        mRequestOptions.password = true;
        Mockito.when(mBrowserBridgeMock.isPasswordFillingEnabled(mFrameHost)).thenReturn(false);
        CredManSupportProvider.setupForTesting(Build.VERSION_CODES.UPSIDE_DOWN_CAKE, TriState.TRUE);

        handleGetCredentialRequest();

        ArgumentCaptor<GetCredentialOptions> optionsCaptor =
                ArgumentCaptor.forClass(GetCredentialOptions.class);
        verify(mCredManHelperMock)
                .startPrefetchRequest(
                        optionsCaptor.capture(), any(), any(), any(), any(), any(), anyBoolean());
        assertThat(optionsCaptor.getValue().password).isFalse();
    }

    @Test
    public void testImmediateGetCredential_iframeWithPassword_passwordDisabled() {
        setGetCredentialRequestOptions(/* hasAllowList= */ false);
        mRequestOptions.mediation = Mediation.IMMEDIATE;
        mRequestOptions.password = true;

        RenderFrameHost subframe = Mockito.mock(RenderFrameHost.class);

        // `doReturn` overrides the existing stub from setUp.
        doReturn(subframe).when(mAuthenticationContextProviderMock).getRenderFrameHost();
        doReturn(mFrameHost).when(subframe).getMainFrame();

        GURL gurl =
                new GURL(
                        "https://subdomain.example.test:443/content/test/data/android/authenticator.html");
        doReturn(gurl).when(subframe).getLastCommittedURL();
        doReturn(mOrigin).when(subframe).getLastCommittedOrigin();

        doAnswer(
                        (invocation) -> {
                            Callback<WebAuthSecurityChecksResults> cb = invocation.getArgument(5);
                            cb.onResult(
                                    new WebAuthSecurityChecksResults(
                                            AuthenticatorStatus.SUCCESS, false));
                            return null;
                        })
                .when(subframe)
                .performGetAssertionWebAuthSecurityChecks(
                        any(), any(), anyBoolean(), any(), any(), any());

        CredManSupportProvider.setupForTesting(Build.VERSION_CODES.UPSIDE_DOWN_CAKE, TriState.TRUE);

        setUpGetCredentialCallback();
        mRequest.handleGetCredentialRequest(mRequestOptions, mOrigin, mOrigin, /* payment= */ null);

        ArgumentCaptor<GetCredentialOptions> optionsCaptor =
                ArgumentCaptor.forClass(GetCredentialOptions.class);
        verify(mCredManHelperMock)
                .startPrefetchRequest(
                        optionsCaptor.capture(), any(), any(), any(), any(), any(), anyBoolean());

        assertThat(optionsCaptor.getValue().password).isFalse();
    }

    @Test
    public void testImmediateGetCredential_passwordOnly_webauthnModeApp_fails() {
        Mockito.when(mModeProviderMock.getWebauthnMode(any())).thenReturn(WebauthnMode.APP);
        Mockito.when(mModeProviderMock.getGlobalWebauthnMode()).thenReturn(WebauthnMode.NONE);
        CredManSupportProvider.setupForTesting(Build.VERSION_CODES.UPSIDE_DOWN_CAKE, TriState.TRUE);
        // Main frame, so the request is not rejected by the subframe check.
        doReturn(mFrameHost).when(mFrameHost).getMainFrame();
        GetCredentialOptions options = new GetCredentialOptions();
        options.publicKey = null;
        options.password = true;
        options.mediation = Mediation.IMMEDIATE;

        setUpGetCredentialCallback();
        mRequest.handleGetCredentialRequest(options, mOrigin, mOrigin, /* payment= */ null);

        assertThat(mCallback.getStatus())
                .isEqualTo(Integer.valueOf(AuthenticatorStatus.NOT_ALLOWED_ERROR));
        verifyNoInteractions(mCredManHelperMock);
    }

    @Test
    public void testImmediateGetCredential_withPassword_webauthnModeApp_passwordDisabled() {
        setGetCredentialRequestOptions(/* hasAllowList= */ false);
        mRequestOptions.mediation = Mediation.IMMEDIATE;
        mRequestOptions.password = true;
        Mockito.when(mModeProviderMock.getWebauthnMode(any())).thenReturn(WebauthnMode.APP);
        Mockito.when(mModeProviderMock.getGlobalWebauthnMode()).thenReturn(WebauthnMode.NONE);
        CredManSupportProvider.setupForTesting(Build.VERSION_CODES.UPSIDE_DOWN_CAKE, TriState.TRUE);
        // Main frame, so passwords are not dropped by the subframe check.
        doReturn(mFrameHost).when(mFrameHost).getMainFrame();

        handleGetCredentialRequest();

        // The request proceeds for passkeys only.
        ArgumentCaptor<GetCredentialOptions> optionsCaptor =
                ArgumentCaptor.forClass(GetCredentialOptions.class);
        verify(mCredManHelperMock)
                .startGetRequest(optionsCaptor.capture(), any(), any(), any(), anyBoolean());
        assertThat(optionsCaptor.getValue().password).isFalse();
    }

    @Test
    public void testGetAssertionOutcomeCodeFromFidoError() {
        final String prefix = "[12345] ";
        // Pass null for cases where the error message is not used by the mapping logic,
        // or to verify the null-safety of our error message guards.

        assertThat(
                        mRequest.getAssertionOutcomeCodeFromFidoError(
                                new Pair<>(Fido2Api.SECURITY_ERR, null)))
                .isEqualTo(GetAssertionOutcome.SECURITY_ERROR);

        assertThat(
                        mRequest.getAssertionOutcomeCodeFromFidoError(
                                new Pair<>(Fido2Api.TIMEOUT_ERR, null)))
                .isEqualTo(GetAssertionOutcome.UI_TIMEOUT);

        assertThat(
                        mRequest.getAssertionOutcomeCodeFromFidoError(
                                new Pair<>(
                                        Fido2Api.NOT_ALLOWED_ERR,
                                        prefix
                                                + Fido2CredentialRequest
                                                        .NON_EMPTY_ALLOWLIST_ERROR_MSG)))
                .isEqualTo(GetAssertionOutcome.RK_NOT_SUPPORTED);

        assertThat(
                        mRequest.getAssertionOutcomeCodeFromFidoError(
                                new Pair<>(
                                        Fido2Api.NOT_ALLOWED_ERR,
                                        prefix
                                                + Fido2CredentialRequest
                                                        .NON_VALID_ALLOWED_CREDENTIALS_ERROR_MSG)))
                .isEqualTo(GetAssertionOutcome.RK_NOT_SUPPORTED);

        assertThat(
                        mRequest.getAssertionOutcomeCodeFromFidoError(
                                new Pair<>(
                                        Fido2Api.NOT_ALLOWED_ERR,
                                        prefix + Fido2CredentialRequest.CANCELLED_ERROR_MSG)))
                .isEqualTo(GetAssertionOutcome.USER_CANCELLATION);

        assertThat(
                        mRequest.getAssertionOutcomeCodeFromFidoError(
                                new Pair<>(Fido2Api.NOT_ALLOWED_ERR, null)))
                .isEqualTo(GetAssertionOutcome.PLATFORM_NOT_ALLOWED);

        assertThat(
                        mRequest.getAssertionOutcomeCodeFromFidoError(
                                new Pair<>(
                                        Fido2Api.CONSTRAINT_ERR,
                                        prefix + Fido2CredentialRequest.NO_SCREENLOCK_ERROR_MSG)))
                .isEqualTo(GetAssertionOutcome.UV_NOT_SUPPORTED);

        assertThat(
                        mRequest.getAssertionOutcomeCodeFromFidoError(
                                new Pair<>(Fido2Api.CONSTRAINT_ERR, null)))
                .isEqualTo(GetAssertionOutcome.OTHER_FAILURE);

        assertThat(
                        mRequest.getAssertionOutcomeCodeFromFidoError(
                                new Pair<>(
                                        Fido2Api.UNKNOWN_ERR,
                                        prefix + Fido2CredentialRequest.LOW_LEVEL_ERROR_MSG)))
                .isEqualTo(GetAssertionOutcome.CREDENTIAL_NOT_RECOGNIZED);

        assertThat(
                        mRequest.getAssertionOutcomeCodeFromFidoError(
                                new Pair<>(Fido2Api.UNKNOWN_ERR, null)))
                .isEqualTo(GetAssertionOutcome.OTHER_FAILURE);

        assertThat(mRequest.getAssertionOutcomeCodeFromFidoError(new Pair<>(UNHANDLED_ERROR, null)))
                .isEqualTo(GetAssertionOutcome.OTHER_FAILURE);
    }

    @Test
    public void testReportRequest_noSignalArgumentsSet_unknownError() {
        PublicKeyCredentialReportOptions options = new PublicKeyCredentialReportOptions();
        options.relyingPartyId = "rpId";
        setUpReportCallback();
        mRequest.handleReportRequest(options, mOrigin);
        assertThat(mCallback.getStatus())
                .isEqualTo(Integer.valueOf(AuthenticatorStatus.UNKNOWN_ERROR));
    }

    @Test
    public void testReportRequest_WebAuthnModeApp_originIsNull() {
        PublicKeyCredentialReportOptions options = new PublicKeyCredentialReportOptions();
        options.relyingPartyId = "rpId";
        options.unknownCredentialId = new byte[] {1, 2, 3, 4};

        IdentityCredentialsHelper mockHelper = Mockito.mock(IdentityCredentialsHelper.class);
        mRequest.setIdentityCredentialsHelperForTesting(mockHelper);

        Mockito.when(mModeProviderMock.getWebauthnMode(any())).thenReturn(WebauthnMode.APP);

        Mockito.doAnswer(
                        (invocation) -> {
                            Callback<WebAuthSecurityChecksResults> cb = invocation.getArgument(2);
                            cb.onResult(
                                    new WebAuthSecurityChecksResults(
                                            AuthenticatorStatus.SUCCESS, false));
                            return null;
                        })
                .when(mFrameHost)
                .performReportWebAuthSecurityChecks(any(), any(), any());

        setUpReportCallback();
        mRequest.handleReportRequest(options, mOrigin);

        verify(mockHelper).handleReportRequest(eq(options), eq(null));
        assertThat(mCallback.getStatus()).isEqualTo(Integer.valueOf(AuthenticatorStatus.SUCCESS));
    }

    @Test
    public void testIntentMetrics_outcomes() {
        assertIntentOutcome(
                Fido2ApiRequestType.MAKE_CREDENTIAL,
                Activity.RESULT_OK,
                Fido2ApiTestHelper.createRuntimeMakeCredentialIntent(),
                ApiCallEvent.SUCCEEDED);
        assertIntentOutcome(
                Fido2ApiRequestType.GET_ASSERTION,
                Activity.RESULT_OK,
                Fido2ApiTestHelper.createRuntimeGetAssertionIntent(),
                ApiCallEvent.SUCCEEDED);
        assertIntentOutcome(
                Fido2ApiRequestType.GET_ASSERTION_LEGACY,
                Activity.RESULT_CANCELED,
                null,
                ApiCallEvent.CANCELLED);
        assertIntentOutcome(
                Fido2ApiRequestType.GET_ASSERTION_HYBRID,
                Activity.RESULT_OK,
                Fido2ApiTestHelper.createErrorIntent(
                        Fido2Api.NOT_ALLOWED_ERR, Fido2CredentialRequest.CANCELLED_ERROR_MSG),
                ApiCallEvent.CANCELLED);
        assertIntentOutcome(
                Fido2ApiRequestType.GET_ASSERTION,
                Activity.RESULT_OK,
                Fido2ApiTestHelper.createErrorIntent(Fido2Api.TIMEOUT_ERR, "timeout"),
                ApiCallEvent.TIMED_OUT);
        assertIntentOutcome(
                Fido2ApiRequestType.GET_ASSERTION,
                Activity.RESULT_OK,
                Fido2ApiTestHelper.createErrorIntent(Fido2Api.UNKNOWN_ERR, "error"),
                ApiCallEvent.FAILED);
        assertIntentOutcome(
                Fido2ApiRequestType.MAKE_CREDENTIAL, Activity.RESULT_OK, null, ApiCallEvent.FAILED);
    }

    @Test
    public void testIntentMetrics_userCancellationMessages_recordUserCancellation() {
        // GMS Core reports user cancellation as NOT_ALLOWED_ERR with a module-specific message,
        // optionally prefixed with an internal error code.
        String[] cancellationMessages = {
            Fido2CredentialRequest.CANCELLED_ERROR_MSG,
            Fido2CredentialRequest.FIDO_CANCELLED_REQUEST_ERROR_MSG,
            Fido2CredentialRequest.FIDO_CANCELLED_VERIFICATION_ERROR_MSG,
            Fido2CredentialRequest.FIDO_CANCELLED_FLOW_ERROR_MSG,
        };
        for (String message : cancellationMessages) {
            for (int requestType :
                    new int[] {
                        Fido2ApiRequestType.MAKE_CREDENTIAL, Fido2ApiRequestType.GET_ASSERTION
                    }) {
                Mockito.clearInvocations(mRequestCallbackMock);
                assertIntentOutcome(
                        requestType,
                        Activity.RESULT_OK,
                        Fido2ApiTestHelper.createErrorIntent(
                                Fido2Api.NOT_ALLOWED_ERR, "[50135] " + message),
                        ApiCallEvent.CANCELLED);

                ArgumentCaptor<WebauthnRequestResponse> responseCaptor =
                        ArgumentCaptor.forClass(WebauthnRequestResponse.class);
                verify(mRequestCallbackMock).onComplete(responseCaptor.capture());
                WebauthnRequestResponse response = responseCaptor.getValue();
                RequestMetrics metrics = response.getRequestMetrics();
                if (requestType == Fido2ApiRequestType.MAKE_CREDENTIAL) {
                    assertThat(response.getAuthenticatorStatus())
                            .isEqualTo(AuthenticatorStatus.NOT_ALLOWED_ERROR);
                    assertThat(metrics.getMakeCredentialOutcome())
                            .isEqualTo(MakeCredentialOutcome.USER_CANCELLATION);
                    assertThat(metrics.getMakeCredentialResult())
                            .isEqualTo(CredentialRequestResult.USER_CANCELLED);
                } else {
                    assertThat(response.getGetCredentialResponse().getGetAssertionResponse().status)
                            .isEqualTo(AuthenticatorStatus.NOT_ALLOWED_ERROR);
                    assertThat(metrics.getGetAssertionOutcome())
                            .isEqualTo(GetAssertionOutcome.USER_CANCELLATION);
                    assertThat(metrics.getGetAssertionResult())
                            .isEqualTo(CredentialRequestResult.USER_CANCELLED);
                }
            }
        }
    }

    @Test
    public void testIntentMetrics_unresolvedThenResultWithoutRequestCallback() {
        // A launched PendingIntent without a result yet is a bare STARTED.
        HistogramWatcher watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        SIGN_INTENT_HISTOGRAM, ApiCallEvent.STARTED);
        Callback<Pair<Integer, Intent>> intentCallback =
                startIntent(Fido2ApiRequestType.GET_ASSERTION);
        watcher.assertExpected();

        // The request callback may already be gone (e.g. the frame closed) when the result arrives.
        watcher =
                HistogramWatcher.newSingleRecordWatcher(
                        SIGN_INTENT_HISTOGRAM, ApiCallEvent.CANCELLED);
        Mockito.when(mAuthenticationContextProviderMock.getRequestCallback()).thenReturn(null);
        intentCallback.onResult(new Pair<>(Activity.RESULT_CANCELED, null));
        watcher.assertExpected();
    }

    @Test
    public void testIntentMetrics_noPendingIntentOrLaunchFailure_recordsNothing() {
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder().expectNoRecords(REGISTER_INTENT_HISTOGRAM).build();
        setRequestCallback(Fido2ApiRequestType.MAKE_CREDENTIAL);
        mRequest.onGotPendingIntent(null, Fido2ApiRequestType.MAKE_CREDENTIAL);
        // The mocked FidoIntentSender fails to launch the PendingIntent.
        Mockito.when(mAuthenticationContextProviderMock.getIntentSender())
                .thenReturn(Mockito.mock(FidoIntentSender.class));
        mRequest.onGotPendingIntent(
                Mockito.mock(PendingIntent.class), Fido2ApiRequestType.MAKE_CREDENTIAL);
        watcher.assertExpected();
    }

    @Test
    public void testIntentMetrics_overlappingIntents_recordEachLifecycle() {
        // Each PendingIntent launched by a request (e.g. a Conditional UI retry) records its own
        // lifecycle, even if the earlier one reports back after the later one.
        HistogramWatcher watcher =
                HistogramWatcher.newBuilder()
                        .expectIntRecordTimes(SIGN_INTENT_HISTOGRAM, ApiCallEvent.STARTED, 2)
                        .expectIntRecord(SIGN_INTENT_HISTOGRAM, ApiCallEvent.CANCELLED)
                        .expectIntRecord(SIGN_INTENT_HISTOGRAM, ApiCallEvent.SUCCEEDED)
                        .build();
        setRequestCallback(Fido2ApiRequestType.GET_ASSERTION);
        List<Callback<Pair<Integer, Intent>>> intentCallbacks = captureIntentCallbacks();
        mRequest.onGotPendingIntent(
                Mockito.mock(PendingIntent.class), Fido2ApiRequestType.GET_ASSERTION);
        mRequest.onGotPendingIntent(
                Mockito.mock(PendingIntent.class), Fido2ApiRequestType.GET_ASSERTION);
        intentCallbacks
                .get(1)
                .onResult(
                        new Pair<>(
                                Activity.RESULT_OK,
                                Fido2ApiTestHelper.createRuntimeGetAssertionIntent()));
        intentCallbacks.get(0).onResult(new Pair<>(Activity.RESULT_CANCELED, null));
        watcher.assertExpected();
    }

    @Test
    public void testIntentMetrics_webViewResultThenActivityResult_recordsOneOutcome() {
        Mockito.when(mModeProviderMock.getWebauthnMode(any())).thenReturn(WebauthnMode.APP);
        HistogramWatcher watcher = expectApiCall(SIGN_INTENT_HISTOGRAM, ApiCallEvent.SUCCEEDED);
        Callback<Pair<Integer, Intent>> intentCallback =
                startIntent(Fido2ApiRequestType.GET_ASSERTION);
        ResultReceiver resultReceiver =
                mRequest.getMaybeResultReceiver(Fido2ApiRequestType.GET_ASSERTION);
        assertThat(resultReceiver).isNotNull();
        resultReceiver.send(
                Activity.RESULT_OK,
                Fido2ApiTestHelper.createRuntimeGetAssertionIntent().getExtras());
        ShadowLooper.idleMainLooper();
        intentCallback.onResult(new Pair<>(Activity.RESULT_CANCELED, null));
        watcher.assertExpected();
    }

    /** Expects exactly one STARTED and one {@code terminalEvent} sample in {@code histogram}. */
    private static HistogramWatcher expectApiCall(
            String histogram, @ApiCallEvent int terminalEvent) {
        return HistogramWatcher.newBuilder()
                .expectIntRecords(histogram, ApiCallEvent.STARTED, terminalEvent)
                .build();
    }

    private void assertIntentOutcome(
            @Fido2ApiRequestType int requestType,
            int resultCode,
            @Nullable Intent data,
            @ApiCallEvent int expectedOutcome) {
        String histogram =
                switch (requestType) {
                    case Fido2ApiRequestType.MAKE_CREDENTIAL -> REGISTER_INTENT_HISTOGRAM;
                    case Fido2ApiRequestType.GET_ASSERTION_HYBRID -> HYBRID_SIGN_INTENT_HISTOGRAM;
                    default -> SIGN_INTENT_HISTOGRAM;
                };
        HistogramWatcher watcher = expectApiCall(histogram, expectedOutcome);
        startIntent(requestType).onResult(new Pair<>(resultCode, data));
        watcher.assertExpected();
    }

    /** Launches a PendingIntent on a fresh request and returns its result callback. */
    private Callback<Pair<Integer, Intent>> startIntent(@Fido2ApiRequestType int requestType) {
        resetFido2CredentialRequest();
        setRequestCallback(requestType);
        List<Callback<Pair<Integer, Intent>>> intentCallbacks = captureIntentCallbacks();
        mRequest.onGotPendingIntent(Mockito.mock(PendingIntent.class), requestType);
        return intentCallbacks.get(0);
    }

    private void setRequestCallback(@Fido2ApiRequestType int requestType) {
        Mockito.when(mRequestCallbackMock.getCallbackType())
                .thenReturn(
                        requestType == Fido2ApiRequestType.MAKE_CREDENTIAL
                                ? WebauthnRequestCallback.CallbackType.MAKE_CREDENTIAL
                                : WebauthnRequestCallback.CallbackType.GET_CREDENTIAL);
        Mockito.when(mAuthenticationContextProviderMock.getRequestCallback())
                .thenReturn(mRequestCallbackMock);
    }

    /** Makes PendingIntents launch successfully, and captures their result callbacks. */
    private List<Callback<Pair<Integer, Intent>>> captureIntentCallbacks() {
        List<Callback<Pair<Integer, Intent>>> intentCallbacks = new ArrayList<>();
        FidoIntentSender intentSender = Mockito.mock(FidoIntentSender.class);
        doAnswer(invocation -> intentCallbacks.add(invocation.getArgument(1)))
                .when(intentSender)
                .showIntent(any(), any());
        Mockito.when(mAuthenticationContextProviderMock.getIntentSender()).thenReturn(intentSender);
        return intentCallbacks;
    }

    private void resetFido2CredentialRequest() {
        mRequest = new Fido2CredentialRequest(mAuthenticationContextProviderMock);
        mRequest.overrideBrowserBridgeForTesting(mBrowserBridgeMock);
        mRequest.setCredManHelperForTesting(mCredManHelperMock);
        mRequest.setBarrierForTesting(mBarrierMock);
    }

    private void handleMakeCredentialRequest(Bundle browserOptions) {
        setUpMakeCredentialCallback();
        PaymentOptions paymentOptions = null;
        if (mCreationOptions.isPaymentCredentialCreation) {
            paymentOptions = Fido2ApiTestHelper.createPaymentOptions();
        }
        mRequest.handleMakeCredentialRequest(
                mCreationOptions, browserOptions, mOrigin, mOrigin, paymentOptions);
    }

    private void handleGetCredentialRequest() {
        setUpGetCredentialCallback();
        mRequest.handleGetCredentialRequest(mRequestOptions, mOrigin, mOrigin, /* payment= */ null);
    }

    private void setUpMakeCredentialCallback() {
        WebauthnRequestCallback callback =
                WebauthnRequestCallback.forMakeCredential(
                        (status, response, domException) -> {
                            if (status == AuthenticatorStatus.SUCCESS) {
                                mCallback.onRegisterResponse(status, response);
                            } else {
                                mCallback.onError(status);
                            }
                        },
                        result -> mCallback.onRequestOutcome(result.getMakeCredentialOutcome()));
        mRequestCallbackForTesting = callback;
        Mockito.when(mAuthenticationContextProviderMock.getRequestCallback()).thenReturn(callback);
    }

    private void setUpGetCredentialCallback() {
        WebauthnRequestCallback callback =
                WebauthnRequestCallback.forGetCredential(
                        (response) -> {
                            if (response.which() == GetCredentialResponse.Tag.PasswordResponse) {
                                mCallback.onSignResponse(null, response.getPasswordResponse());
                            } else {
                                GetAssertionResponse assertion = response.getGetAssertionResponse();
                                if (assertion.status == AuthenticatorStatus.SUCCESS) {
                                    mCallback.onSignResponse(assertion.credential, null);
                                } else {
                                    mCallback.onError(assertion.status);
                                }
                            }
                        },
                        (result) -> mCallback.onRequestOutcome(result.getGetAssertionOutcome()));
        mRequestCallbackForTesting = callback;
        Mockito.when(mAuthenticationContextProviderMock.getRequestCallback()).thenReturn(callback);
    }

    private void setUpReportCallback() {
        WebauthnRequestCallback callback =
                WebauthnRequestCallback.forReport((status, _) -> mCallback.onReportOutcome(status));
        mRequestCallbackForTesting = callback;
        Mockito.when(mAuthenticationContextProviderMock.getRequestCallback()).thenReturn(callback);
    }

    private void verifyGetCredentialsAndTriggerSuccess(
            @GmsCoreGetCredentialsHelper.Reason int reason,
            List<WebauthnCredentialDetails> credentials) {
        ArgumentCaptor<GmsCoreGetCredentialsHelper.GetCredentialsCallback> successCallbackCaptor =
                ArgumentCaptor.forClass(GmsCoreGetCredentialsHelper.GetCredentialsCallback.class);
        verify(mGmsCoreGetCredentialsHelperMock)
                .getCredentials(
                        eq(mAuthenticationContextProviderMock),
                        eq(mRequestOptions.publicKey.relyingPartyId),
                        eq(reason),
                        successCallbackCaptor.capture(),
                        any());
        successCallbackCaptor.getValue().onCredentialsReceived(credentials);
    }

    private void verifyGetCredentialsAndTriggerFailure(
            @GmsCoreGetCredentialsHelper.Reason int reason, Exception exception) {
        ArgumentCaptor<OnFailureListener> failureCallbackCaptor =
                ArgumentCaptor.forClass(OnFailureListener.class);
        verify(mGmsCoreGetCredentialsHelperMock)
                .getCredentials(
                        eq(mAuthenticationContextProviderMock),
                        eq(mRequestOptions.publicKey.relyingPartyId),
                        eq(reason),
                        any(),
                        failureCallbackCaptor.capture());
        failureCallbackCaptor.getValue().onFailure(exception);
    }

    private void runFido2ApiSuccessfulCallback() {
        ArgumentCaptor<Runnable> fido2ApiCallSuccessfulRunback =
                ArgumentCaptor.forClass(Runnable.class);
        verify(mBarrierMock).onFido2ApiSuccessful(fido2ApiCallSuccessfulRunback.capture());
        fido2ApiCallSuccessfulRunback.getValue().run();
    }

    private WebauthnCredentialDetails createWebauthnCredential() {
        PublicKeyCredentialDescriptor descriptor = new PublicKeyCredentialDescriptor();
        descriptor.type = 0;
        descriptor.id = new byte[] {1, 2, 3, 4};
        descriptor.transports = new int[] {0};
        mRequestOptions.publicKey.allowCredentials =
                new PublicKeyCredentialDescriptor[] {descriptor};

        WebauthnCredentialDetails details = new WebauthnCredentialDetails();
        details.mCredentialId = descriptor.id;
        return details;
    }

    private void setGetCredentialRequestOptions(boolean hasAllowList) {
        if (hasAllowList) {
            PublicKeyCredentialDescriptor descriptor = new PublicKeyCredentialDescriptor();
            descriptor.type = 0;
            descriptor.id = new byte[] {1, 2, 3, 4};
            descriptor.transports = new int[] {0};
            mRequestOptions.publicKey.allowCredentials =
                    new PublicKeyCredentialDescriptor[] {descriptor};
        } else {
            mRequestOptions.publicKey.allowCredentials = new PublicKeyCredentialDescriptor[0];
        }
    }

    static class FakeFido2ApiCallHelper extends Fido2ApiCallHelper {
        public boolean mMakeCredentialCalled;
        public boolean mGetAssertionCalled;
        public List<WebauthnCredentialDetails> mCredentials;
        public Exception mCredentialsError;
        public byte[] mClientDataHash;
        public Bundle mBrowserOptions;
        public boolean mFido2GetCredentialsCalled;
        public boolean mPasskeyCacheGetCredentialsCalled;
        public boolean mHybridGetAssertionCalled;

        private boolean mArePlayServicesAvailable = true;

        @Override
        public boolean arePlayServicesAvailable() {
            return mArePlayServicesAvailable;
        }

        public void setArePlayServicesAvailable(boolean arePlayServicesAvailable) {
            mArePlayServicesAvailable = arePlayServicesAvailable;
        }

        String getChannelExtraOrNull() {
            return mBrowserOptions == null
                    ? null
                    : mBrowserOptions.getString("com.android.chrome.CHANNEL");
        }

        Boolean getIncognitoExtraOrNull() {
            return mBrowserOptions == null
                    ? null
                    : mBrowserOptions.getBoolean("com.android.chrome.INCOGNITO");
        }

        @Override
        public void invokeFido2GetCredentials(
                AuthenticationContextProvider authenticationContextProvider,
                String relyingPartyId,
                OnSuccessListener<List<WebauthnCredentialDetails>> successCallback,
                OnFailureListener failureCallback) {
            mFido2GetCredentialsCalled = true;
            if (mCredentialsError != null) {
                failureCallback.onFailure(mCredentialsError);
                return;
            }

            List<WebauthnCredentialDetails> credentials;
            if (mCredentials == null) {
                credentials = new ArrayList<>();
            } else {
                credentials = mCredentials;
                mCredentials = null;
            }

            successCallback.onSuccess(credentials);
        }

        @Override
        public void invokePasskeyCacheGetCredentials(
                AuthenticationContextProvider authenticationContextProvider,
                String relyingPartyId,
                OnSuccessListener<List<WebauthnCredentialDetails>> successCallback,
                OnFailureListener failureCallback) {
            mPasskeyCacheGetCredentialsCalled = true;

            List<WebauthnCredentialDetails> credentials;
            if (mCredentials == null) {
                credentials = new ArrayList<>();
            } else {
                credentials = mCredentials;
                mCredentials = null;
            }

            successCallback.onSuccess(credentials);
        }

        @Override
        public void invokeFido2MakeCredential(
                AuthenticationContextProvider authenticationContextProvider,
                PublicKeyCredentialCreationOptions options,
                Uri uri,
                byte[] clientDataHash,
                Bundle browserOptions,
                ResultReceiver resultReceiver,
                OnSuccessListener<PendingIntent> successCallback,
                OnFailureListener failureCallback)
                throws NoSuchAlgorithmException {
            mMakeCredentialCalled = true;
            mClientDataHash = clientDataHash;
            mBrowserOptions = browserOptions;

            if (mCredentialsError != null) {
                failureCallback.onFailure(mCredentialsError);
                return;
            }
            // Don't make any actual calls to Play Services.
        }

        @Override
        public void invokeFido2GetAssertion(
                AuthenticationContextProvider authenticationContextProvider,
                PublicKeyCredentialRequestOptions options,
                Uri uri,
                byte[] clientDataHash,
                ResultReceiver resultReceiver,
                OnSuccessListener<PendingIntent> successCallback,
                OnFailureListener failureCallback) {
            mGetAssertionCalled = true;
            mClientDataHash = clientDataHash;

            if (mCredentialsError != null) {
                failureCallback.onFailure(mCredentialsError);
                return;
            }
            // Don't make any actual calls to Play Services.
        }

        @Override
        public void invokeFido2HybridGetAssertion(
                AuthenticationContextProvider authenticationContextProvider,
                PublicKeyCredentialRequestOptions options,
                Uri uri,
                byte @Nullable [] clientDataHash,
                OnSuccessListener<PendingIntent> successCallback,
                OnFailureListener failureCallback) {
            mHybridGetAssertionCalled = true;
            mClientDataHash = clientDataHash;

            if (mCredentialsError != null) {
                failureCallback.onFailure(mCredentialsError);
                return;
            }
            // Don't make any actual calls to Play Services.
        }
    }
}
