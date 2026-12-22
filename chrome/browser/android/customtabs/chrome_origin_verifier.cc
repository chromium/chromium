// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/customtabs/chrome_origin_verifier.h"

#include "chrome/browser/browser_process.h"
#include "components/content_relationship_verification/origin_verifier.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/android/browserservices/verification/jni_headers/ChromeOriginVerifier_jni.h"

namespace customtabs {

// static variables are zero-initialized.
int ChromeOriginVerifier::clear_browsing_data_call_count_for_tests_;

// static
void ChromeOriginVerifier::ClearBrowsingData() {
  JNIEnv* env = jni_zero::AttachCurrentThread();

  ChromeOriginVerifierJni::clearBrowsingData(env);
  clear_browsing_data_call_count_for_tests_++;
}

// static
int ChromeOriginVerifier::GetClearBrowsingDataCallCountForTesting() {
  return ChromeOriginVerifier::clear_browsing_data_call_count_for_tests_;
}

static jni_zero::JniUniquePtr<OriginVerifier> JNI_ChromeOriginVerifier_Init(
    jni_zero::JavaRef<JChromeOriginVerifier> obj,
    jni_zero::JavaRef<JBrowserContextHandle> jbrowser_context_handle) {
  if (!g_browser_process) {
    return nullptr;
  }

  // Upcast because generated JNI mirror types have a flat hierarchy.
  return OriginVerifier::Init(obj.As<JOriginVerifier>(),
                              jbrowser_context_handle);
}

}  // namespace customtabs

DEFINE_JNI(ChromeOriginVerifier)
