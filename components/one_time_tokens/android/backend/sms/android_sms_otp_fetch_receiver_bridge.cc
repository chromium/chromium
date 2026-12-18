// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/one_time_tokens/android/backend/sms/android_sms_otp_fetch_receiver_bridge.h"

#include <string>

#include "base/android/jni_string.h"
#include "base/memory/ptr_util.h"
#include "base/metrics/histogram_functions.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/one_time_tokens/android/backend/sms/jni_headers/AndroidSmsOtpFetchReceiverBridge_jni.h"

namespace one_time_tokens {

namespace {

SmsOtpRetrievalApiError SafeCastToSmsOtpRetrievalApiError(
    int32_t api_error_code) {
  switch (api_error_code) {
    case 0:
      return SmsOtpRetrievalApiError::kGmscoreVersionNotSupported;
    case 13:
      return SmsOtpRetrievalApiError::kError;
    case 15:
      return SmsOtpRetrievalApiError::kTimeout;
    case 36500:
      return SmsOtpRetrievalApiError::kPlatformNotSupported;
    case 36501:
      return SmsOtpRetrievalApiError::kApiNotAvailable;
    case 36502:
      return SmsOtpRetrievalApiError::kUserPermissionRequired;
    default:
      base::UmaHistogramSparse("Autofill.SmsOtp.UnrecognizedGmsCoreErrorCode",
                               api_error_code);
      return SmsOtpRetrievalApiError::kUnknown;
  }
}

}  // namespace

// static
std::unique_ptr<AndroidSmsOtpFetchReceiverBridgeInterface>
AndroidSmsOtpFetchReceiverBridge::Create() {
  return base::WrapUnique(new AndroidSmsOtpFetchReceiverBridge());
}

AndroidSmsOtpFetchReceiverBridge::AndroidSmsOtpFetchReceiverBridge() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_sequence_checker_);
  java_object_ = Java_AndroidSmsOtpFetchReceiverBridge_create(
      jni_zero::AttachCurrentThread(), reinterpret_cast<intptr_t>(this));
}

AndroidSmsOtpFetchReceiverBridge::~AndroidSmsOtpFetchReceiverBridge() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_sequence_checker_);
  Java_AndroidSmsOtpFetchReceiverBridge_destroy(jni_zero::AttachCurrentThread(),
                                                java_object_);
}

jni_zero::ScopedJavaGlobalRef<jobject>
AndroidSmsOtpFetchReceiverBridge::GetJavaBridge() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_sequence_checker_);
  return java_object_;
}

void AndroidSmsOtpFetchReceiverBridge::SetConsumer(
    base::WeakPtr<Consumer> consumer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_sequence_checker_);
  consumer_ = std::move(consumer);
}

void AndroidSmsOtpFetchReceiverBridge::OnOtpValueRetrieved(
    JNIEnv* env,
    jni_zero::JavaRef<jstring> otp_value) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_sequence_checker_);

  if (!consumer_) {
    return;
  }
  consumer_->OnOtpValueRetrieved(
      base::android::ConvertJavaStringToUTF8(env, otp_value));
}

void AndroidSmsOtpFetchReceiverBridge::OnOtpValueRetrievalError(
    JNIEnv* env,
    int32_t api_error_code) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_sequence_checker_);

  if (!consumer_) {
    return;
  }
  consumer_->OnOtpValueRetrievalError(
      SafeCastToSmsOtpRetrievalApiError(api_error_code));
}

}  // namespace one_time_tokens

DEFINE_JNI(AndroidSmsOtpFetchReceiverBridge)
