// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_ANDROID_TOKEN_ANDROID_H_
#define BASE_ANDROID_TOKEN_ANDROID_H_

#include <jni.h>

#include <optional>

#include "base/base_export.h"
#include "base/containers/span.h"
#include "base/token.h"
#include "base/token_jni/Token_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace base::android {

class BASE_EXPORT TokenAndroid {
 public:
  // Create a Java Token with the same value as `token`.
  static jni_zero::ScopedJavaLocalRef<jobject> Create(JNIEnv* env,
                                                      const base::Token& token);

  // Creates a Token from `j_token`.
  static base::Token FromJavaToken(JNIEnv* env,
                                   jni_zero::JavaRef<jobject> j_token);

  TokenAndroid() = delete;
  TokenAndroid(const TokenAndroid&) = delete;
  TokenAndroid& operator=(const TokenAndroid&) = delete;
};

}  // namespace base::android

namespace jni_zero {

template <>
struct FromJniTrait<base::Token, ::org::chromium::base::JToken> {
  static base::Token Convert(JNIEnv* env,
                             JavaRef<::org::chromium::base::JToken> j_token) {
    return base::android::TokenAndroid::FromJavaToken(env, j_token);
  }
};

template <>
struct ToJniTrait<::org::chromium::base::JToken, base::Token> {
  static ScopedJavaLocalRef<::org::chromium::base::JToken> Convert(
      JNIEnv* env,
      const base::Token& token) {
    return base::android::TokenAndroid::Create(env, token);
  }
};

}  // namespace jni_zero

#endif  // BASE_ANDROID_TOKEN_ANDROID_H_
