// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/android/unguessable_token_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "base/token_jni/TokenBase_jni.h"
#include "base/token_jni/UnguessableToken_jni.h"

namespace base {
namespace android {

jni_zero::ScopedJavaLocalRef<JUnguessableToken> UnguessableTokenAndroid::Create(
    JNIEnv* env,
    const base::UnguessableToken& token) {
  const uint64_t high = token.GetHighForSerialization();
  const uint64_t low = token.GetLowForSerialization();
  DCHECK(high);
  DCHECK(low);
  return UnguessableTokenJni::New(env, static_cast<int64_t>(high),
                                  static_cast<int64_t>(low));
}

base::UnguessableToken UnguessableTokenAndroid::FromJavaUnguessableToken(
    JNIEnv* env,
    jni_zero::JavaRef<JUnguessableToken> token) {
  // UnguessableToken extends TokenBase, and JNI mirror types have a flat
  // hierarchy.
  jni_zero::JavaRef<JTokenBase> token_base = token.As<JTokenBase>();
  const uint64_t high =
      static_cast<uint64_t>(token_base->getHighForSerialization(env));
  const uint64_t low =
      static_cast<uint64_t>(token_base->getLowForSerialization(env));
  DCHECK(high);
  DCHECK(low);
  return base::UnguessableToken::Deserialize(high, low).value();
}

jni_zero::ScopedJavaLocalRef<JUnguessableToken>
UnguessableTokenAndroid::ParcelAndUnparcelForTesting(
    JNIEnv* env,
    jni_zero::JavaRef<JUnguessableToken> token) {
  return token->parcelAndUnparcelForTesting(env);  // IN-TEST
}

}  // namespace android
}  // namespace base

DEFINE_JNI(UnguessableToken)
