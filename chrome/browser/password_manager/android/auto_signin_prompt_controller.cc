// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/android/auto_signin_prompt_controller.h"

#include "base/android/jni_string.h"
#include "chrome/browser/android/tab_android.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/base/l10n/l10n_util.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/AutoSigninSnackbarController_jni.h"

void ShowAutoSigninPrompt(content::WebContents* web_contents,
                          const std::u16string& username) {
  std::u16string message = l10n_util::GetStringFUTF16(
      IDS_MANAGE_PASSWORDS_AUTO_SIGNIN_TITLE, username);

  JNIEnv* env = jni_zero::AttachCurrentThread();
  TabAndroid* tab = TabAndroid::FromWebContents(web_contents);
  // TODO(melandory): https://crbug.com/40459011 Introduce proper fix.
  if (tab == nullptr) {
    return;
  }
  Java_AutoSigninSnackbarController_showSnackbar(env, tab->GetJavaObject(),
                                                 message);
}

DEFINE_JNI(AutoSigninSnackbarController)
