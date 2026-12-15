// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.payments;

import org.jni_zero.JNINamespace;

import org.chromium.build.annotations.NullMarked;

/**
 * Exposes payment specific features to java since files in org.chromium.components.payments cannot
 * depend on org.chromium.chrome.browser.flags.ChromeFeatureList.
 *
 * <p>Features listed here should be also registered in kFeaturesExposedToJava in
 * components/payments/content/android/payment_feature_map.cc
 */
@JNINamespace("payments::android")
@NullMarked
public abstract class PaymentFeatureList {
    /** Alphabetical: */
    public static final String ANDROID_PAYMENT_INTENTS_OMIT_DEPRECATED_PARAMETERS =
            "AndroidPaymentIntentsOmitDeprecatedParameters";

    public static final String DELAY_NATIVE_PAYMENT_APP_SCRIM_SHOW =
            "DelayNativePaymentAppScrimShow";
    public static final String ENFORCE_FULL_DELEGATION = "EnforceFullDelegation";
    public static final String GOOGLE_PAY_VIA_ANDROID_INTENTS = "GooglePayViaAndroidIntents";
    public static final String OMIT_PARAMETERS_IN_READY_TO_PAY = "OmitParametersInReadyToPay";
    public static final String RECONNECT_ON_LOST_CONNECTION_TO_UPDATE_PAYMENT_DETAILS_SERVICE =
            "ReconnectOnLostConnectionToUpdatePaymentDetailsService";
    public static final String SERVICE_WORKER_PAYMENT_APPS = "ServiceWorkerPaymentApps";
    public static final String SHOW_READY_TO_PAY_DEBUG_INFO = "ShowReadyToPayDebugInfo";
    public static final String SURFACE_WALLET_ERROR_CODE_FROM_INTENT =
            "SurfaceWalletErrorCodeFromIntent";
    public static final String UPDATE_PAYMENT_DETAILS_INTENT_FILTER_IN_PAYMENT_APP =
            "UpdatePaymentDetailsIntentFilterInPaymentApp";
    public static final String WEB_PAYMENTS = "WebPayments";
    public static final String WEB_PAYMENTS_APP_STORE_BILLING = "AppStoreBilling";
    public static final String WEB_PAYMENTS_APP_STORE_BILLING_DEBUG = "AppStoreBillingDebug";
    public static final String WEB_PAYMENTS_EXPERIMENTAL_FEATURES =
            "WebPaymentsExperimentalFeatures";
    public static final String WEB_PAYMENTS_SINGLE_APP_UI_SKIP = "WebPaymentsSingleAppUiSkip";
    public static final String PAYMENT_REQUEST_ENFORCE_LNA_WITH_CLIENT_SECURITY_STATE =
            "PaymentRequestEnforceLNAWithClientSecurityState";
    public static final String PAYMENT_REQUEST_REJECT_OPAQUE_ORIGINS =
            "PaymentRequestRejectOpaqueOrigins";
    public static final String PAYMENT_HANDLER_DIALOG_USE_FRAME_ORIGIN_AS_INITIATOR =
            "PaymentHandlerDialogUseFrameOriginAsInitiator";
    public static final String PAYMENT_HANDLER_DIALOG_USE_INITIATOR_IN_URL_LOAD =
            "PaymentHandlerDialogUseInitiatorInUrlLoad";
    public static final String PAYMENT_HANDLER_DYNAMIC_CUSTOM_SIZE =
            "PaymentHandlerDynamicCustomSize";
    public static final String SECURE_PAYMENT_CONFIRMATION = "SecurePaymentConfirmationBrowser";
    public static final String SECURE_PAYMENT_CONFIRMATION_BBKS_ALLOW_TEE_STORAGE =
            "SecurePaymentConfirmationBbksAllowTeeStorage";
    public static final String SECURE_PAYMENT_CONFIRMATION_BBKS_ALLOW_TEE_STORAGE_PRE_S =
            "SecurePaymentConfirmationBbksAllowTeeStoragePreS";
    public static final String THREE_D_SECURE_TELEMETRY = "ThreeDSecureTelemetry";

    /**
     * Returns whether the specified feature is enabled or not.
     *
     * <p>Note: Features queried through this API must be added to the kFeaturesExposedToJava array
     * in components/payments/content/android/payment_feature_map.cc.
     *
     * @param featureName The name of the feature to query.
     * @return Whether the feature is enabled or not.
     */
    public static boolean isEnabled(String featureName) {
        return PaymentFeatureMap.isEnabled(featureName);
    }

    /**
     * Returns whether the specified feature or experimental features are enabled.
     *
     * <p>Note: Features queried through this API must be added to the kFeaturesExposedToJava array
     * in components/payments/content/android/payment_feature_map.cc.
     *
     * @param featureName The name of the feature to query.
     * @return true when either the specified feature or {@code WEB_PAYMENTS_EXPERIMENTAL_FEATURES}
     *     is enabled.
     */
    public static boolean isEnabledOrExperimentalFeaturesEnabled(String featureName) {
        return isEnabled(WEB_PAYMENTS_EXPERIMENTAL_FEATURES) || isEnabled(featureName);
    }
}
