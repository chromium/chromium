// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/autofill/android/autofill_fallback_surface_launcher.h"

#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/view_android.h"
#include "ui/android/window_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/AutofillFallbackSurfaceLauncher_jni.h"

namespace autofill {

void ShowGoogleWalletPassesPage(content::WebContents& web_contents) {
  if (web_contents.GetNativeView() &&
      web_contents.GetNativeView()->GetWindowAndroid()) {
    AutofillFallbackSurfaceLauncherJni::openGoogleWalletPassesPage(
        jni_zero::AttachCurrentThread(),
        web_contents.GetNativeView()->GetWindowAndroid()->GetJavaObject());
  }
}

void ShowGoogleWallePrivatePassesHelpCenterPageInCct(
    content::WebContents& web_contents) {
  if (web_contents.GetNativeView() &&
      web_contents.GetNativeView()->GetWindowAndroid()) {
    AutofillFallbackSurfaceLauncherJni::
        openGoogleWalletPrivatePassHelpCenterPageInCct(
            jni_zero::AttachCurrentThread(),
            web_contents.GetNativeView()->GetWindowAndroid()->GetJavaObject());
  }
}

void ShowGooglePrivacyPolicyPageInCct(content::WebContents& web_contents) {
  if (web_contents.GetNativeView() &&
      web_contents.GetNativeView()->GetWindowAndroid()) {
    AutofillFallbackSurfaceLauncherJni::openGooglePrivacyPolicyPageInCct(
        jni_zero::AttachCurrentThread(),
        web_contents.GetNativeView()->GetWindowAndroid()->GetJavaObject());
  }
}

}  // namespace autofill

DEFINE_JNI(AutofillFallbackSurfaceLauncher)
