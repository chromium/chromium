// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SIGNIN_ACCOUNT_PREVIEW_DATA_SERVICE_ANDROID_H_
#define CHROME_BROWSER_SIGNIN_ACCOUNT_PREVIEW_DATA_SERVICE_ANDROID_H_

#include "chrome/browser/signin/services/android/jni_headers/AccountPreviewDataService_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace signin {
class AccountPreviewDataService;
}

namespace jni_zero {

template <>
struct ToJniTrait<JAccountPreviewDataService,
                  signin::AccountPreviewDataService*> {
  static ScopedJavaLocalRef<JAccountPreviewDataService> Convert(
      JNIEnv* env,
      signin::AccountPreviewDataService* service);
};

}  // namespace jni_zero

#endif  // CHROME_BROWSER_SIGNIN_ACCOUNT_PREVIEW_DATA_SERVICE_ANDROID_H_
