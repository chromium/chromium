// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/android/token_android.h"

#include "base/token_jni/TokenBase_jni.h"
#include "base/token_jni/Token_jni.h"

namespace base::android {

jni_zero::ScopedJavaLocalRef<JToken> TokenAndroid::Create(
    JNIEnv* env,
    const base::Token& token) {
  return TokenJni::New(env, static_cast<int64_t>(token.high()),
                       static_cast<int64_t>(token.low()));
}

base::Token TokenAndroid::FromJavaToken(JNIEnv* env,
                                        jni_zero::JavaRef<JToken> j_token) {
  // Token extends TokenBase, and JNI mirror types have a flat hierarchy.
  jni_zero::JavaRef<JTokenBase> token_base = j_token.As<JTokenBase>();
  const uint64_t high =
      static_cast<uint64_t>(token_base->getHighForSerialization(env));
  const uint64_t low =
      static_cast<uint64_t>(token_base->getLowForSerialization(env));
  return base::Token(high, low);
}

static base::Token JNI_Token_CreateRandom() {
  return base::Token::CreateRandom();
}

}  // namespace base::android

DEFINE_JNI(Token)
