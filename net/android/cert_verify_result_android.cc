// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/android/cert_verify_result_android.h"

#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "net/net_jni_headers/AndroidCertVerifyResult_jni.h"

using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;

namespace net::android {

void ExtractCertVerifyResult(JavaRef<JAndroidCertVerifyResult> result,
                             CertVerifyStatusAndroid* status,
                             bool* is_issued_by_known_root,
                             std::vector<std::string>* verified_chain) {
  JNIEnv* env = AttachCurrentThread();

  *status = static_cast<CertVerifyStatusAndroid>(
      Java_AndroidCertVerifyResult_getStatus(env, result));

  *is_issued_by_known_root =
      Java_AndroidCertVerifyResult_isIssuedByKnownRoot(env, result);

  *verified_chain =
      Java_AndroidCertVerifyResult_getCertificateChainEncoded(env, result);
}

}  // namespace net::android

DEFINE_JNI(AndroidCertVerifyResult)
