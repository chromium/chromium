// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/android/keystore.h"

#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "base/android/jni_string.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "net/net_jni_headers/AndroidKeyStore_jni.h"

using jni_zero::AttachCurrentThread;
using jni_zero::HasException;
using jni_zero::JavaRef;

namespace net::android {

std::string GetPrivateKeyClassName(JavaRef<JPrivateKey> key) {
  JNIEnv* env = AttachCurrentThread();
  return AndroidKeyStoreJni::getPrivateKeyClassName(env, key);
}

bool PrivateKeySupportsSignature(JavaRef<JPrivateKey> key,
                                 std::string_view algorithm) {
  JNIEnv* env = AttachCurrentThread();
  bool result =
      AndroidKeyStoreJni::privateKeySupportsSignature(env, key, algorithm);
  return !HasException(env) && result;
}

bool PrivateKeySupportsCipher(JavaRef<JPrivateKey> key,
                              std::string_view algorithm) {
  JNIEnv* env = AttachCurrentThread();
  bool result =
      AndroidKeyStoreJni::privateKeySupportsCipher(env, key, algorithm);
  return !HasException(env) && result;
}

bool SignWithPrivateKey(JavaRef<JPrivateKey> private_key_ref,
                        std::string_view algorithm,
                        base::span<const uint8_t> input,
                        std::vector<uint8_t>* signature) {
  JNIEnv* env = AttachCurrentThread();

  // Invoke platform API.
  std::optional<std::vector<uint8_t>> result =
      AndroidKeyStoreJni::signWithPrivateKey(env, private_key_ref, algorithm,
                                             input);
  if (HasException(env) || !result) {
    return false;
  }

  *signature = std::move(*result);
  return true;
}

bool EncryptWithPrivateKey(JavaRef<JPrivateKey> private_key_ref,
                           std::string_view algorithm,
                           base::span<const uint8_t> input,
                           std::vector<uint8_t>* ciphertext) {
  JNIEnv* env = AttachCurrentThread();

  // Invoke platform API.
  std::optional<std::vector<uint8_t>> result =
      AndroidKeyStoreJni::encryptWithPrivateKey(env, private_key_ref, algorithm,
                                                input);
  if (HasException(env) || !result) {
    return false;
  }

  *ciphertext = std::move(*result);
  return true;
}

}  // namespace net::android

DEFINE_JNI(AndroidKeyStore)
