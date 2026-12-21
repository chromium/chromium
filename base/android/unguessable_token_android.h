// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_ANDROID_UNGUESSABLE_TOKEN_ANDROID_H_
#define BASE_ANDROID_UNGUESSABLE_TOKEN_ANDROID_H_

#include "base/base_export.h"
#include "base/token_jni/UnguessableToken_shared_jni.h"
#include "base/unguessable_token.h"
#include "third_party/jni_zero/jni_zero.h"

namespace base {
namespace android {

class BASE_EXPORT UnguessableTokenAndroid {
 public:
  // Create a Java UnguessableToken with the same value as |token|.
  static jni_zero::ScopedJavaLocalRef<JUnguessableToken> Create(
      JNIEnv* env,
      const base::UnguessableToken& token);

  // Create a native UnguessableToken from Java UnguessableToken |token|.
  static base::UnguessableToken FromJavaUnguessableToken(
      JNIEnv* env,
      jni_zero::JavaRef<JUnguessableToken> token);

  // Parcel UnguessableToken |token| and unparcel it, and return the result.
  // While this method is intended for facilitating unit tests, it results only
  // in a clone of |token|.
  static jni_zero::ScopedJavaLocalRef<JUnguessableToken>
  ParcelAndUnparcelForTesting(JNIEnv* env,
                              jni_zero::JavaRef<JUnguessableToken> token);

  UnguessableTokenAndroid() = delete;
  UnguessableTokenAndroid(const UnguessableTokenAndroid&) = delete;
  UnguessableTokenAndroid& operator=(const UnguessableTokenAndroid&) = delete;
};

}  // namespace android
}  // namespace base

namespace jni_zero {

template <>
struct FromJniTrait<base::UnguessableToken, JUnguessableToken> {
  static base::UnguessableToken Convert(JNIEnv* env,
                                        JavaRef<JUnguessableToken> j_token) {
    return base::android::UnguessableTokenAndroid::FromJavaUnguessableToken(
        env, j_token);
  }
};

template <>
struct ToJniTrait<JUnguessableToken, base::UnguessableToken> {
  static ScopedJavaLocalRef<JUnguessableToken> Convert(
      JNIEnv* env,
      const base::UnguessableToken& token) {
    return base::android::UnguessableTokenAndroid::Create(env, token);
  }
};

}  // namespace jni_zero

#endif  // BASE_ANDROID_UNGUESSABLE_TOKEN_ANDROID_H_
