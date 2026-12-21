// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PAYMENTS_CONTENT_ANDROID_JNI_PAYMENT_APP_H_
#define COMPONENTS_PAYMENTS_CONTENT_ANDROID_JNI_PAYMENT_APP_H_

#include <jni.h>

#include <memory>

#include "components/payments/content/android/jni_headers/JniPaymentApp_shared_jni.h"
#include "components/payments/content/payment_app.h"
#include "third_party/jni_zero/jni_zero.h"

namespace payments {

// Forwarding calls to a PaymentApp. Owned by JniPaymentApp.java.
class JniPaymentApp : public PaymentApp::Delegate {
 public:
  static jni_zero::ScopedJavaLocalRef<jobject> Create(
      JNIEnv* env,
      std::unique_ptr<PaymentApp> payment_app);

  // Disallow copy and assign.
  JniPaymentApp(const JniPaymentApp& other) = delete;
  JniPaymentApp& operator=(const JniPaymentApp& other) = delete;

  jni_zero::ScopedJavaLocalRef<jobjectArray> GetInstrumentMethodNames(
      JNIEnv* env);

  bool IsValidForPaymentMethodData(
      JNIEnv* env,
      jni_zero::JavaRef<jstring> jmethod,
      jni_zero::JavaRef<JByteBuffer> jdata_byte_buffer);

  bool HandlesShippingAddress(JNIEnv* env);

  bool HandlesPayerName(JNIEnv* env);

  bool HandlesPayerEmail(JNIEnv* env);

  bool HandlesPayerPhone(JNIEnv* env);

  bool HasEnrolledInstrument(JNIEnv* env);

  bool CanPreselect(JNIEnv* env);

  jni_zero::ScopedJavaLocalRef<jbyteArray> GetTotalForSpc(JNIEnv* env);

  void InvokePaymentApp(JNIEnv* env, jni_zero::JavaRef<jobject> jcallback);

  void UpdateWith(JNIEnv* env,
                  jni_zero::JavaRef<JByteBuffer> jresponse_byte_buffer);

  void OnPaymentDetailsNotUpdated(JNIEnv* env);

  bool IsWaitingForPaymentDetailsUpdate(JNIEnv* env);

  void AbortPaymentApp(JNIEnv* env, jni_zero::JavaRef<jobject> jcallback);

  jni_zero::ScopedJavaLocalRef<jstring> GetApplicationIdentifierToHide(
      JNIEnv* env);

  jni_zero::ScopedJavaLocalRef<jobjectArray>
  GetApplicationIdentifiersThatHideThisApp(JNIEnv* env);

  int64_t GetUkmSourceId(JNIEnv* env);

  void SetPaymentHandlerHost(JNIEnv* env,
                             jni_zero::JavaRef<jobject> jpayment_handler_host);

  jni_zero::ScopedJavaLocalRef<jbyteArray> SetAppSpecificResponseFields(
      JNIEnv* env,
      jni_zero::JavaRef<JByteBuffer> jpayment_response);

  void FreeNativeObjectSoon(JNIEnv* env);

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
  jni_zero::ScopedJavaGlobalRef<jobject> invoke_callback_;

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
