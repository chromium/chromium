// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/android/jni_string.h"
#include "services/network/public/cpp/is_potentially_trustworthy.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/android/gurl_android.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/payments/content/android/jni_headers/OriginSecurityChecker_jni.h"

namespace payments {
namespace {

using ::base::android::ConvertJavaStringToUTF8;
using ::jni_zero::JavaRef;

}  // namespace

// static
static bool JNI_OriginSecurityChecker_IsOriginSecure(JNIEnv* env,
                                                     JavaRef<jobject> j_url) {
  GURL url = url::GURLAndroid::ToNativeGURL(env, j_url);
  return url.is_valid() && network::IsUrlPotentiallyTrustworthy(url);
}

// static
static bool JNI_OriginSecurityChecker_IsSchemeCryptographic(
    JNIEnv* env,
    JavaRef<jobject> j_url) {
  GURL url = url::GURLAndroid::ToNativeGURL(env, j_url);
  return url.is_valid() && url.SchemeIsCryptographic();
}

}  // namespace payments

DEFINE_JNI(OriginSecurityChecker)
