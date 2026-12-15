// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PAYMENTS_CONTENT_ANDROID_PAYMENT_FEATURE_MAP_H_
#define COMPONENTS_PAYMENTS_CONTENT_ANDROID_PAYMENT_FEATURE_MAP_H_

#include "base/feature_list.h"

namespace payments {
namespace android {

// Android only payment features in alphabetical order:

// If enabled, remove the deprecated parameters from the intents that are sent
// to Android payment apps.
BASE_DECLARE_FEATURE(kAndroidPaymentIntentsOmitDeprecatedParameters);

// If enabled, use Android intents for the following payment methods:
// - https://google.com/pay
// - https://pay.google.com/authentication.
BASE_DECLARE_FEATURE(kGooglePayViaAndroidIntents);

// If enabled, then the web merchant origin and web wallet parameters will be
// omitted from the isReadyToPayRequest. See: https://crbug.com/1406655.
BASE_DECLARE_FEATURE(kOmitParametersInReadyToPay);

// If enabled, the payment details update service reconnects to the Android
// payment app when the connection is lost unexpectedly.
BASE_DECLARE_FEATURE(kReconnectOnLostConnectionToUpdatePaymentDetailsService);

// If enabled, browser bound keys for Secure Payment Confirmation can be stored
// in a Trusted Execution Environment (TEE) on Android 12+ devices without
// StrongBox (and on Android 10-11 if the PreS flag below is also enabled).
BASE_DECLARE_FEATURE(kSecurePaymentConfirmationBbksAllowTeeStorage);

// If enabled alongside kSecurePaymentConfirmationBbksAllowTeeStorage, browser
// bound keys for Secure Payment Confirmation can also be stored in a Trusted
// Execution Environment (TEE) on Android 10-11 devices without StrongBox.
BASE_DECLARE_FEATURE(kSecurePaymentConfirmationBbksAllowTeeStoragePreS);

// If enabled, then Clank displays an alert dialog with the content of the
// IS_READY_TO_PAY intent, whenever Clank fires this intent.
BASE_DECLARE_FEATURE(kShowReadyToPayDebugInfo);

// If enabled, surface the wallet error code from payment app response intents
// in the payment error message.
BASE_DECLARE_FEATURE(kSurfaceWalletErrorCodeFromIntent);

// If enabled, PaymentRequest looks up the UPDATE_PAYMENT_DETAILS intent filter
// in the payment app.
BASE_DECLARE_FEATURE(kUpdatePaymentDetailsIntentFilterInPaymentApp);

}  // namespace android
}  // namespace payments

#endif  // COMPONENTS_PAYMENTS_CONTENT_ANDROID_PAYMENT_FEATURE_MAP_H_
