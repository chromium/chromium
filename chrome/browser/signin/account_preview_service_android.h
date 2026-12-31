// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SIGNIN_ACCOUNT_PREVIEW_SERVICE_ANDROID_H_
#define CHROME_BROWSER_SIGNIN_ACCOUNT_PREVIEW_SERVICE_ANDROID_H_

#include "chrome/browser/signin/services/android/jni_headers/AccountPreviewService_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace signin {
class AccountPreviewService;
}

namespace jni_zero {

template <>
struct ToJniTrait<JAccountPreviewService, signin::AccountPreviewService*> {
  static ScopedJavaLocalRef<JAccountPreviewService> Convert(
      JNIEnv* env,
      signin::AccountPreviewService* service);
};

}  // namespace jni_zero

#endif  // CHROME_BROWSER_SIGNIN_ACCOUNT_PREVIEW_SERVICE_ANDROID_H_
