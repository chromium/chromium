// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.webauthn;

import static org.chromium.build.NullUtil.assertNonNull;
import static org.chromium.build.NullUtil.assumeNonNull;
import static org.chromium.components.webauthn.WebauthnLogger.log;
import static org.chromium.components.webauthn.WebauthnLogger.updateLogState;
import static org.chromium.components.webauthn.WebauthnModeProvider.isChrome;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.content.IntentSender.SendIntentException;
import android.os.Bundle;
import android.util.Pair;

import org.chromium.base.Callback;
import org.chromium.base.ContextUtils;
import org.chromium.base.ResettersForTesting;
import org.chromium.base.metrics.RecordHistogram;
import org.chromium.blink.mojom.Authenticator;
import org.chromium.blink.mojom.AuthenticatorStatus;
import org.chromium.blink.mojom.GetCredentialOptions;
import org.chromium.blink.mojom.Mediation;
import org.chromium.blink.mojom.PaymentOptions;
import org.chromium.blink.mojom.PublicKeyCredentialCreationOptions;
import org.chromium.blink.mojom.PublicKeyCredentialReportOptions;
import org.chromium.blink.mojom.WebAuthnClientCapability;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.password_manager.BrowserAssistedLoginType;
import org.chromium.components.ukm.UkmRecorder;
import org.chromium.components.webauthn.cred_man.CredManSupportProvider;
import org.chromium.content_public.browser.LifecycleState;
import org.chromium.content_public.browser.RenderFrameHost;
import org.chromium.content_public.browser.Visibility;
import org.chromium.content_public.browser.WebContents;
import org.chromium.mojo.system.MojoException;
import org.chromium.ui.base.WindowAndroid;
import org.chromium.url.Origin;

import java.util.ArrayList;
import java.util.HashSet;
import java.util.Set;

/** Android implementation of the authenticator.mojom interface. */
@NullMarked
public final class AuthenticatorImpl implements Authenticator, AuthenticationContextProvider {
    private static final String TAG = "AuthenticatorImpl";

    private final @Nullable Context mContext;
    private final @Nullable WebContents mWebContents;
    private final @Nullable FidoIntentSender mIntentSender;
    private final @Nullable RenderFrameHost mRenderFrameHost;
    private final @Nullable CreateConfirmationUiDelegate mCreateConfirmationUiDelegate;

    /**
     * The origin of the request. This may be overridden by an internal request from the browser
     * process. <code>mOrigin</code> will be set when a RenderFrameHost is provided at construction
     * and null otherwise.
     */
    private @Nullable Origin mOrigin;

    /** The origin of the main frame. */
    private final @Nullable Origin mTopOrigin;

    /** The payment information to be added to the "clientDataJson". */
    private @Nullable PaymentOptions mPayment;

    private @Nullable WebauthnRequestCallback mRequestCallback;
    private @Nullable Fido2CredentialRequest mPendingFido2CredentialRequest;
    private final Set<Fido2CredentialRequest> mUnclosedFido2CredentialRequests = new HashSet<>();

    // Information about the request cached here for metric reporting purposes.
    private @AuthenticationRequestMode int mRequestMode = AuthenticationRequestMode.MODAL_WEB_AUTHN;

    // StaticFieldLeak complains that this is a memory leak because
    // `Fido2CredentialRequest` contains a `Context`. But this field is only
    // used in tests so a memory leak is irrelevant.
    @SuppressLint("StaticFieldLeak")
    private static @Nullable Fido2CredentialRequest sFido2CredentialRequestOverrideForTesting;

    /**
     * Builds the Authenticator service implementation.
     *
     * @param context The context of the AndroidWindow that triggered this operation, or null to
     *     resolve the live Activity dynamically from {@code webContents}.
     * @param webContents The WebContents that triggered this operation, used to determine the
     *     WebAuthn mode and visibility. May be null.
     * @param intentSender The interface that will be used to start {@link Intent}s from Play
     *     Services. May only be null for calls that do not go to Play Services such as {@link
     *     #getMatchingCredentialIds()}.
     * @param createConfirmationUiDelegate If not null, is an object that will be called before
     *     creating a credential to show a confirmation UI.
     * @param renderFrameHost The host of the frame that has invoked the API. Null if created
     *     unrelated to a renderer context, and when renderFrameHost is null {@link
     *     #makeCredential()} and {@link #getCredential()} will fail, do not call them.
     * @param topOrigin The origin of the main frame.
     */
    public AuthenticatorImpl(
            @Nullable Context context,
            @Nullable WebContents webContents,
            @Nullable FidoIntentSender intentSender,
            @Nullable CreateConfirmationUiDelegate createConfirmationUiDelegate,
            @Nullable RenderFrameHost renderFrameHost,
            @Nullable Origin topOrigin) {
        assert WebauthnModeProvider.getInstance().getWebauthnMode(webContents) != WebauthnMode.NONE;
        updateLogState();
        log(TAG, "AuthenticatorImpl created");

        mContext = context;
        mWebContents = webContents;
        mIntentSender = intentSender;
        mRenderFrameHost = renderFrameHost;
        mOrigin = mRenderFrameHost == null ? null : mRenderFrameHost.getLastCommittedOrigin();
        mTopOrigin = topOrigin;
        mCreateConfirmationUiDelegate = createConfirmationUiDelegate;
    }

    public static void overrideFido2CredentialRequestForTesting(Fido2CredentialRequest request) {
        Fido2CredentialRequest oldValue = sFido2CredentialRequestOverrideForTesting;
        sFido2CredentialRequestOverrideForTesting = request;
        ResettersForTesting.register(() -> sFido2CredentialRequestOverrideForTesting = oldValue);
    }

    private Fido2CredentialRequest getFido2CredentialRequest() {
        if (sFido2CredentialRequestOverrideForTesting != null) {
            sFido2CredentialRequestOverrideForTesting.setAuthenticationContextProvider(this);
            mUnclosedFido2CredentialRequests.add(sFido2CredentialRequestOverrideForTesting);
            return sFido2CredentialRequestOverrideForTesting;
        }
        Fido2CredentialRequest request = new Fido2CredentialRequest(this);
        mUnclosedFido2CredentialRequests.add(request);
        return request;
    }

    /**
     * Called by InternalAuthenticatorAndroid, which facilitates WebAuthn for processes that
     * originate from the browser process. Since the request is from the browser process, the
     * Relying Party ID may not correspond with the origin of the renderer.
     */
    public void setEffectiveOrigin(Origin origin) {
        mOrigin = origin;
    }

    /**
     * @param payment The payment information to be added to the "clientDataJson". Should be used
     *     only if the user has confirmed the payment information that was displayed to the user.
     */
    public void setPaymentOptions(PaymentOptions payment) {
        mPayment = payment;
    }

    @Override
    public void makeCredential(
            PublicKeyCredentialCreationOptions options, MakeCredential_Response callback) {
        assert mIntentSender != null;
        assert mRenderFrameHost != null;
        WebauthnRequestCallback requestCallback =
                WebauthnRequestCallback.forMakeCredential(callback, this::recordRequestMetrics);
        if (mRequestCallback != null) {
            requestCallback.onComplete(
                    WebauthnRequestResponse.forFailedMakeCredential(
                            AuthenticatorStatus.PENDING_REQUEST,
                            new RequestMetrics.Builder().build()));
            return;
        }
        if (mRenderFrameHost.getLifecycleState() != LifecycleState.ACTIVE) {
            requestCallback.onComplete(
                    WebauthnRequestResponse.forFailedMakeCredential(
                            AuthenticatorStatus.NOT_ALLOWED_ERROR,
                            new RequestMetrics.Builder().build()));
            return;
        }
        log(TAG, "makeCredential");

        if (options.isPaymentCredentialCreation) {
            mRequestMode = AuthenticationRequestMode.PAYMENT;
        } else if (options.isConditional) {
            mRequestMode = AuthenticationRequestMode.PASSKEY_UPGRADE;
        } else {
            mRequestMode = AuthenticationRequestMode.MODAL_WEB_AUTHN;
        }
        mRequestCallback = requestCallback;
        mRequestCallback.setCompletionCallback(this::cleanupRequest);

        if (options.isConditional
                && GpmBrowserOptionsHelper.isIncognito(mRenderFrameHost)
                && WebauthnFeatureMap.getInstance()
                        .isEnabled(
                                WebauthnFeatures
                                        .WEBAUTHN_ANDROID_DISALLOW_INCOGNITO_CONDITIONAL_CREATE)) {
            mRequestCallback.onComplete(
                    WebauthnRequestResponse.forFailedMakeCredential(
                            AuthenticatorStatus.NOT_ALLOWED_ERROR,
                            new RequestMetrics.Builder()
                                    .setMakeCredentialOutcome(
                                            MakeCredentialOutcome.CONDITIONAL_CREATE_FAILURE)
                                    .build()));
            return;
        }

        if (isChrome(mWebContents)
                && WebauthnBrowserBridge.shouldDisallowCredentialRequest(mRenderFrameHost)) {
            mRequestCallback.onComplete(
                    WebauthnRequestResponse.forFailedMakeCredential(
                            AuthenticatorStatus.NOT_ALLOWED_ERROR,
                            new RequestMetrics.Builder()
                                    .setMakeCredentialOutcome(
                                            MakeCredentialOutcome.BLOCKED_BY_EMBEDDER)
                                    .build()));
            return;
        }
        if (!hasCredentialBackend()) {
            mRequestCallback.onComplete(
                    WebauthnRequestResponse.forFailedMakeCredential(
                            AuthenticatorStatus.NOT_IMPLEMENTED,
                            new RequestMetrics.Builder()
                                    .setMakeCredentialOutcome(MakeCredentialOutcome.OTHER_FAILURE)
                                    .build()));
            return;
        }

        if (mWebContents != null && mWebContents.getVisibility() != Visibility.VISIBLE) {
            requestCallback.onComplete(
                    WebauthnRequestResponse.forFailedMakeCredential(
                            AuthenticatorStatus.NOT_FOCUSED, new RequestMetrics.Builder().build()));
            return;
        }

        if (mCreateConfirmationUiDelegate != null && !options.isConditional) {
            if (!mCreateConfirmationUiDelegate.show(
                    () -> continueMakeCredential(options),
                    () -> {
                        if (mRequestCallback == null) {
                            return;
                        }
                        RequestMetrics metrics =
                                new RequestMetrics.Builder()
                                        .setMakeCredentialOutcome(
                                                MakeCredentialOutcome.USER_CANCELLATION)
                                        .setMakeCredentialResult(
                                                CredentialRequestResult.USER_CANCELLED)
                                        .build();
                        mRequestCallback.onComplete(
                                WebauthnRequestResponse.forFailedMakeCredential(
                                        AuthenticatorStatus.NOT_ALLOWED_ERROR, metrics));
                    })) {
                continueMakeCredential(options);
            }
        } else {
            continueMakeCredential(options);
        }
    }

    private void continueMakeCredential(PublicKeyCredentialCreationOptions options) {
        log(TAG, "continueMakeCredential");
        mPendingFido2CredentialRequest = getFido2CredentialRequest();
        mPendingFido2CredentialRequest.handleMakeCredentialRequest(
                options, maybeCreateBrowserOptions(), assertNonNull(mOrigin), mTopOrigin, mPayment);
    }

    private @Nullable Bundle maybeCreateBrowserOptions() {
        if (!isChrome(mWebContents)) {
            return null;
        }
        Bundle browserOptions = GpmBrowserOptionsHelper.createDefaultBrowserOptions();
        GpmBrowserOptionsHelper.addIncognitoExtraToOptions(browserOptions, mRenderFrameHost);
        return browserOptions;
    }

    @Override
    public void getCredential(GetCredentialOptions options, GetCredential_Response callback) {
        assert mIntentSender != null;
        assert mRenderFrameHost != null;
        WebauthnRequestCallback requestCallback =
                WebauthnRequestCallback.forGetCredential(callback, this::recordRequestMetrics);
        if (mRequestCallback != null) {
            requestCallback.onComplete(
                    WebauthnRequestResponse.forFailedGetCredential(
                            AuthenticatorStatus.PENDING_REQUEST,
                            new RequestMetrics.Builder().build()));
            return;
        }
        if (mRenderFrameHost.getLifecycleState() != LifecycleState.ACTIVE) {
            requestCallback.onComplete(
                    WebauthnRequestResponse.forFailedGetCredential(
                            AuthenticatorStatus.NOT_ALLOWED_ERROR,
                            new RequestMetrics.Builder().build()));
            return;
        }
        log(TAG, "getCredential");

        mRequestCallback = requestCallback;
        mRequestCallback.setCompletionCallback(this::cleanupRequest);
        if (mPayment != null) {
            mRequestMode = AuthenticationRequestMode.PAYMENT;
        } else if (options.mediation == Mediation.CONDITIONAL) {
            mRequestMode = AuthenticationRequestMode.CONDITIONAL;
        } else if (options.mediation == Mediation.IMMEDIATE) {
            mRequestMode = AuthenticationRequestMode.IMMEDIATE;
        } else {
            mRequestMode = AuthenticationRequestMode.MODAL_WEB_AUTHN;
        }

        if (isChrome(mWebContents)
                && WebauthnBrowserBridge.shouldDisallowCredentialRequest(mRenderFrameHost)) {
            mRequestCallback.onComplete(
                    WebauthnRequestResponse.forFailedGetCredential(
                            AuthenticatorStatus.NOT_ALLOWED_ERROR,
                            new RequestMetrics.Builder()
                                    .setGetAssertionOutcome(GetAssertionOutcome.BLOCKED_BY_EMBEDDER)
                                    .build()));
            return;
        }

        boolean isPasswordOnlyFlux =
                options.publicKey == null
                        && options.password
                        && options.mediation == Mediation.IMMEDIATE;
        if (!hasCredentialBackend() || (options.publicKey == null && !isPasswordOnlyFlux)) {
            RequestMetrics metrics =
                    new RequestMetrics.Builder()
                            .setGetAssertionOutcome(GetAssertionOutcome.OTHER_FAILURE)
                            .build();
            mRequestCallback.onComplete(
                    WebauthnRequestResponse.forFailedGetCredential(
                            AuthenticatorStatus.NOT_IMPLEMENTED, metrics));
            return;
        }

        if (mWebContents != null
                && options.mediation != Mediation.CONDITIONAL
                && mWebContents.getVisibility() != Visibility.VISIBLE) {
            requestCallback.onComplete(
                    WebauthnRequestResponse.forFailedGetCredential(
                            AuthenticatorStatus.NOT_FOCUSED, new RequestMetrics.Builder().build()));
            return;
        }

        mPendingFido2CredentialRequest = getFido2CredentialRequest();
        mPendingFido2CredentialRequest.handleGetCredentialRequest(
                options, assertNonNull(mOrigin), mTopOrigin, mPayment);
    }

    @Override
    public void report(PublicKeyCredentialReportOptions options, Report_Response callback) {
        log(TAG, "report");

        WebauthnRequestCallback requestCallback = WebauthnRequestCallback.forReport(callback);
        if (mRequestCallback != null) {
            requestCallback.onComplete(
                    WebauthnRequestResponse.forReport(AuthenticatorStatus.PENDING_REQUEST));
            return;
        }

        mRequestCallback = requestCallback;
        mRequestCallback.setCompletionCallback(this::cleanupRequest);

        mPendingFido2CredentialRequest = getFido2CredentialRequest();
        mPendingFido2CredentialRequest.handleReportRequest(options, assertNonNull(mOrigin));
    }

    private boolean couldSupportConditionalMediation() {
        return GmsCoreUtils.isWebauthnSupported() && isChrome(mWebContents);
    }

    /**
     * Returns whether there is a backend that can serve requests from this WebContents. Chrome uses
     * GMSCore. Other embedders, e.g. WebView, cannot receive activity results, so they need either
     * Android Credential Manager or a GMSCore that can respond via ResultReceiver.
     */
    private boolean hasCredentialBackend() {
        if (isChrome(mWebContents)) {
            return GmsCoreUtils.isWebauthnSupported();
        }
        return (GmsCoreUtils.isWebauthnSupported() && GmsCoreUtils.isResultReceiverSupported())
                || CredManSupportProvider.getCredManSupportForWebView() != CredManSupport.DISABLED;
    }

    @Override
    public void isUserVerifyingPlatformAuthenticatorAvailable(
            final IsUserVerifyingPlatformAuthenticatorAvailable_Response callback) {
        log(TAG, "isUserVerifyingPlatformAuthenticatorAvailable");
        IsUserVerifyingPlatformAuthenticatorAvailable_Response decoratedCallback =
                (isUvpaa) -> {
                    RecordHistogram.recordBooleanHistogram(
                            "WebAuthentication.IsUVPlatformAuthenticatorAvailable2", isUvpaa);
                    callback.call(isUvpaa);
                };

        if (!hasCredentialBackend()) {
            decoratedCallback.call(false);
            return;
        }

        getFido2CredentialRequest()
                .handleIsUserVerifyingPlatformAuthenticatorAvailableRequest(
                        isUvpaa -> decoratedCallback.call(isUvpaa));
    }

    @Override
    public void getClientCapabilities(final GetClientCapabilities_Response callback) {
        log(TAG, "getClientCapabilities");
        ArrayList<WebAuthnClientCapability> capabilities = new ArrayList<>();
        capabilities.add(
                createWebAuthnClientCapability(
                        AuthenticatorConstants.CAPABILITY_RELATED_ORIGINS, true));
        // This assumes GMSCore is available and up-to-date, hence this should report "true". This
        // assumption should be revisited if it proves insufficient.
        capabilities.add(
                createWebAuthnClientCapability(
                        AuthenticatorConstants.CAPABILITY_HYBRID_TRANSPORT, true));
        // passkeyPlatformAuthenticator is supported if (IsUVPAA OR hybridTransport) is supported.
        // Since we assume that hybridTransport is always true on Android,
        // passkeyPlatformAuthenticator is also always true.
        capabilities.add(
                createWebAuthnClientCapability(AuthenticatorConstants.CAPABILITY_PPAA, true));

        if (!hasCredentialBackend()) {
            capabilities.add(
                    createWebAuthnClientCapability(
                            AuthenticatorConstants.CAPABILITY_CONDITIONAL_GET, false));
            capabilities.add(
                    createWebAuthnClientCapability(
                            AuthenticatorConstants.CAPABILITY_CONDITIONAL_CREATE, false));
            capabilities.add(
                    createWebAuthnClientCapability(AuthenticatorConstants.CAPABILITY_UVPAA, false));
            capabilities.add(
                    createWebAuthnClientCapability(
                            AuthenticatorConstants.CAPABILITY_IMMEDIATE_GET, false));
            capabilities.add(
                    createWebAuthnClientCapability(
                            AuthenticatorConstants.CAPABILITY_SIGNAL_ALL_ACCEPTED_CREDENTIALS,
                            false));
            capabilities.add(
                    createWebAuthnClientCapability(
                            AuthenticatorConstants.CAPABILITY_SIGNAL_CURRENT_USER_DETAILS, false));
            capabilities.add(
                    createWebAuthnClientCapability(
                            AuthenticatorConstants.CAPABILITY_SIGNAL_UNKNOWN_CREDENTIAL, false));
            callback.call(capabilities.toArray(new WebAuthnClientCapability[0]));
            return;
        }

        getFido2CredentialRequest()
                .handleIsUserVerifyingPlatformAuthenticatorAvailableRequest(
                        isUvpaa -> {
                            capabilities.add(
                                    createWebAuthnClientCapability(
                                            AuthenticatorConstants.CAPABILITY_CONDITIONAL_GET,
                                            couldSupportConditionalMediation() && isUvpaa));
                            capabilities.add(
                                    createWebAuthnClientCapability(
                                            AuthenticatorConstants.CAPABILITY_UVPAA, isUvpaa));
                            capabilities.add(
                                    createWebAuthnClientCapability(
                                            AuthenticatorConstants.CAPABILITY_CONDITIONAL_CREATE,
                                            isUvpaa && couldSupportConditionalMediation()));
                            capabilities.add(
                                    createWebAuthnClientCapability(
                                            AuthenticatorConstants.CAPABILITY_IMMEDIATE_GET,
                                            isUvpaa));
                            capabilities.add(
                                    createWebAuthnClientCapability(
                                            AuthenticatorConstants
                                                    .CAPABILITY_SIGNAL_ALL_ACCEPTED_CREDENTIALS,
                                            isUvpaa));
                            capabilities.add(
                                    createWebAuthnClientCapability(
                                            AuthenticatorConstants
                                                    .CAPABILITY_SIGNAL_CURRENT_USER_DETAILS,
                                            isUvpaa));
                            capabilities.add(
                                    createWebAuthnClientCapability(
                                            AuthenticatorConstants
                                                    .CAPABILITY_SIGNAL_UNKNOWN_CREDENTIAL,
                                            isUvpaa));
                            callback.call(capabilities.toArray(new WebAuthnClientCapability[0]));
                        });
    }

    // Helper function to create WebAuthnClientCapability instances
    private WebAuthnClientCapability createWebAuthnClientCapability(
            String name, boolean supported) {
        WebAuthnClientCapability capability = new WebAuthnClientCapability();
        capability.name = name;
        capability.supported = supported;
        return capability;
    }

    /**
     * Retrieves the set of credentials for the given relying party, and filters them to match the
     * given input credential IDs. Optionally, may also filter the credentials to only return those
     * that are marked as third-party payment enabled.
     *
     * <p>Because this functionality does not participate in the normal WebAuthn UI flow and is
     * idempotent at the Fido2 layer, it does not adhere to the 'one call at a time' logic used for
     * the create/get methods.
     */
    public void getMatchingCredentialIds(
            String relyingPartyId,
            byte[][] credentialIds,
            boolean requireThirdPartyPayment,
            GetMatchingCredentialIdsDelegate.ResponseCallback callback) {
        log(TAG, "getMatchingCredentialIds");

        GetMatchingCredentialIdsDelegate.getInstance()
                .getMatchingCredentialIds(
                        this, relyingPartyId, credentialIds, requireThirdPartyPayment, callback);
    }

    @Override
    public void isConditionalMediationAvailable(
            final IsConditionalMediationAvailable_Response callback) {
        log(TAG, "isConditionalMediationAvailable");
        if (!couldSupportConditionalMediation()) {
            callback.call(false);
            return;
        }

        // If the gmscore and chromium versions are out of sync for some reason, this method will
        // return true but chrome will ignore conditional requests. Android surfaces only platform
        // credentials on conditional requests, use IsUVPAA as a proxy for availability.
        getFido2CredentialRequest()
                .handleIsUserVerifyingPlatformAuthenticatorAvailableRequest(
                        isUvpaa -> callback.call(isUvpaa));
    }

    @Override
    public void cancel() {
        log(TAG, "cancel");
        // This is not implemented for anything other than getAssertion requests, since there is
        // no way to cancel a request that has already triggered GMSCore or CredMan UI. Get
        // requests can be cancelled in situations such as while pending credential enumeration.
        if (mRequestCallback == null
                || mRequestCallback.getCallbackType()
                        != WebauthnRequestCallback.CallbackType.GET_CREDENTIAL) {
            return;
        }

        assumeNonNull(mPendingFido2CredentialRequest);
        mPendingFido2CredentialRequest.cancelGetAssertion();
    }

    private static @Nullable String authenticatorNameForAlgorithmMetric(
            @Nullable @CredentialRequestResult Integer result) {
        if (result == null) {
            return null;
        }
        return switch (result) {
            case CredentialRequestResult.ANDROID_FIDO2_SUCCESS -> "AndroidFido2";
            case CredentialRequestResult.ANDROID_CRED_MAN_SUCCESS -> "AndroidCredman";
            case CredentialRequestResult.ANDROID_IDENTITY_CREDENTIALS_SUCCESS ->
                    "AndroidIdentityCredentials";
            case CredentialRequestResult.ANDROID_FIDO2_HYBRID_SUCCESS -> "Phone";
            default -> null;
        };
    }

    private static void recordAlgorithmMetric(
            String requestType,
            String metricName,
            @Nullable @CredentialRequestResult Integer result,
            int algorithm) {
        RecordHistogram.recordSparseHistogram(
                "WebAuthentication." + requestType + "." + metricName, algorithm);
        String authenticator = authenticatorNameForAlgorithmMetric(result);
        if (authenticator != null) {
            RecordHistogram.recordSparseHistogram(
                    "WebAuthentication." + requestType + "." + authenticator + "." + metricName,
                    algorithm);
        }
    }

    /** Records metrics at the request's completion time. */
    private void recordRequestMetrics(RequestMetrics result) {
        log(TAG, "recordRequestMetrics");
        // mWebContents can be null in tests.
        if (mWebContents == null || !isChrome(mWebContents)) {
            return;
        }

        if (result.getGetAssertionResult() != null) {
            RecordHistogram.recordEnumeratedHistogram(
                    "WebAuthentication.GetAssertion.Result",
                    result.getGetAssertionResult(),
                    CredentialRequestResult.MAX_VALUE + 1);
        }
        if (result.getGetAssertionAlgorithm() != null) {
            recordAlgorithmMetric(
                    "GetAssertion",
                    "AssertionAlgorithm",
                    result.getGetAssertionResult(),
                    result.getGetAssertionAlgorithm());
        }
        if (result.getMakeCredentialResult() != null) {
            RecordHistogram.recordEnumeratedHistogram(
                    "WebAuthentication.MakeCredential.Result",
                    result.getMakeCredentialResult(),
                    CredentialRequestResult.MAX_VALUE + 1);
        }
        if (result.getMakeCredentialAlgorithm() != null) {
            recordAlgorithmMetric(
                    "MakeCredential",
                    "CredentialAlgorithm",
                    result.getMakeCredentialResult(),
                    result.getMakeCredentialAlgorithm());
        }
        if (result.getBrowserAssistedLoginType() != null) {
            RecordHistogram.recordEnumeratedHistogram(
                    "PasswordManager.BrowserAssistedLogin.Type",
                    result.getBrowserAssistedLoginType(),
                    BrowserAssistedLoginType.MAX_VALUE + 1);
        }

        Integer resultMetricValue = null;
        String event;
        String resultMetricName;
        if (mRequestCallback != null
                && mRequestCallback.getCallbackType()
                        == WebauthnRequestCallback.CallbackType.GET_CREDENTIAL) {
            resultMetricValue = result.getGetAssertionOutcome();
            event = "WebAuthn.SignCompletion";
            resultMetricName = "SignCompletionResult";
        } else if (mRequestCallback != null
                && mRequestCallback.getCallbackType()
                        == WebauthnRequestCallback.CallbackType.MAKE_CREDENTIAL) {
            resultMetricValue = result.getMakeCredentialOutcome();
            event = "WebAuthn.RegisterCompletion";
            resultMetricName = "RegisterCompletionResult";
        } else {
            return;
        }

        if (resultMetricValue == null) {
            return;
        }

        new UkmRecorder(mWebContents, event)
                .addMetric(resultMetricName, resultMetricValue)
                .addMetric("RequestMode", mRequestMode)
                .record();
    }

    private void cleanupRequest() {
        mRequestCallback = null;
        mPendingFido2CredentialRequest = null;
    }

    @Override
    public void close() {
        log(TAG, "close");
        mUnclosedFido2CredentialRequests.forEach(Fido2CredentialRequest::destroyBridge);
        mUnclosedFido2CredentialRequests.clear();
        cleanupRequest();
    }

    @Override
    public void onConnectionError(MojoException e) {
        close();
    }

    private static boolean isActivityUsable(@Nullable Activity activity) {
        return activity != null && !activity.isDestroyed() && !activity.isFinishing();
    }

    /** Resolves a live {@link Activity} from {@code window}, unwrapping context wrappers. */
    static @Nullable Activity resolveActivityContext(@Nullable WindowAndroid window) {
        if (window == null) {
            return null;
        }
        Context windowContext = window.getContext().get();
        if (windowContext != null) {
            Activity activity = ContextUtils.activityFromContext(windowContext);
            return isActivityUsable(activity) ? activity : null;
        }
        Activity activity = window.getActivity().get();
        return isActivityUsable(activity) ? activity : null;
    }

    @Override
    public @Nullable Context getContext() {
        if (mContext != null) {
            return mContext;
        }
        if (mWebContents != null && !mWebContents.isDestroyed()) {
            Activity liveActivity = resolveActivityContext(mWebContents.getTopLevelNativeWindow());
            if (liveActivity != null) {
                return liveActivity;
            }
        }
        return ContextUtils.getApplicationContext();
    }

    @Override
    public @Nullable RenderFrameHost getRenderFrameHost() {
        return mRenderFrameHost;
    }

    @Override
    public FidoIntentSender getIntentSender() {
        assert mIntentSender != null;
        return mIntentSender;
    }

    @Override
    public @Nullable WebContents getWebContents() {
        return mWebContents;
    }

    @Override
    public @Nullable WebauthnRequestCallback getRequestCallback() {
        return mRequestCallback;
    }

    /** Implements {@link IntentSender} using a {@link WindowAndroid}. */
    public static class WindowIntentSender implements FidoIntentSender {
        private final @Nullable WindowAndroid mWindow;

        WindowIntentSender(@Nullable WindowAndroid window) {
            mWindow = window;
        }

        @Override
        public boolean showIntent(
                PendingIntent intent, Callback<Pair<Integer, @Nullable Intent>> callback) {
            return mWindow != null
                    && mWindow.getActivity().get() != null
                    && mWindow.showCancelableIntent(intent, new CallbackWrapper(callback), null)
                            != WindowAndroid.START_INTENT_FAILURE;
        }

        private static class CallbackWrapper implements WindowAndroid.IntentCallback {
            private final Callback<Pair<Integer, @Nullable Intent>> mCallback;

            CallbackWrapper(Callback<Pair<Integer, @Nullable Intent>> callback) {
                mCallback = callback;
            }

            @Override
            public void onIntentCompleted(int resultCode, @Nullable Intent data) {
                mCallback.onResult(new Pair<>(resultCode, data));
            }
        }
    }

    /**
     * Implements {@link FidoIntentSender} for WebView by launching directly from the live {@link
     * Activity}. WebView FIDO2 requests receive responses via {@code ResultReceiver} rather than
     * {@link Activity#onActivityResult}, and launching via {@code startIntentSenderForResult} with
     * a non-negative request code keeps {@link Activity#getCallingActivity()} populated.
     */
    static class WebViewIntentSender implements FidoIntentSender {
        // Non-negative request code (matching IntentRequestTrackerImpl's prefix) so Android
        // populates getCallingActivity() for the target PendingIntent.
        private static final int WEBVIEW_INTENT_REQUEST_CODE = 1000;

        private final WebContents mWebContents;

        WebViewIntentSender(WebContents webContents) {
            mWebContents = webContents;
        }

        @Override
        public boolean showIntent(
                PendingIntent intent, Callback<Pair<Integer, @Nullable Intent>> callback) {
            if (mWebContents.isDestroyed()) {
                return false;
            }
            Activity liveActivity = resolveActivityContext(mWebContents.getTopLevelNativeWindow());
            if (liveActivity == null) {
                return false;
            }
            try {
                liveActivity.startIntentSenderForResult(
                        intent.getIntentSender(),
                        WEBVIEW_INTENT_REQUEST_CODE,
                        new Intent(),
                        0,
                        0,
                        0);
            } catch (SendIntentException e) {
                return false;
            }
            return true;
        }
    }
}
