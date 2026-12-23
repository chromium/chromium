// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PASSWORD_MANAGER_ANDROID_AUTO_SIGNIN_FIRST_RUN_DIALOG_ANDROID_H_
#define CHROME_BROWSER_PASSWORD_MANAGER_ANDROID_AUTO_SIGNIN_FIRST_RUN_DIALOG_ANDROID_H_

#include "base/memory/raw_ptr.h"
#include "chrome/android/chrome_jni_headers/AutoSigninFirstRunDialog_shared_jni.h"
#include "content/public/browser/web_contents_observer.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {
class WebContents;
}

// Native counterpart for the android dialog which informs user about auto
// sign-in feature and allows to turn it off.
class AutoSigninFirstRunDialogAndroid : public content::WebContentsObserver {
 public:
  explicit AutoSigninFirstRunDialogAndroid(content::WebContents* web_contents);

  void Destroy();

  AutoSigninFirstRunDialogAndroid(const AutoSigninFirstRunDialogAndroid&) =
      delete;
  AutoSigninFirstRunDialogAndroid& operator=(
      const AutoSigninFirstRunDialogAndroid&) = delete;

  void ShowDialog();

  // Closes the dialog and propagates that no credentials was chosen.
  void CancelDialog();

  // Records the user decision to use auto sign-in feature.
  void OnOkClicked();

  // Opts user out of the auto sign-in feature.
  void OnTurnOffClicked();

  // content::WebContentsObserver overrides:
  void WebContentsDestroyed() override;
  void OnVisibilityChanged(content::Visibility visibility) override;

 private:
  ~AutoSigninFirstRunDialogAndroid() override;

  raw_ptr<content::WebContents> web_contents_;

  jni_zero::ScopedJavaGlobalRef<JAutoSigninFirstRunDialog> dialog_jobject_;
};

#endif  // CHROME_BROWSER_PASSWORD_MANAGER_ANDROID_AUTO_SIGNIN_FIRST_RUN_DIALOG_ANDROID_H_
