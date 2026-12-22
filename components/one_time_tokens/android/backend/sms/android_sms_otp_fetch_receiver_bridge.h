// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ONE_TIME_TOKENS_ANDROID_BACKEND_SMS_ANDROID_SMS_OTP_FETCH_RECEIVER_BRIDGE_H_
#define COMPONENTS_ONE_TIME_TOKENS_ANDROID_BACKEND_SMS_ANDROID_SMS_OTP_FETCH_RECEIVER_BRIDGE_H_

#include <memory>

#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"
#include "components/one_time_tokens/android/backend/sms/android_sms_otp_fetch_receiver_bridge_interface.h"
#include "components/one_time_tokens/android/backend/sms/jni_headers/AndroidSmsOtpFetchReceiverBridge_shared_jni.h"
#include "components/one_time_tokens/android/backend/sms/sms_otp_retrieval_api_errors.h"
#include "third_party/jni_zero/jni_zero.h"

namespace one_time_tokens {

// A bridge to communicate Java OTP fetcher replies back to the native code.
// Lives on the UI thread.
class AndroidSmsOtpFetchReceiverBridge
    : public one_time_tokens::AndroidSmsOtpFetchReceiverBridgeInterface {
 public:
  // Factory function for creating the bridge.
  static std::unique_ptr<AndroidSmsOtpFetchReceiverBridgeInterface> Create();

  ~AndroidSmsOtpFetchReceiverBridge() override;

  // Returns reference to the Java JNI bridge object.
  jni_zero::ScopedJavaGlobalRef<JAndroidSmsOtpFetchReceiverBridge>
  GetJavaBridge() const override;

  // Sets the consumer to be notified when an OTP fetching request finishes.
  void SetConsumer(base::WeakPtr<Consumer> consumer) override;

  // Called via JNI on the UI thread when OTP retrieval succeeds.
  void OnOtpValueRetrieved(JNIEnv* env, jni_zero::JavaRef<jstring> otp_value);

  // Called via JNI on the UI thread when OTP retrieval fails.
  void OnOtpValueRetrievalError(int32_t api_error_code);

 private:
  AndroidSmsOtpFetchReceiverBridge();

  // The consumer to be notified when an OTP retrieval request finishes.
  base::WeakPtr<Consumer> consumer_ GUARDED_BY_CONTEXT(main_sequence_checker_);

  // The Java counterpart to this class.
  jni_zero::ScopedJavaGlobalRef<JAndroidSmsOtpFetchReceiverBridge> java_object_
      GUARDED_BY_CONTEXT(main_sequence_checker_);

  // To check that all calls are executed on the default UI sequence.
  SEQUENCE_CHECKER(main_sequence_checker_);
};

}  // namespace one_time_tokens

#endif  // COMPONENTS_ONE_TIME_TOKENS_ANDROID_BACKEND_SMS_ANDROID_SMS_OTP_FETCH_RECEIVER_BRIDGE_H_
