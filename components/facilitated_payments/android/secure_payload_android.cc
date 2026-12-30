// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/facilitated_payments/android/secure_payload_android.h"

#include <jni.h>
#include <stdint.h>

#include "base/android/jni_string.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/facilitated_payments/android/java/jni_headers/SecureData_jni.h"
#include "components/facilitated_payments/android/java/jni_headers/SecurePayload_jni.h"

namespace payments::facilitated {

namespace {

using jni_zero::AttachCurrentThread;
using jni_zero::ScopedJavaLocalRef;

}  // namespace

ScopedJavaLocalRef<JSecurePayload> ConvertSecurePayloadToJavaObject(
    const SecurePayload& secure_payload) {
  JNIEnv* env = AttachCurrentThread();
  std::vector<ScopedJavaLocalRef<JSecureData>> secure_data_array;
  for (const SecureData& secure_data : secure_payload.secure_data) {
    secure_data_array.push_back(
        SecureDataJni::New(env, secure_data.key, secure_data.value));
  }
  return SecurePayloadJni::create(env, secure_payload.action_token,
                                  std::move(secure_data_array));
}

}  // namespace payments::facilitated

DEFINE_JNI(SecureData)
DEFINE_JNI(SecurePayload)
