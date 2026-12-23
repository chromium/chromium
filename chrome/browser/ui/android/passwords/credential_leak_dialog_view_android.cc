// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/passwords/credential_leak_dialog_view_android.h"

#include <jni.h>

#include <optional>
#include <string>

#include "base/android/jni_string.h"
#include "chrome/browser/password_manager/android/credential_leak_controller_android.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/window_android.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/android/chrome_jni_headers/CredentialLeakDialogBridge_jni.h"

CredentialLeakDialogViewAndroid::CredentialLeakDialogViewAndroid(
    CredentialLeakControllerAndroid* controller)
    : controller_(controller) {}

CredentialLeakDialogViewAndroid::~CredentialLeakDialogViewAndroid() {
  if (java_object_) {
    java_object_->destroy(jni_zero::AttachCurrentThread());
  }
}

bool CredentialLeakDialogViewAndroid::Show(ui::WindowAndroid* window_android) {
  if (!window_android) {
    return false;
  }
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_object_.Reset(CredentialLeakDialogBridgeJni::create(
      env, window_android, jni_zero::MakeRaw(this)));
  if (!java_object_) {
    return false;
  }

  return java_object_->showDialog(
      env, controller_->GetTitle(), controller_->GetDescription(),
      controller_->GetAcceptButtonLabel(),
      controller_->ShouldShowCancelButton()
          ? std::make_optional(controller_->GetCancelButtonLabel())
          : std::nullopt);
}

void CredentialLeakDialogViewAndroid::Accepted() {
  controller_->OnAcceptDialog();
}

void CredentialLeakDialogViewAndroid::Cancelled() {
  controller_->OnCancelDialog();
}

void CredentialLeakDialogViewAndroid::Closed() {
  controller_->OnCloseDialog();
}

DEFINE_JNI(CredentialLeakDialogBridge)
