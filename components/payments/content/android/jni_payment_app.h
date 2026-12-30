// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PAYMENTS_CONTENT_ANDROID_JNI_PAYMENT_APP_H_
#define COMPONENTS_PAYMENTS_CONTENT_ANDROID_JNI_PAYMENT_APP_H_

#include <jni.h>
#include <stdint.h>

#include <memory>
#include <set>
#include <string>
#include <vector>

#include "components/payments/content/android/jni_headers/JniPaymentApp_shared_jni.h"
#include "components/payments/content/payment_app.h"
#include "third_party/jni_zero/jni_zero.h"

namespace payments {

// Forwarding calls to a PaymentApp. Owned by JniPaymentApp.java.
class JniPaymentApp : public PaymentApp::Delegate {
 public:
  static jni_zero::ScopedJavaLocalRef<JJniPaymentApp> Create(
      JNIEnv* env,
      std::unique_ptr<PaymentApp> payment_app);

  // Disallow copy and assign.
  JniPaymentApp(const JniPaymentApp& other) = delete;
  JniPaymentApp& operator=(const JniPaymentApp& other) = delete;

  std::set<std::string> GetInstrumentMethodNames();

  bool IsValidForPaymentMethodData(
      JNIEnv* env,
      const std::string& method,
      jni_zero::JavaRef<JByteBuffer> jdata_byte_buffer);

  bool HandlesShippingAddress();

  bool HandlesPayerName();

  bool HandlesPayerEmail();

  bool HandlesPayerPhone();

  bool HasEnrolledInstrument();

  bool CanPreselect();

  std::vector<uint8_t> GetTotalForSpc();

  void InvokePaymentApp(jni_zero::JavaRef<JJniPaymentApp> jcallback);

  void UpdateWith(JNIEnv* env,
                  jni_zero::JavaRef<JByteBuffer> jresponse_byte_buffer);

  void OnPaymentDetailsNotUpdated();

  bool IsWaitingForPaymentDetailsUpdate();

  void AbortPaymentApp(jni_zero::JavaRef<JJniPaymentApp> jcallback);

  std::string GetApplicationIdentifierToHide();

  std::set<std::string> GetApplicationIdentifiersThatHideThisApp();

  int64_t GetUkmSourceId();

  void SetPaymentHandlerHost(
      JNIEnv* env,
      jni_zero::JavaRef<JPaymentHandlerHost> jpayment_handler_host);

  std::vector<uint8_t> SetAppSpecificResponseFields(
      JNIEnv* env,
      jni_zero::JavaRef<JByteBuffer> jpayment_response);

  void FreeNativeObjectSoon();

  ~JniPaymentApp() override;

 private:
  // PaymentApp::Delegate implementation:
  void OnInstrumentDetailsReady(const std::string& method_name,
                                const std::string& stringified_details,
                                const PayerData& payer_data) override;
  void OnInstrumentDetailsError(mojom::PaymentEventResponseType error,
                                const std::string& error_message) override;

  explicit JniPaymentApp(std::unique_ptr<PaymentApp> payment_app);

  std::unique_ptr<PaymentApp> payment_app_;
  jni_zero::ScopedJavaGlobalRef<JJniPaymentApp> invoke_callback_;

  base::WeakPtrFactory<JniPaymentApp> weak_ptr_factory_{this};
};

}  // namespace payments

namespace jni_zero {

template <>
struct ToJniTrait<JJniPaymentApp_PaymentEntityLogoImpl,
                  payments::PaymentApp::PaymentEntityLogo> {
  static ScopedJavaLocalRef<JJniPaymentApp_PaymentEntityLogoImpl> Convert(
      JNIEnv* env,
      const payments::PaymentApp::PaymentEntityLogo& logo);
};

}  // namespace jni_zero

#endif  // COMPONENTS_PAYMENTS_CONTENT_ANDROID_JNI_PAYMENT_APP_H_
