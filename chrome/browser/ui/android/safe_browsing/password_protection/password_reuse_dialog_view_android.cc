// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/safe_browsing/password_protection/password_reuse_dialog_view_android.h"

#include <jni.h>

#include <string>

#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/safe_browsing/android/password_protection/password_reuse_controller_android.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/window_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/SafeBrowsingPasswordReuseDialogBridge_jni.h"

namespace safe_browsing {

PasswordReuseDialogViewAndroid::PasswordReuseDialogViewAndroid(
    PasswordReuseControllerAndroid* controller)
    : controller_(controller) {}

PasswordReuseDialogViewAndroid::~PasswordReuseDialogViewAndroid() {
  java_object_->destroy(jni_zero::AttachCurrentThread());
}

void PasswordReuseDialogViewAndroid::Show(ui::WindowAndroid* window_android) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_object_.Reset(SafeBrowsingPasswordReuseDialogBridgeJni::create(
      env, window_android->GetJavaObject(), jni_zero::MakeRaw(this)));

  std::u16string warning_detail_text = controller_->GetWarningDetailText();

  java_object_->showDialog(env, controller_->GetTitle(), warning_detail_text,
                           controller_->GetPrimaryButtonText(),
                           controller_->GetSecondaryButtonText());
}

void PasswordReuseDialogViewAndroid::CheckPasswords() {
  controller_->ShowCheckPasswords();
}

void PasswordReuseDialogViewAndroid::Ignore() {
  controller_->IgnoreDialog();
}

void PasswordReuseDialogViewAndroid::Close() {
  controller_->CloseDialog();
}

}  // namespace safe_browsing

DEFINE_JNI(SafeBrowsingPasswordReuseDialogBridge)
