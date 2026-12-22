// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PAYMENTS_CONTENT_ANDROID_PAYMENT_REQUEST_SPEC_H_
#define COMPONENTS_PAYMENTS_CONTENT_ANDROID_PAYMENT_REQUEST_SPEC_H_

#include <jni.h>

#include <cstdint>
#include <memory>
#include <vector>

#include "components/payments/content/android/minimal_jni/PaymentRequestSpec_shared_jni.h"
#include "components/payments/content/payment_request_spec.h"
#include "third_party/jni_zero/jni_zero.h"

namespace payments {
namespace android {

// A bridge for Android to own a C++ PaymentRequestSpec object.
//
// Object ownership diagram:
//
// ChromePaymentRequestService.java
//       |
//       v
// PaymentRequestSpec.java
//       |
//       v
// android/payment_request_spec.h
//       |
//       v
// payment_request_spec.h
class PaymentRequestSpec {
 public:
  // Returns the C++ PaymentRequestSpec that is owned by the Java
  // PaymentRequestSpec, or nullptr after the Java method
  // PaymentRequestSpec.destroy() has been called.
  static base::WeakPtr<payments::PaymentRequestSpec> FromJavaPaymentRequestSpec(
      JNIEnv* env,
      jni_zero::JavaRef<JPaymentRequestSpec> jpayment_request_spec);

  // Constructs the Android bridge with the given |spec|.
  explicit PaymentRequestSpec(
      std::unique_ptr<payments::PaymentRequestSpec> spec);

  // Called when the renderer updates the payment details in response to, e.g.,
  // new shipping address.
  void UpdateWith(JNIEnv* env, jni_zero::JavaRef<JByteBuffer> jdetails_buffer);

  // Called when the merchant retries a failed payment.
  void Retry(JNIEnv* env,
             jni_zero::JavaRef<JByteBuffer> jvalidation_errors_buffer);

  // Recomputes spec based on details.
  void RecomputeSpecForDetails();

  // Returns whether the secure-payment-confirmation method is requested.
  bool IsSecurePaymentConfirmationRequested();

  // Returns the selected shipping option error.
  jni_zero::ScopedJavaLocalRef<jstring> SelectedShippingOptionError(
      JNIEnv* env);

  // Returns the payment details.
  jni_zero::ScopedJavaLocalRef<JArray<int8_t>> GetPaymentDetails(JNIEnv* env);

  // Returns the payment options.
  jni_zero::ScopedJavaLocalRef<JArray<int8_t>> GetPaymentOptions(JNIEnv* env);

  // Returns the method data.
  std::vector<std::vector<uint8_t>> GetMethodData();

  ~PaymentRequestSpec();

 private:

  std::unique_ptr<payments::PaymentRequestSpec> spec_;
};

}  // namespace android
}  // namespace payments

#endif  // COMPONENTS_PAYMENTS_CONTENT_ANDROID_PAYMENT_REQUEST_SPEC_H_
