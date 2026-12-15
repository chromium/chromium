// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/android_autofill/browser/android_autofill_features.h"

#include <jni.h>

#include <array>

#include "base/compiler_specific.h"
#include "base/feature_list.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/android_autofill/browser/jni_headers_features/AndroidAutofillFeatures_jni.h"

namespace autofill::features {

namespace {

constexpr std::array kFeaturesExposedToJava = {
    &kAndroidAutofillLazyFrameworkWrapper,
    &kAndroidAutofillImprovedVisibilityDetection,
    &kAndroidAutofillFieldsUpdatedOnSelect,
    &kAndroidAutofillSuppressOffscreenDatalist,
    &kAndroidAutofillIncludeAddressSelectOptionValues,
    &kAndroidAutofillRefetchManagerIfDisabled,
    &kAndroidAutofillFetchServiceInfoAsync,
};

}  // namespace

// If enabled, the AutofillManagerWrapper class will not be initialized when the
// AutofillProvider Java class is initialized. Some apps do not use Autofill at
// all, yet they incur the latency cost of initializing the wrapper. This
// experiment tests whether lazily initializing the wrapper will cause any
// issues.
BASE_FEATURE(kAndroidAutofillLazyFrameworkWrapper,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, an additional custom "visible" attribute in each node's HtmlInfo
// is set and sent to the framework.
BASE_FEATURE(kAndroidAutofillImprovedVisibilityDetection,
             base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, the iframe security policy gets Chrome's predicted type, rather
// than UNKNOWN_TYPE, for filled cardholder name and expiration date fields in
// the main frame whose values look like such values. Like in Chrome, this lets
// them be filled when the user fills from a cross-origin payment iframe.
BASE_FEATURE(kAndroidAutofillFillNonSensitiveCardFieldsInMainFrame,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, fields are updated whenever a user interacts with a <select>.
// TODO(crbug.com/502346855): Remove in M157 or later.
BASE_FEATURE(kAndroidAutofillFieldsUpdatedOnSelect,
             base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, datalist popups are suppressed when the field is outside the
// container view's visible bounds.
BASE_FEATURE(kAndroidAutofillSuppressOffscreenDatalist,
             base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, state and country <select> elements whose option values include
// distinct non-numeric values include both display texts and non-numeric option
// values in ViewStructure.setAutofillOptions(), and AutofillRequest maps
// indices from either range back to the corresponding option value.
BASE_FEATURE(kAndroidAutofillIncludeAddressSelectOptionValues,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, `AutofillProvider` fetches the `AutofillManager` from its context
// again when the current one is disabled, or when the context now wraps a
// different `Activity` than the one the current `AutofillManager` came from.
// This lets autofill work in WebViews that were created with a context that
// has no `Activity` behind it and later moved to an `Activity`, or that apps
// retain across `Activity` recreation, e.g. with
// `MutableContextWrapper.setBaseContext()`.
BASE_FEATURE(kAndroidAutofillRefetchManagerIfDisabled,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, skips suppressing the keyboard for prefill bottom sheets on
// Android 16+ (where `showAutofillDialog()` is deprecated and always returns
// false) and when the form's field IDs no longer match the cached prefill
// form. This is a kill switch.
BASE_FEATURE(kAndroidAutofillSkipPrefillKeyboardSuppression,
             base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, never suppresses the keyboard for prefill bottom sheets, on any
// Android version and even if the bottom sheet is shown. Keyboard suppression
// for CredMan is not affected.
BASE_FEATURE(kAndroidAutofillDisablePrefillKeyboardSuppression,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, `AutofillManagerWrapper` queries
// `AutofillManager.getAutofillServiceComponentName()` on a background thread
// instead of blocking the UI thread in its constructor.
BASE_FEATURE(kAndroidAutofillFetchServiceInfoAsync,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, no Android Autofill session is started and no prefill request is
// sent on pages whose main frame was loaded with a certificate error, e.g.
// after the user proceeded through an SSL interstitial. This matches Chrome's
// password manager. This is a kill switch.
BASE_FEATURE(kAndroidAutofillBlockOnCertificateError,
             base::FEATURE_ENABLED_BY_DEFAULT);

static int64_t JNI_AndroidAutofillFeatures_GetFeature(JNIEnv* env,
                                                      int32_t ordinal) {
  return reinterpret_cast<int64_t>(kFeaturesExposedToJava[ordinal]);
}

}  // namespace autofill::features

DEFINE_JNI(AndroidAutofillFeatures)
