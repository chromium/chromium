// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stdint.h>

#include <cstring>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/android/jni_string.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/tag_converters.h"
#include "base/types/optional_util.h"
#include "components/payments/content/android/byte_buffer_helper.h"
#include "components/payments/content/payment_request_converter.h"
#include "components/payments/content/secure_payment_confirmation_validation.h"
#include "components/payments/core/payment_details.h"
#include "components/payments/core/payment_details_validation.h"
#include "components/payments/core/payments_validators.h"
#include "third_party/blink/public/mojom/payments/payment_request.mojom.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/origin.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/payments/content/android/jni_headers/PaymentValidator_jni.h"

namespace payments {

static bool JNI_PaymentValidator_ValidatePaymentDetailsAndroid(
    JNIEnv* env,
    jni_zero::JavaRef<JByteBuffer> buffer) {
  mojom::PaymentDetailsPtr details;
  auto span = base::android::JavaByteBufferToSpan(env, buffer);
  if (!mojom::PaymentDetails::Deserialize(span.data(), span.size(), &details)) {
    return false;
  }
  std::string unused_error_message;
  return ValidatePaymentDetails(ConvertPaymentDetails(details),
                                &unused_error_message);
}

static bool JNI_PaymentValidator_ValidatePaymentValidationErrorsAndroid(
    JNIEnv* env,
    jni_zero::JavaRef<JByteBuffer> buffer) {
  mojom::PaymentValidationErrorsPtr errors;
  auto span = base::android::JavaByteBufferToSpan(env, buffer);
  if (!mojom::PaymentValidationErrors::Deserialize(span.data(), span.size(),
                                                   &errors)) {
    return false;
  }
  std::string unused_error_message;
  return PaymentsValidators::IsValidPaymentValidationErrorsFormat(
      errors, &unused_error_message);
}

static jint
JNI_PaymentValidator_ValidateSecurePaymentConfirmationRequestAndroid(
    JNIEnv* env,
    jni_zero::JavaRef<JByteBuffer> buffer,
    const url::Origin& initiator_origin,
    const std::string& application_locale) {
  mojom::SecurePaymentConfirmationRequestPtr request;
  auto span = base::android::JavaByteBufferToSpan(env, buffer);
  if (!mojom::SecurePaymentConfirmationRequest::Deserialize(
          span.data(), span.size(), &request)) {
    return static_cast<jint>(
        SecurePaymentConfirmationRequestValidationError::kInternalError);
  }
  std::optional<base::i18n::LanguageTag> application_locale_tag =
      base::i18n::GetLanguageTagFromString(application_locale);
  RecordSpcLocaleOutcome(request, base::OptionalToPtr(application_locale_tag));
  return static_cast<jint>(IsValidSecurePaymentConfirmationRequest(
      request, initiator_origin, base::OptionalToPtr(application_locale_tag)));
}

}  // namespace payments

DEFINE_JNI(PaymentValidator)
