// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/device_trust/attestation/android/test/scoped_fake_attestation_token_generator.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/android/jni_android.h"
#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/android/scoped_java_ref.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/enterprise/connectors/device_trust/attestation/android/jni_headers/AttestationTokenGenerator_jni.h"

using base::android::ScopedJavaLocalRef;

namespace enterprise_connectors {

ScopedFakeAttestationTokenGenerator::ScopedFakeAttestationTokenGenerator(
    std::optional<std::vector<uint8_t>> token,
    std::optional<std::string> error_message,
    bool return_null_result) {
  JNIEnv* env = base::android::AttachCurrentThread();
  ScopedJavaLocalRef<jbyteArray> j_token;
  if (token) {
    j_token = base::android::ToJavaByteArray(env, *token);
  }
  ScopedJavaLocalRef<jstring> j_error_message;
  if (error_message) {
    j_error_message =
        base::android::ConvertUTF8ToJavaString(env, *error_message);
  }
  ScopedJavaLocalRef<jobject> fake_delegate =
      Java_AttestationTokenGenerator_createFakeDelegateForTesting(
          env, j_token, j_error_message, return_null_result);
  previous_delegate_.Reset(
      Java_AttestationTokenGenerator_swapDelegateForTesting(env,
                                                            fake_delegate));
}

ScopedFakeAttestationTokenGenerator::~ScopedFakeAttestationTokenGenerator() {
  Java_AttestationTokenGenerator_swapDelegateForTesting(
      base::android::AttachCurrentThread(), previous_delegate_);
}

}  // namespace enterprise_connectors
