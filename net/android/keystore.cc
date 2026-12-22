// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/android/keystore.h"

#include <string_view>
#include <vector>

#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/check.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "net/net_jni_headers/AndroidKeyStore_jni.h"

using base::android::ConvertJavaStringToUTF8;
using base::android::ConvertUTF8ToJavaString;
using base::android::JavaByteArrayToByteVector;
using base::android::ToJavaByteArray;
using jni_zero::AttachCurrentThread;
using jni_zero::HasException;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaLocalRef;

namespace net::android {

std::string GetPrivateKeyClassName(JavaRef<JPrivateKey> key) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jstring> name =
      AndroidKeyStoreJni::getPrivateKeyClassName(env, key);
  return ConvertJavaStringToUTF8(env, name);
}

bool PrivateKeySupportsSignature(JavaRef<JPrivateKey> key,
                                 std::string_view algorithm) {
  JNIEnv* env = AttachCurrentThread();

  ScopedJavaLocalRef<jstring> algorithm_ref =
      ConvertUTF8ToJavaString(env, algorithm);
  DCHECK(!algorithm_ref.is_null());

  bool result =
      AndroidKeyStoreJni::privateKeySupportsSignature(env, key, algorithm_ref);
  return !HasException(env) && result;
}

bool PrivateKeySupportsCipher(JavaRef<JPrivateKey> key,
                              std::string_view algorithm) {
  JNIEnv* env = AttachCurrentThread();

  ScopedJavaLocalRef<jstring> algorithm_ref =
      ConvertUTF8ToJavaString(env, algorithm);
  DCHECK(!algorithm_ref.is_null());

  bool result =
      AndroidKeyStoreJni::privateKeySupportsCipher(env, key, algorithm_ref);
  return !HasException(env) && result;
}

bool SignWithPrivateKey(JavaRef<JPrivateKey> private_key_ref,
                        std::string_view algorithm,
                        base::span<const uint8_t> input,
                        std::vector<uint8_t>* signature) {
  JNIEnv* env = AttachCurrentThread();

  ScopedJavaLocalRef<jstring> algorithm_ref =
      ConvertUTF8ToJavaString(env, algorithm);
  DCHECK(!algorithm_ref.is_null());

  // Convert message to byte[] array.
  ScopedJavaLocalRef<JArray<int8_t>> input_ref = ToJavaByteArray(env, input);
  DCHECK(!input_ref.is_null());

  // Invoke platform API
  ScopedJavaLocalRef<JArray<int8_t>> signature_ref =
      AndroidKeyStoreJni::signWithPrivateKey(env, private_key_ref,
                                             algorithm_ref, input_ref);
  if (HasException(env) || signature_ref.is_null())
    return false;

  // Write signature to string.
  JavaByteArrayToByteVector(env, signature_ref, signature);
  return true;
}

bool EncryptWithPrivateKey(JavaRef<JPrivateKey> private_key_ref,
                           std::string_view algorithm,
                           base::span<const uint8_t> input,
                           std::vector<uint8_t>* ciphertext) {
  JNIEnv* env = AttachCurrentThread();

  ScopedJavaLocalRef<jstring> algorithm_ref =
      ConvertUTF8ToJavaString(env, algorithm);
  DCHECK(!algorithm_ref.is_null());

  // Convert message to byte[] array.
  ScopedJavaLocalRef<JArray<int8_t>> input_ref = ToJavaByteArray(env, input);
  DCHECK(!input_ref.is_null());

  // Invoke platform API
  ScopedJavaLocalRef<JArray<int8_t>> ciphertext_ref =
      AndroidKeyStoreJni::encryptWithPrivateKey(env, private_key_ref,
                                                algorithm_ref, input_ref);
  if (HasException(env) || ciphertext_ref.is_null())
    return false;

  // Write ciphertext to string.
  JavaByteArrayToByteVector(env, ciphertext_ref, ciphertext);
  return true;
}

}  // namespace net::android

DEFINE_JNI(AndroidKeyStore)
