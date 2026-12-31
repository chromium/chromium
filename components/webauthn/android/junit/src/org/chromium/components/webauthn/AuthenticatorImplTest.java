// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.webauthn;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertThrows;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyInt;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.times;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import android.app.Activity;
import android.app.PendingIntent;
import android.content.Intent;
import android.content.IntentSender;
import android.content.IntentSender.SendIntentException;
import android.content.MutableContextWrapper;
import android.os.Build;

import androidx.test.core.app.ApplicationProvider;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.mockito.ArgumentCaptor;
import org.mockito.Captor;
import org.mockito.Mock;
import org.mockito.junit.MockitoJUnit;
import org.mockito.junit.MockitoRule;
import org.robolectric.Robolectric;
import org.robolectric.android.controller.ActivityController;

import org.chromium.base.ContextUtils;
import org.chromium.base.TriState;
import org.chromium.base.test.BaseRobolectricTestRunner;
import org.chromium.base.test.util.Features.DisableFeatures;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.HistogramWatcher;
import org.chromium.blink.mojom.Authenticator;
import org.chromium.blink.mojom.AuthenticatorStatus;
import org.chromium.blink.mojom.GetAssertionAuthenticatorResponse;
import org.chromium.blink.mojom.GetCredentialOptions;
import org.chromium.blink.mojom.GetCredentialResponse;
import org.chromium.blink.mojom.MakeCredentialAuthenticatorResponse;
import org.chromium.blink.mojom.Mediation;
import org.chromium.blink.mojom.PublicKeyCredentialCreationOptions;
import org.chromium.blink.mojom.PublicKeyCredentialRequestOptions;
import org.chromium.blink.mojom.WebAuthnClientCapability;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.ukm.UkmRecorder;
import org.chromium.components.ukm.UkmRecorderJni;
import org.chromium.components.webauthn.cred_man.CredManSupportProvider;
import org.chromium.content_public.browser.LifecycleState;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.Visibility;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.WebContentsStatics;
import org.chromium.ui.base.ActivityWindowAndroid;
import org.chromium.ui.base.IntentRequestTracker;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.url.GURL;
import org.chromium.url.Origin;

import java.lang.ref.WeakReference;
import java.util.ArrayList;
import java.util.List;

/** Tests for {@link AuthenticatorImpl}. */
@RunWith(BaseRobolectricTestRunner.class)
@DisableFeatures({WebauthnFeatures.WEBAUTHN_ANDROID_CRED_MAN_FOR_DEV})
public class AuthenticatorImplTest {
    private AuthenticatorImpl mAuthenticator;
    private Origin mOrigin;
    private Origin mTopOrigin;

    @Mock private WebContents mWebContents;
    @Mock private RenderFrameHost mRenderFrameHost;
    @Mock private FidoIntentSender mIntentSender;
    @Mock private WebauthnModeProvider mModeProviderMock;
    @Mock private Fido2CredentialRequest mFido2CredentialRequestMock;
    @Mock private WebauthnBrowserBridge.Natives mWebauthnBrowserBridgeNativesMock;
    @Mock private UkmRecorder.Natives mUkmRecorderNativesMock;

    @Captor private ArgumentCaptor<WebAuthnClientCapability[]> mCapabilitiesCaptor;

    @Rule public MockitoRule mMockitoRule = MockitoJUnit.rule();

    private void invokeIsUvpaaCallback(boolean isUvpaaAvailable) {
        doAnswer(
                        invocation -> {
                            IsUvpaaResponseCallback cb = invocation.getArgument(0);
                            cb.onIsUserVerifyingPlatformAuthenticatorAvailableResponse(
                                    isUvpaaAvailable);
                            return null;
                        })
                .when(mFido2CredentialRequestMock)
                .handleIsUserVerifyingPlatformAuthenticatorAvailableRequest(any());
    }

    @Before
    public void setUp() {
        mOrigin = Origin.create(new GURL("https://example.com"));
        mTopOrigin = Origin.create(new GURL("https://example.com"));

        when(mRenderFrameHost.getLastCommittedOrigin()).thenReturn(mOrigin);
        when(mRenderFrameHost.getLifecycleState()).thenReturn(LifecycleState.ACTIVE);

        WebauthnModeProvider.setInstanceForTesting(mModeProviderMock);
        when(mModeProviderMock.getWebauthnMode(any())).thenReturn(WebauthnMode.CHROME);
        when(mModeProviderMock.getGlobalWebauthnMode()).thenReturn(WebauthnMode.CHROME);
        AuthenticatorImpl.overrideFido2CredentialRequestForTesting(mFido2CredentialRequestMock);
        WebauthnBrowserBridgeJni.setInstanceForTesting(mWebauthnBrowserBridgeNativesMock);
        UkmRecorderJni.setInstanceForTesting(mUkmRecorderNativesMock);
        when(mWebContents.getVisibility()).thenReturn(Visibility.VISIBLE);
        GpmBrowserOptionsHelper.setIsIncognitoExtraUntilTearDown(false);

        invokeIsUvpaaCallback(true);
        mAuthenticator =
                new AuthenticatorImpl(
                        ApplicationProvider.getApplicationContext(),
                        mWebContents,
                        mIntentSender,
                        /* createConfirmationUiDelegate= */ null,
                        mRenderFrameHost,
                        mTopOrigin);
    }

    @After
    public void tearDown() {
        WebauthnModeProvider.setInstanceForTesting(null);
        AuthenticatorImpl.overrideFido2CredentialRequestForTesting(null);
        WebauthnBrowserBridgeJni.setInstanceForTesting(null);
        UkmRecorderJni.setInstanceForTesting(null);
    }

    @Test
    public void testGetClientCapabilities_CallsIsUvpaa() {
        GmsCoreUtils.setGmsCoreVersionForTesting(GmsCoreUtils.GMSCORE_MIN_VERSION);
        Authenticator.GetClientCapabilities_Response callback =
                mock(Authenticator.GetClientCapabilities_Response.class);

        mAuthenticator.getClientCapabilities(callback);

        verify(callback).call(mCapabilitiesCaptor.capture());
        assertEquals(10, mCapabilitiesCaptor.getValue().length);
    }

    @Test
    public void testGetClientCapabilities_RelatedOrigins_ShouldBeSupported() {
        GmsCoreUtils.setGmsCoreVersionForTesting(GmsCoreUtils.GMSCORE_MIN_VERSION);
        testCapability(AuthenticatorConstants.CAPABILITY_RELATED_ORIGINS, true);
    }

    @Test
    public void testGetClientCapabilities_HybridTransport_ShouldBeSupported() {
        GmsCoreUtils.setGmsCoreVersionForTesting(GmsCoreUtils.GMSCORE_MIN_VERSION);
        testCapability(AuthenticatorConstants.CAPABILITY_HYBRID_TRANSPORT, true);
    }

    @Test
    public void testGetClientCapabilities_Ppaa_ShouldBeSupported() {
        GmsCoreUtils.setGmsCoreVersionForTesting(GmsCoreUtils.GMSCORE_MIN_VERSION);
        testCapability(AuthenticatorConstants.CAPABILITY_PPAA, true);
    }

    @Test
    public void testGetClientCapabilities_ConditionalGet_Supported_WhenUvpaaAvailable() {
        GmsCoreUtils.setGmsCoreVersionForTesting(GmsCoreUtils.GMSCORE_MIN_VERSION);
        testCapability(AuthenticatorConstants.CAPABILITY_CONDITIONAL_GET, true);
    }

    @Test
    public void testGetClientCapabilities_ConditionalCreate_Supported_WhenUvpaaAvailable() {
        GmsCoreUtils.setGmsCoreVersionForTesting(GmsCoreUtils.GMSCORE_MIN_VERSION);
        testCapability(AuthenticatorConstants.CAPABILITY_CONDITIONAL_CREATE, true);
    }

    @Test
    public void testGetClientCapabilities_ImmediateGet_Supported_WhenUvpaaAvailable() {
        GmsCoreUtils.setGmsCoreVersionForTesting(GmsCoreUtils.GMSCORE_MIN_VERSION);
        testCapability(AuthenticatorConstants.CAPABILITY_IMMEDIATE_GET, true);
    }

    @Test
    public void testGetClientCapabilities_SignalApi_Supported_WhenUvpaaAvailable() {
        GmsCoreUtils.setGmsCoreVersionForTesting(GmsCoreUtils.GMSCORE_MIN_VERSION);
        testCapability(AuthenticatorConstants.CAPABILITY_SIGNAL_ALL_ACCEPTED_CREDENTIALS, true);
        testCapability(AuthenticatorConstants.CAPABILITY_SIGNAL_CURRENT_USER_DETAILS, true);
        testCapability(AuthenticatorConstants.CAPABILITY_SIGNAL_UNKNOWN_CREDENTIAL, true);
    }

    @Test
    public void testGetClientCapabilities_Uvpaa_Supported() {
        GmsCoreUtils.setGmsCoreVersionForTesting(GmsCoreUtils.GMSCORE_MIN_VERSION);
        testCapability(AuthenticatorConstants.CAPABILITY_UVPAA, true);
    }

    @Test
    public void testGetClientCapabilities_Uvpaa_NotSupported() {
        GmsCoreUtils.setGmsCoreVersionForTesting(GmsCoreUtils.GMSCORE_MIN_VERSION);
        invokeIsUvpaaCallback(false);
        testCapability(AuthenticatorConstants.CAPABILITY_UVPAA, false);
    }

    @Test
    public void testGetClientCapabilities_GmsCoreTooOld() {
        GmsCoreUtils.setGmsCoreVersionForTesting(GmsCoreUtils.GMSCORE_MIN_VERSION - 1);
        Authenticator.GetClientCapabilities_Response callback =
                mock(Authenticator.GetClientCapabilities_Response.class);

        mAuthenticator.getClientCapabilities(callback);

        verify(mFido2CredentialRequestMock, never())
                .handleIsUserVerifyingPlatformAuthenticatorAvailableRequest(any());

        verify(callback).call(mCapabilitiesCaptor.capture());
        WebAuthnClientCapability[] capabilities = mCapabilitiesCaptor.getValue();
        assertEquals(10, capabilities.length);
        assertCapabilitySupported(
                capabilities, AuthenticatorConstants.CAPABILITY_CONDITIONAL_GET, false);
        assertCapabilitySupported(
                capabilities, AuthenticatorConstants.CAPABILITY_CONDITIONAL_CREATE, false);
        assertCapabilitySupported(capabilities, AuthenticatorConstants.CAPABILITY_UVPAA, false);
        assertCapabilitySupported(
                capabilities, AuthenticatorConstants.CAPABILITY_RELATED_ORIGINS, true);
        assertCapabilitySupported(
                capabilities, AuthenticatorConstants.CAPABILITY_HYBRID_TRANSPORT, true);
        assertCapabilitySupported(capabilities, AuthenticatorConstants.CAPABILITY_PPAA, true);
        assertCapabilitySupported(
                capabilities, AuthenticatorConstants.CAPABILITY_IMMEDIATE_GET, false);
        assertCapabilitySupported(
                capabilities,
                AuthenticatorConstants.CAPABILITY_SIGNAL_ALL_ACCEPTED_CREDENTIALS,
                false);
        assertCapabilitySupported(
                capabilities, AuthenticatorConstants.CAPABILITY_SIGNAL_CURRENT_USER_DETAILS, false);
        assertCapabilitySupported(
                capabilities, AuthenticatorConstants.CAPABILITY_SIGNAL_UNKNOWN_CREDENTIAL, false);
    }

    private void testCapability(String capability, boolean expectedSupported) {
        Authenticator.GetClientCapabilities_Response callback =
                mock(Authenticator.GetClientCapabilities_Response.class);

        mAuthenticator.getClientCapabilities(callback);

        verify(callback).call(mCapabilitiesCaptor.capture());
        assertCapabilitySupported(mCapabilitiesCaptor.getValue(), capability, expectedSupported);
    }

    private void assertCapabilitySupported(
            WebAuthnClientCapability[] capabilities, String name, boolean expectedSupported) {
        for (WebAuthnClientCapability cap : capabilities) {
            if (cap.name.equals(name)) {
                assertEquals(expectedSupported, cap.supported);
                return;
            }
        }
        throw new AssertionError("Capability '" + name + "' not found.");
    }

    /** Test that makeCredential() throws when the renderFrameHost is not set. */
    @Test
    public void testMakeCredential_requiresRenderFrameHost() {
        AuthenticatorImpl authenticator =
                new AuthenticatorImpl(
                        ApplicationProvider.getApplicationContext(),
                        mWebContents,
                        mIntentSender,
                        /* createConfirmationUiDelegate= */ null,
                        /* renderFrameHost= */ null,
                        mTopOrigin);

        assertThrows(
                AssertionError.class,
                () -> authenticator.makeCredential(/* options= */ null, /* callback= */ null));
    }

    /** Test that makeCredential() throws when the intenSender is not set. */
    @Test
    public void testMakeCredential_requiresIntentSender() {
        AuthenticatorImpl authenticator =
                new AuthenticatorImpl(
                        ApplicationProvider.getApplicationContext(),
                        mWebContents,
                        /* intentSender= */ null,
                        /* createConfirmationUiDelegate= */ null,
                        mRenderFrameHost,
                        mTopOrigin);

        assertThrows(
                AssertionError.class,
                () -> authenticator.makeCredential(/* options= */ null, /* callback= */ null));
    }

    /** Test that getCredential() throws when the renderFrameHost is not set. */
    @Test
    public void testGetCredential_requiresRenderFrameHost() {
        AuthenticatorImpl authenticator =
                new AuthenticatorImpl(
                        ApplicationProvider.getApplicationContext(),
                        mWebContents,
                        mIntentSender,
                        /* createConfirmationUiDelegate= */ null,
                        /* renderFrameHost= */ null,
                        mTopOrigin);

        assertThrows(
                AssertionError.class,
                () -> authenticator.getCredential(/* options= */ null, /* callback= */ null));
    }

    /** Test that getCredential() throws when the intentSender is not set. */
    @Test
    public void testGetCredential_requiresIntentSender() {
        AuthenticatorImpl authenticator =
                new AuthenticatorImpl(
                        ApplicationProvider.getApplicationContext(),
                        mWebContents,
                        /* intentSender= */ null,
                        /* createConfirmationUiDelegate= */ null,
                        mRenderFrameHost,
                        mTopOrigin);

        assertThrows(
                AssertionError.class,
                () -> authenticator.getCredential(/* options= */ null, /* callback= */ null));
    }

    @Test
    public void testMakeCredential_blockedByEmbedder() {
        when(mWebauthnBrowserBridgeNativesMock.shouldDisallowCredentialRequest(mRenderFrameHost))
                .thenReturn(true);

        Authenticator.MakeCredential_Response callback =
                mock(Authenticator.MakeCredential_Response.class);
        PublicKeyCredentialCreationOptions options = new PublicKeyCredentialCreationOptions();
        mAuthenticator.makeCredential(options, callback);

        verify(callback).call(eq(AuthenticatorStatus.NOT_ALLOWED_ERROR), any(), any());
        verify(mFido2CredentialRequestMock, never())
                .handleMakeCredentialRequest(any(), any(), any(), any(), any());
        verify(mUkmRecorderNativesMock)
                .recordEventWithMultipleMetrics(
                        eq(mWebContents), eq("WebAuthn.RegisterCompletion"), any());
    }

    @Test
    public void testMakeCredential_notBlockedByEmbedder() {
        GmsCoreUtils.setGmsCoreVersionForTesting(GmsCoreUtils.GMSCORE_MIN_VERSION);
        when(mWebauthnBrowserBridgeNativesMock.shouldDisallowCredentialRequest(mRenderFrameHost))
                .thenReturn(false);

        Authenticator.MakeCredential_Response callback =
                mock(Authenticator.MakeCredential_Response.class);
        PublicKeyCredentialCreationOptions options = new PublicKeyCredentialCreationOptions();
        mAuthenticator.makeCredential(options, callback);

        verify(callback, never()).call(anyInt(), any(), any());
        verify(mFido2CredentialRequestMock)
                .handleMakeCredentialRequest(any(), any(), any(), any(), any());
    }

    @Test
    public void testGetCredential_blockedByEmbedder() {
        when(mWebauthnBrowserBridgeNativesMock.shouldDisallowCredentialRequest(mRenderFrameHost))
                .thenReturn(true);

        Authenticator.GetCredential_Response callback =
                mock(Authenticator.GetCredential_Response.class);
        GetCredentialOptions options = new GetCredentialOptions();
        mAuthenticator.getCredential(options, callback);

        ArgumentCaptor<GetCredentialResponse> responseCaptor =
                ArgumentCaptor.forClass(GetCredentialResponse.class);
        verify(callback).call(responseCaptor.capture());
        GetCredentialResponse response = responseCaptor.getValue();
        assertEquals(GetCredentialResponse.Tag.GetAssertionResponse, response.which());
        assertEquals(
                AuthenticatorStatus.NOT_ALLOWED_ERROR, response.getGetAssertionResponse().status);

        verify(mFido2CredentialRequestMock, never())
                .handleGetCredentialRequest(any(), any(), any(), any());
        verify(mUkmRecorderNativesMock)
                .recordEventWithMultipleMetrics(
                        eq(mWebContents), eq("WebAuthn.SignCompletion"), any());
    }

    @Test
    public void testGetCredential_notBlockedByEmbedder() {
        GmsCoreUtils.setGmsCoreVersionForTesting(GmsCoreUtils.GMSCORE_MIN_VERSION);
        when(mWebauthnBrowserBridgeNativesMock.shouldDisallowCredentialRequest(mRenderFrameHost))
                .thenReturn(false);

        Authenticator.GetCredential_Response callback =
                mock(Authenticator.GetCredential_Response.class);
        GetCredentialOptions options = new GetCredentialOptions();
        options.publicKey = new PublicKeyCredentialRequestOptions();
        mAuthenticator.getCredential(options, callback);

        verify(callback, never()).call(any());
        verify(mFido2CredentialRequestMock).handleGetCredentialRequest(any(), any(), any(), any());
    }

    @Test
    public void testMakeCredential_blockedByEmbedder_notChrome() {
        GmsCoreUtils.setGmsCoreVersionForTesting(300000000);
        when(mModeProviderMock.getWebauthnMode(any())).thenReturn(WebauthnMode.APP);
        when(mModeProviderMock.getGlobalWebauthnMode()).thenReturn(WebauthnMode.APP);
        when(mWebauthnBrowserBridgeNativesMock.shouldDisallowCredentialRequest(mRenderFrameHost))
                .thenReturn(true);

        Authenticator.MakeCredential_Response callback =
                mock(Authenticator.MakeCredential_Response.class);
        PublicKeyCredentialCreationOptions options = new PublicKeyCredentialCreationOptions();
        mAuthenticator.makeCredential(options, callback);

        verify(callback, never()).call(anyInt(), any(), any());
        verify(mFido2CredentialRequestMock)
                .handleMakeCredentialRequest(any(), any(), any(), any(), any());
    }

    @Test
    public void testGetCredential_blockedByEmbedder_notChrome() {
        GmsCoreUtils.setGmsCoreVersionForTesting(300000000);
        when(mModeProviderMock.getWebauthnMode(any())).thenReturn(WebauthnMode.APP);
        when(mModeProviderMock.getGlobalWebauthnMode()).thenReturn(WebauthnMode.APP);
        when(mWebauthnBrowserBridgeNativesMock.shouldDisallowCredentialRequest(mRenderFrameHost))
                .thenReturn(true);

        Authenticator.GetCredential_Response callback =
                mock(Authenticator.GetCredential_Response.class);
        GetCredentialOptions options = new GetCredentialOptions();
        options.publicKey = new PublicKeyCredentialRequestOptions();
        mAuthenticator.getCredential(options, callback);

        verify(callback, never()).call(any());
        verify(mFido2CredentialRequestMock).handleGetCredentialRequest(any(), any(), any(), any());
    }

    @Test
    public void testMakeCredential_notChrome_noGmsCore_credManAvailable() {
        GmsCoreUtils.setGmsCoreVersionForTesting(-1);
        CredManSupportProvider.setupForTesting(
                Build.VERSION_CODES.UPSIDE_DOWN_CAKE, TriState.NOT_SET);
        when(mModeProviderMock.getWebauthnMode(any())).thenReturn(WebauthnMode.APP);
        when(mModeProviderMock.getGlobalWebauthnMode()).thenReturn(WebauthnMode.APP);

        Authenticator.MakeCredential_Response callback =
                mock(Authenticator.MakeCredential_Response.class);
        mAuthenticator.makeCredential(new PublicKeyCredentialCreationOptions(), callback);

        verify(callback, never()).call(anyInt(), any(), any());
        verify(mFido2CredentialRequestMock)
                .handleMakeCredentialRequest(any(), any(), any(), any(), any());
    }

    @Test
    public void testGetCredential_notChrome_noGmsCore_credManAvailable() {
        GmsCoreUtils.setGmsCoreVersionForTesting(-1);
        CredManSupportProvider.setupForTesting(
                Build.VERSION_CODES.UPSIDE_DOWN_CAKE, TriState.NOT_SET);
        when(mModeProviderMock.getWebauthnMode(any())).thenReturn(WebauthnMode.APP);
        when(mModeProviderMock.getGlobalWebauthnMode()).thenReturn(WebauthnMode.APP);

        Authenticator.GetCredential_Response callback =
                mock(Authenticator.GetCredential_Response.class);
        GetCredentialOptions options = new GetCredentialOptions();
        options.publicKey = new PublicKeyCredentialRequestOptions();
        mAuthenticator.getCredential(options, callback);

        verify(callback, never()).call(any());
        verify(mFido2CredentialRequestMock).handleGetCredentialRequest(any(), any(), any(), any());
    }

    @Test
    public void testMakeCredential_inactiveFrame() {
        when(mRenderFrameHost.getLifecycleState()).thenReturn(LifecycleState.IN_BACK_FORWARD_CACHE);

        Authenticator.MakeCredential_Response callback =
                mock(Authenticator.MakeCredential_Response.class);
        PublicKeyCredentialCreationOptions options = new PublicKeyCredentialCreationOptions();
        mAuthenticator.makeCredential(options, callback);

        verify(callback).call(eq(AuthenticatorStatus.NOT_ALLOWED_ERROR), any(), any());
        verify(mFido2CredentialRequestMock, never())
                .handleMakeCredentialRequest(any(), any(), any(), any(), any());
    }

    @Test
    public void testGetCredential_inactiveFrame() {
        when(mRenderFrameHost.getLifecycleState()).thenReturn(LifecycleState.IN_BACK_FORWARD_CACHE);

        Authenticator.GetCredential_Response callback =
                mock(Authenticator.GetCredential_Response.class);
        GetCredentialOptions options = new GetCredentialOptions();
        options.publicKey = new PublicKeyCredentialRequestOptions();
        mAuthenticator.getCredential(options, callback);

        ArgumentCaptor<GetCredentialResponse> captor =
                ArgumentCaptor.forClass(GetCredentialResponse.class);
        verify(callback).call(captor.capture());
        assertEquals(
                AuthenticatorStatus.NOT_ALLOWED_ERROR,
                captor.getValue().getGetAssertionResponse().status);

        verify(mFido2CredentialRequestMock, never())
                .handleGetCredentialRequest(any(), any(), any(), any());
    }

    @Test
    public void testClose_destroysBridge() {
        GmsCoreUtils.setGmsCoreVersionForTesting(GmsCoreUtils.GMSCORE_MIN_VERSION);
        GetCredentialOptions options = new GetCredentialOptions();
        options.publicKey = new PublicKeyCredentialRequestOptions();
        options.publicKey.challenge = new byte[] {1, 2, 3};

        mAuthenticator.getCredential(options, mock(Authenticator.GetCredential_Response.class));
        mAuthenticator.close();

        verify(mFido2CredentialRequestMock).destroyBridge();
    }

    @Test
    @EnableFeatures(WebauthnFeatures.WEBAUTHN_ANDROID_DISALLOW_INCOGNITO_CONDITIONAL_CREATE)
    public void testMakeCredential_conditionalCreate_blockedInIncognito() {
        GmsCoreUtils.setGmsCoreVersionForTesting(GmsCoreUtils.GMSCORE_MIN_VERSION);
        GpmBrowserOptionsHelper.setIsIncognitoExtraUntilTearDown(true);

        Authenticator.MakeCredential_Response callback =
                mock(Authenticator.MakeCredential_Response.class);
        PublicKeyCredentialCreationOptions options = new PublicKeyCredentialCreationOptions();
        options.isConditional = true;
        mAuthenticator.makeCredential(options, callback);

        verify(callback).call(eq(AuthenticatorStatus.NOT_ALLOWED_ERROR), any(), any());
        verify(mFido2CredentialRequestMock, never())
                .handleMakeCredentialRequest(any(), any(), any(), any(), any());
        verify(mUkmRecorderNativesMock)
                .recordEventWithMultipleMetrics(
                        eq(mWebContents), eq("WebAuthn.RegisterCompletion"), any());
    }

    @Test
    public void testMakeCredential_conditionalCreate_allowedWhenNotIncognito() {
        GmsCoreUtils.setGmsCoreVersionForTesting(GmsCoreUtils.GMSCORE_MIN_VERSION);
        GpmBrowserOptionsHelper.setIsIncognitoExtraUntilTearDown(false);

        Authenticator.MakeCredential_Response callback =
                mock(Authenticator.MakeCredential_Response.class);
        PublicKeyCredentialCreationOptions options = new PublicKeyCredentialCreationOptions();
        options.isConditional = true;
        mAuthenticator.makeCredential(options, callback);

        verify(callback, never()).call(anyInt(), any(), any());
        verify(mFido2CredentialRequestMock)
                .handleMakeCredentialRequest(any(), any(), any(), any(), any());
    }

    /** Returns the "RequestMode" value of the last UKM event recorded with the given name. */
    private int getLastRecordedRequestMode(String eventName, int expectedEventCount) {
        ArgumentCaptor<UkmRecorder.Metric[]> metricsCaptor =
                ArgumentCaptor.forClass(UkmRecorder.Metric[].class);
        verify(mUkmRecorderNativesMock, times(expectedEventCount))
                .recordEventWithMultipleMetrics(
                        eq(mWebContents), eq(eventName), metricsCaptor.capture());
        UkmRecorder.Metric[] metrics = metricsCaptor.getValue();
        for (UkmRecorder.Metric metric : metrics) {
            if (metric.mName.equals("RequestMode")) {
                return metric.mValue;
            }
        }
        throw new AssertionError("RequestMode metric not found.");
    }

    // The RequestMode tests below trigger requests that are blocked by the embedder. UKM is only
    // recorded when a request completes with an outcome, and since Fido2CredentialRequest is
    // mocked, regular requests never complete. Blocked requests complete synchronously with a
    // BLOCKED_BY_EMBEDDER outcome after the request mode has been determined, which records the
    // UKM event.
    private void makeBlockedCredential(PublicKeyCredentialCreationOptions options) {
        when(mWebauthnBrowserBridgeNativesMock.shouldDisallowCredentialRequest(mRenderFrameHost))
                .thenReturn(true);
        mAuthenticator.makeCredential(options, mock(Authenticator.MakeCredential_Response.class));
    }

    private void getBlockedCredential(GetCredentialOptions options) {
        when(mWebauthnBrowserBridgeNativesMock.shouldDisallowCredentialRequest(mRenderFrameHost))
                .thenReturn(true);
        mAuthenticator.getCredential(options, mock(Authenticator.GetCredential_Response.class));
    }

    @Test
    public void testMakeCredential_modal_reportsModalRequestMode() {
        makeBlockedCredential(new PublicKeyCredentialCreationOptions());

        assertEquals(
                AuthenticationRequestMode.MODAL_WEB_AUTHN,
                getLastRecordedRequestMode("WebAuthn.RegisterCompletion", 1));
    }

    @Test
    public void testMakeCredential_conditional_reportsPasskeyUpgradeRequestMode() {
        PublicKeyCredentialCreationOptions options = new PublicKeyCredentialCreationOptions();
        options.isConditional = true;
        makeBlockedCredential(options);

        assertEquals(
                AuthenticationRequestMode.PASSKEY_UPGRADE,
                getLastRecordedRequestMode("WebAuthn.RegisterCompletion", 1));
    }

    @Test
    public void testMakeCredential_payment_reportsPaymentRequestMode() {
        PublicKeyCredentialCreationOptions options = new PublicKeyCredentialCreationOptions();
        options.isPaymentCredentialCreation = true;
        makeBlockedCredential(options);

        assertEquals(
                AuthenticationRequestMode.PAYMENT,
                getLastRecordedRequestMode("WebAuthn.RegisterCompletion", 1));
    }

    @Test
    public void testGetCredential_conditional_reportsConditionalRequestMode() {
        GetCredentialOptions options = new GetCredentialOptions();
        options.mediation = Mediation.CONDITIONAL;
        getBlockedCredential(options);

        assertEquals(
                AuthenticationRequestMode.CONDITIONAL,
                getLastRecordedRequestMode("WebAuthn.SignCompletion", 1));
    }

    @Test
    public void testMakeCredential_afterConditionalGet_reportsModalRequestMode() {
        GetCredentialOptions getOptions = new GetCredentialOptions();
        getOptions.mediation = Mediation.CONDITIONAL;
        getBlockedCredential(getOptions);
        assertEquals(
                AuthenticationRequestMode.CONDITIONAL,
                getLastRecordedRequestMode("WebAuthn.SignCompletion", 1));

        makeBlockedCredential(new PublicKeyCredentialCreationOptions());

        assertEquals(
                AuthenticationRequestMode.MODAL_WEB_AUTHN,
                getLastRecordedRequestMode("WebAuthn.RegisterCompletion", 1));
    }

    @Test
    public void testMakeCredential_recordsCredentialAlgorithmMetrics() {
        GmsCoreUtils.setGmsCoreVersionForTesting(GmsCoreUtils.GMSCORE_MIN_VERSION);
        final String aggregateHistogram = "WebAuthentication.MakeCredential.CredentialAlgorithm";
        final String fido2Histogram =
                "WebAuthentication.MakeCredential.AndroidFido2.CredentialAlgorithm";
        final String credManHistogram =
                "WebAuthentication.MakeCredential.AndroidCredman.CredentialAlgorithm";
        final String identityCredentialsHistogram =
                "WebAuthentication.MakeCredential.AndroidIdentityCredentials.CredentialAlgorithm";
        final String[] perAuthenticatorHistograms = {
            fido2Histogram, credManHistogram, identityCredentialsHistogram
        };

        int[][] cases = {
            {CredentialRequestResult.ANDROID_FIDO2_SUCCESS, -48, 0},
            {CredentialRequestResult.ANDROID_CRED_MAN_SUCCESS, -7, 1},
            {CredentialRequestResult.ANDROID_IDENTITY_CREDENTIALS_SUCCESS, -7, 2},
            {CredentialRequestResult.ANDROID_FIDO2_LEGACY_SUCCESS, -7, -1},
        };

        for (int[] testCase : cases) {
            int resultType = testCase[0];
            int algo = testCase[1];
            int expectedHistogramIndex = testCase[2];
            HistogramWatcher.Builder watcherBuilder =
                    HistogramWatcher.newBuilder().expectIntRecord(aggregateHistogram, algo);
            for (int i = 0; i < perAuthenticatorHistograms.length; i++) {
                if (i == expectedHistogramIndex) {
                    watcherBuilder.expectIntRecord(perAuthenticatorHistograms[i], algo);
                } else {
                    watcherBuilder.expectNoRecords(perAuthenticatorHistograms[i]);
                }
            }

            HistogramWatcher watcher = watcherBuilder.build();
            doAnswer(
                            invocation -> {
                                MakeCredentialAuthenticatorResponse response =
                                        new MakeCredentialAuthenticatorResponse();
                                response.publicKeyAlgo = algo;
                                RequestMetrics metrics =
                                        new RequestMetrics.Builder()
                                                .setMakeCredentialOutcome(
                                                        MakeCredentialOutcome.SUCCESS)
                                                .setMakeCredentialResult(resultType)
                                                .setMakeCredentialAlgorithm(algo)
                                                .build();
                                mAuthenticator
                                        .getRequestCallback()
                                        .onComplete(
                                                WebauthnRequestResponse.forSuccessfulMakeCredential(
                                                        response, metrics));
                                return null;
                            })
                    .when(mFido2CredentialRequestMock)
                    .handleMakeCredentialRequest(any(), any(), any(), any(), any());

            mAuthenticator.makeCredential(
                    new PublicKeyCredentialCreationOptions(),
                    mock(Authenticator.MakeCredential_Response.class));
            watcher.assertExpected();
        }
    }

    @Test
    public void testGetCredential_recordsAssertionAlgorithmMetrics() {
        GmsCoreUtils.setGmsCoreVersionForTesting(GmsCoreUtils.GMSCORE_MIN_VERSION);
        final String aggregateHistogram = "WebAuthentication.GetAssertion.AssertionAlgorithm";
        final String fido2Histogram =
                "WebAuthentication.GetAssertion.AndroidFido2.AssertionAlgorithm";
        final String credManHistogram =
                "WebAuthentication.GetAssertion.AndroidCredman.AssertionAlgorithm";
        final String phoneHistogram = "WebAuthentication.GetAssertion.Phone.AssertionAlgorithm";
        final String[] perAuthenticatorHistograms = {
            fido2Histogram, credManHistogram, phoneHistogram
        };

        int[][] cases = {
            {CredentialRequestResult.ANDROID_FIDO2_SUCCESS, -48, 0},
            {CredentialRequestResult.ANDROID_CRED_MAN_SUCCESS, -7, 1},
            {CredentialRequestResult.ANDROID_FIDO2_HYBRID_SUCCESS, -7, 2},
            {CredentialRequestResult.ANDROID_FIDO2_LEGACY_SUCCESS, 0, -1},
        };

        for (int[] testCase : cases) {
            int resultType = testCase[0];
            int algo = testCase[1];
            int expectedHistogramIndex = testCase[2];
            HistogramWatcher.Builder watcherBuilder =
                    HistogramWatcher.newBuilder().expectIntRecord(aggregateHistogram, algo);
            for (int i = 0; i < perAuthenticatorHistograms.length; i++) {
                if (i == expectedHistogramIndex) {
                    watcherBuilder.expectIntRecord(perAuthenticatorHistograms[i], algo);
                } else {
                    watcherBuilder.expectNoRecords(perAuthenticatorHistograms[i]);
                }
            }

            HistogramWatcher watcher = watcherBuilder.build();
            doAnswer(
                            invocation -> {
                                GetAssertionAuthenticatorResponse response =
                                        new GetAssertionAuthenticatorResponse();
                                RequestMetrics metrics =
                                        new RequestMetrics.Builder()
                                                .setGetAssertionOutcome(GetAssertionOutcome.SUCCESS)
                                                .setGetAssertionResult(resultType)
                                                .setGetAssertionAlgorithm(algo)
                                                .build();
                                mAuthenticator
                                        .getRequestCallback()
                                        .onComplete(
                                                WebauthnRequestResponse.forSuccessfulGetAssertion(
                                                        response, metrics));
                                return null;
                            })
                    .when(mFido2CredentialRequestMock)
                    .handleGetCredentialRequest(any(), any(), any(), any());

            GetCredentialOptions options = new GetCredentialOptions();
            options.publicKey = new PublicKeyCredentialRequestOptions();
            mAuthenticator.getCredential(options, mock(Authenticator.GetCredential_Response.class));
            watcher.assertExpected();
        }
    }

    @Test
    public void testGetContext_resolvesLiveActivityAcrossMutableContextAndAdopt() {
        when(mModeProviderMock.getWebauthnMode(any())).thenReturn(WebauthnMode.BROWSER);
        when(mModeProviderMock.getGlobalWebauthnMode()).thenReturn(WebauthnMode.NONE);

        Activity initialActivity = Robolectric.buildActivity(Activity.class).create().get();
        Activity swappedActivity = Robolectric.buildActivity(Activity.class).create().get();
        MutableContextWrapper wrapper = new MutableContextWrapper(initialActivity);

        WindowAndroid window = mock(WindowAndroid.class);
        when(window.getContext()).thenReturn(new WeakReference<>(wrapper));
        when(window.getActivity()).thenReturn(new WeakReference<>(initialActivity));
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(window);

        AuthenticatorImpl dynamicAuthenticator =
                new AuthenticatorImpl(
                        /* context= */ null,
                        mWebContents,
                        mIntentSender,
                        /* createConfirmationUiDelegate= */ null,
                        mRenderFrameHost,
                        mTopOrigin);

        assertEquals(initialActivity, dynamicAuthenticator.getContext());

        // Simulates MutableContextWrapper.setBaseContext() while WindowAndroid.getActivity() still
        // holds the original Activity.
        wrapper.setBaseContext(swappedActivity);
        assertEquals(swappedActivity, dynamicAuthenticator.getContext());

        // Simulates moving WebContents to a new WindowAndroid.
        Activity adoptedActivity = Robolectric.buildActivity(Activity.class).create().get();
        WindowAndroid newWindow = mock(WindowAndroid.class);
        when(newWindow.getContext()).thenReturn(new WeakReference<>(adoptedActivity));
        when(newWindow.getActivity()).thenReturn(new WeakReference<>(adoptedActivity));
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(newWindow);
        assertEquals(adoptedActivity, dynamicAuthenticator.getContext());

        // Destroyed WebContents falls back to ApplicationContext.
        when(mWebContents.isDestroyed()).thenReturn(true);
        assertEquals(ContextUtils.getApplicationContext(), dynamicAuthenticator.getContext());

        // Non-null initial context (Chrome) keeps returning the bound context without dynamic
        // resolution.
        assertEquals(ApplicationProvider.getApplicationContext(), mAuthenticator.getContext());
    }

    @Test
    public void testGetContext_skipsDestroyedOrFinishingActivityAndFallsBackToAppContext() {
        when(mModeProviderMock.getWebauthnMode(any())).thenReturn(WebauthnMode.BROWSER);
        when(mModeProviderMock.getGlobalWebauthnMode()).thenReturn(WebauthnMode.NONE);

        Activity destroyedActivity =
                Robolectric.buildActivity(Activity.class).create().destroy().get();
        MutableContextWrapper wrapper =
                new MutableContextWrapper(ApplicationProvider.getApplicationContext());

        WindowAndroid window = mock(WindowAndroid.class);
        when(window.getContext()).thenReturn(new WeakReference<>(wrapper));
        when(window.getActivity()).thenReturn(new WeakReference<>(destroyedActivity));
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(window);

        AuthenticatorImpl authenticator =
                new AuthenticatorImpl(
                        /* context= */ null,
                        mWebContents,
                        mIntentSender,
                        /* createConfirmationUiDelegate= */ null,
                        mRenderFrameHost,
                        mTopOrigin);

        assertEquals(ContextUtils.getApplicationContext(), authenticator.getContext());

        Activity finishingActivity = Robolectric.buildActivity(Activity.class).create().get();
        finishingActivity.finish();
        assertTrue(finishingActivity.isFinishing());
        wrapper.setBaseContext(finishingActivity);
        assertNull(AuthenticatorImpl.resolveActivityContext(window));
        assertEquals(ContextUtils.getApplicationContext(), authenticator.getContext());
    }

    @Test
    public void testGetContext_resetToAppContextWhileInitialActivityAlive_returnsAppContext() {
        when(mModeProviderMock.getWebauthnMode(any())).thenReturn(WebauthnMode.BROWSER);
        when(mModeProviderMock.getGlobalWebauthnMode()).thenReturn(WebauthnMode.NONE);

        Activity initialActivity = Robolectric.buildActivity(Activity.class).create().get();
        assertFalse(initialActivity.isDestroyed());
        MutableContextWrapper wrapper = new MutableContextWrapper(initialActivity);

        WindowAndroid window = mock(WindowAndroid.class);
        when(window.getContext()).thenReturn(new WeakReference<>(wrapper));
        when(window.getActivity()).thenReturn(new WeakReference<>(initialActivity));
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(window);

        AuthenticatorImpl authenticator =
                new AuthenticatorImpl(
                        /* context= */ null,
                        mWebContents,
                        mIntentSender,
                        /* createConfirmationUiDelegate= */ null,
                        mRenderFrameHost,
                        mTopOrigin);
        assertEquals(initialActivity, authenticator.getContext());

        // Simulates detaching a pooled WebView by resetting MutableContextWrapper to
        // ApplicationContext while initialActivity is still alive in the background.
        wrapper.setBaseContext(ApplicationProvider.getApplicationContext());
        assertNull(AuthenticatorImpl.resolveActivityContext(window));
        assertEquals(ContextUtils.getApplicationContext(), authenticator.getContext());

        AuthenticatorImpl.WebViewIntentSender sender =
                new AuthenticatorImpl.WebViewIntentSender(mWebContents);
        assertFalse(sender.showIntent(mock(PendingIntent.class), result -> {}));
        verify(window, never()).showCancelableIntent(any(PendingIntent.class), any(), any());
    }

    private static class RecordingIntentSenderActivity extends Activity {
        final List<IntentSender> mStartedIntentSenders = new ArrayList<>();
        final List<Integer> mStartedRequestCodes = new ArrayList<>();
        boolean mThrowSendIntentException;

        @Override
        public void startIntentSenderForResult(
                IntentSender intent,
                int requestCode,
                @Nullable Intent fillInIntent,
                int flagsMask,
                int flagsValues,
                int extraFlags)
                throws SendIntentException {
            if (mThrowSendIntentException) {
                throw new SendIntentException("failed");
            }
            mStartedIntentSenders.add(intent);
            mStartedRequestCodes.add(requestCode);
        }
    }

    @Test
    public void testWebViewIntentSender_launchesOnLiveActivity() {
        RecordingIntentSenderActivity initialActivity =
                Robolectric.buildActivity(RecordingIntentSenderActivity.class).create().get();
        ActivityController<RecordingIntentSenderActivity> swappedController =
                Robolectric.buildActivity(RecordingIntentSenderActivity.class).create();
        RecordingIntentSenderActivity swappedActivity = swappedController.get();
        RecordingIntentSenderActivity adoptedActivity =
                Robolectric.buildActivity(RecordingIntentSenderActivity.class).create().get();

        MutableContextWrapper wrapper = new MutableContextWrapper(initialActivity);
        ActivityWindowAndroid pooledWindow =
                new ActivityWindowAndroid(
                        wrapper,
                        /* listenToActivityState= */ false,
                        IntentRequestTracker.createFromActivity(initialActivity),
                        /* insetObserver= */ null,
                        /* occlusionTrackingAllowed= */ false);
        ActivityWindowAndroid adoptedWindow =
                new ActivityWindowAndroid(
                        adoptedActivity,
                        /* listenToActivityState= */ false,
                        IntentRequestTracker.createFromActivity(adoptedActivity),
                        /* insetObserver= */ null,
                        /* occlusionTrackingAllowed= */ false);
        MutableContextWrapper prewarmedWrapper =
                new MutableContextWrapper(ApplicationProvider.getApplicationContext());
        WindowAndroid prewarmedWindow =
                new WindowAndroid(prewarmedWrapper, /* occlusionTrackingAllowed= */ false);
        try {
            when(mWebContents.getTopLevelNativeWindow()).thenReturn(pooledWindow);

            PendingIntent pendingIntent = mock(PendingIntent.class);
            IntentSender intentSender = mock(IntentSender.class);
            when(pendingIntent.getIntentSender()).thenReturn(intentSender);

            AuthenticatorImpl.WebViewIntentSender sender =
                    new AuthenticatorImpl.WebViewIntentSender(mWebContents);

            // Swap baseContext on the same ActivityWindowAndroid before getActivity() is called.
            wrapper.setBaseContext(swappedActivity);
            assertTrue(sender.showIntent(pendingIntent, result -> {}));
            assertTrue(initialActivity.mStartedIntentSenders.isEmpty());
            assertEquals(List.of(intentSender), swappedActivity.mStartedIntentSenders);
            assertTrue(swappedActivity.mStartedRequestCodes.get(0) >= 0);

            // Pre-warmed plain WindowAndroid (null tracker) attached via setBaseContext also
            // launches on swappedActivity.
            prewarmedWrapper.setBaseContext(swappedActivity);
            when(mWebContents.getTopLevelNativeWindow()).thenReturn(prewarmedWindow);
            assertTrue(sender.showIntent(pendingIntent, result -> {}));
            assertEquals(
                    List.of(intentSender, intentSender), swappedActivity.mStartedIntentSenders);
            assertTrue(swappedActivity.mStartedRequestCodes.get(1) >= 0);

            // SendIntentException returns false cleanly.
            swappedActivity.mThrowSendIntentException = true;
            assertFalse(sender.showIntent(pendingIntent, result -> {}));
            swappedActivity.mThrowSendIntentException = false;

            // Destroyed Activity returns false.
            swappedController.destroy();
            assertFalse(sender.showIntent(pendingIntent, result -> {}));

            // Adopting into a new WindowAndroid launches on adoptedActivity.
            when(mWebContents.getTopLevelNativeWindow()).thenReturn(adoptedWindow);
            assertTrue(sender.showIntent(pendingIntent, result -> {}));
            assertEquals(List.of(intentSender), adoptedActivity.mStartedIntentSenders);
            assertTrue(adoptedActivity.mStartedRequestCodes.get(0) >= 0);

            // Detached WebView (null top-level window) returns false.
            when(mWebContents.getTopLevelNativeWindow()).thenReturn(null);
            assertFalse(sender.showIntent(pendingIntent, result -> {}));

            // Destroyed WebContents returns false.
            when(mWebContents.getTopLevelNativeWindow()).thenReturn(adoptedWindow);
            when(mWebContents.isDestroyed()).thenReturn(true);
            assertFalse(sender.showIntent(pendingIntent, result -> {}));
            assertEquals(1, adoptedActivity.mStartedIntentSenders.size());
        } finally {
            pooledWindow.destroy();
            adoptedWindow.destroy();
            prewarmedWindow.destroy();
        }
    }

    @Test
    public void testAuthenticatorFactory_usesWebViewIntentSenderAndDynamicContextForWebView() {
        WebContentsStatics.setWebContentsForTesting(mWebContents);
        when(mWebContents.getMainFrame()).thenReturn(mRenderFrameHost);

        Activity initialActivity = Robolectric.buildActivity(Activity.class).create().get();
        Activity swappedActivity = Robolectric.buildActivity(Activity.class).create().get();
        MutableContextWrapper wrapper = new MutableContextWrapper(initialActivity);
        WindowAndroid window = mock(WindowAndroid.class);
        when(window.getContext()).thenReturn(new WeakReference<>(wrapper));
        when(window.getActivity()).thenReturn(new WeakReference<>(initialActivity));
        when(mWebContents.getTopLevelNativeWindow()).thenReturn(window);

        AuthenticatorFactory factory =
                new AuthenticatorFactory(mRenderFrameHost, /* confirmationFactory= */ null);

        // WebView mode uses dynamic context resolution and WebViewIntentSender.
        when(mModeProviderMock.getWebauthnMode(any())).thenReturn(WebauthnMode.BROWSER);
        when(mModeProviderMock.getGlobalWebauthnMode()).thenReturn(WebauthnMode.NONE);
        AuthenticatorImpl webViewAuth = (AuthenticatorImpl) factory.createImpl();
        assertTrue(webViewAuth.getIntentSender() instanceof AuthenticatorImpl.WebViewIntentSender);
        assertEquals(initialActivity, webViewAuth.getContext());
        wrapper.setBaseContext(swappedActivity);
        assertEquals(swappedActivity, webViewAuth.getContext());

        // Chrome mode captures context at bind time and keeps WindowIntentSender.
        wrapper.setBaseContext(initialActivity);
        when(mModeProviderMock.getWebauthnMode(any())).thenReturn(WebauthnMode.CHROME);
        when(mModeProviderMock.getGlobalWebauthnMode()).thenReturn(WebauthnMode.CHROME);
        AuthenticatorImpl chromeAuth = (AuthenticatorImpl) factory.createImpl();
        assertTrue(chromeAuth.getIntentSender() instanceof AuthenticatorImpl.WindowIntentSender);
        assertEquals(initialActivity, chromeAuth.getContext());
        wrapper.setBaseContext(swappedActivity);
        assertEquals(initialActivity, chromeAuth.getContext());
    }
}
