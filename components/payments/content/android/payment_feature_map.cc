// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/payments/content/android/payment_feature_map.h"

#include <jni.h>

#include "base/android/feature_map.h"
#include "base/feature_list.h"
#include "base/no_destructor.h"
#include "components/payments/core/features.h"
#include "content/public/common/content_features.h"
#include "third_party/blink/public/common/features_generated.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/payments/content/android/feature_list_jni/PaymentFeatureMap_jni.h"

namespace payments::android {
namespace {

// Array of payment features exposed through the Java PaymentFeatureList API.
// Entries in this array refer to features defined in
// components/payments/core/features.h,
// content/public/common/content_features.h,
// third_party/blink/public/common/features_generated.h, or the .h file (for
// Android only features).
const base::Feature* const kFeaturesExposedToJava[] = {
    &::features::kServiceWorkerPaymentApps,
    &::features::kWebPayments,
    &::features::kSecurePaymentConfirmation,
    &features::kAppStoreBilling,
    &features::kAppStoreBillingDebug,
    &features::kDelayNativePaymentAppScrimShow,
    &features::kEnforceFullDelegation,
    &features::kWebPaymentsExperimentalFeatures,
    &features::kWebPaymentsSingleAppUiSkip,
    &features::kPaymentHandlerDialogUseInitiatorInUrlLoad,
    &features::kPaymentHandlerDialogUseFrameOriginAsInitiator,
    &features::kPaymentHandlerDynamicCustomSize,
    &features::kPaymentRequestRejectOpaqueOrigins,
    &kAndroidPaymentIntentsOmitDeprecatedParameters,
    &kGooglePayViaAndroidIntents,
    &kOmitParametersInReadyToPay,
    &kReconnectOnLostConnectionToUpdatePaymentDetailsService,
    &kSecurePaymentConfirmationBbksAllowTeeStorage,
    &kSecurePaymentConfirmationBbksAllowTeeStoragePreS,
    &kShowReadyToPayDebugInfo,
    &kSurfaceWalletErrorCodeFromIntent,
    &kUpdatePaymentDetailsIntentFilterInPaymentApp,
};

// static
base::android::FeatureMap* GetFeatureMap() {
  static base::NoDestructor<base::android::FeatureMap> kFeatureMap(
      kFeaturesExposedToJava);
  return kFeatureMap.get();
}

}  // namespace

static int64_t JNI_PaymentFeatureMap_GetNativeMap(JNIEnv* env) {
  return reinterpret_cast<int64_t>(GetFeatureMap());
}

// Android only features.
BASE_FEATURE(kAndroidPaymentIntentsOmitDeprecatedParameters,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kGooglePayViaAndroidIntents, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kOmitParametersInReadyToPay, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kReconnectOnLostConnectionToUpdatePaymentDetailsService,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kSecurePaymentConfirmationBbksAllowTeeStorage,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kSecurePaymentConfirmationBbksAllowTeeStoragePreS,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kShowReadyToPayDebugInfo, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kSurfaceWalletErrorCodeFromIntent,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kUpdatePaymentDetailsIntentFilterInPaymentApp,
             base::FEATURE_ENABLED_BY_DEFAULT);

}  // namespace payments::android

DEFINE_JNI(PaymentFeatureMap)
