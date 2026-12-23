// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/safe_browsing/suspicious_site_dialog_view_android.h"

#include <jni.h>

#include <string>

#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/safe_browsing/android/suspicious_site_controller_android.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/window_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/ui/android/safe_browsing/jni_headers/SafeBrowsingSuspiciousSiteDialogBridge_jni.h"

namespace safe_browsing {

SuspiciousSiteDialogViewAndroid::SuspiciousSiteDialogViewAndroid(
    SuspiciousSiteControllerAndroid& controller)
    : controller_(controller) {}

SuspiciousSiteDialogViewAndroid::~SuspiciousSiteDialogViewAndroid() {
  java_object_->destroy(jni_zero::AttachCurrentThread());
}

void SuspiciousSiteDialogViewAndroid::Show(ui::WindowAndroid& window_android) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_object_.Reset(SafeBrowsingSuspiciousSiteDialogBridgeJni::create(
      env, window_android.GetJavaObject(), jni_zero::MakeRaw(this)));

  java_object_->showDialog(env, controller_->GetTitle(),
                           controller_->GetWarningDetailText(),
                           controller_->GetPrimaryButtonText(),
                           controller_->GetSecondaryButtonText());
}

void SuspiciousSiteDialogViewAndroid::ContinueAnyway() {
  controller_->OnContinueButtonClicked();
}

void SuspiciousSiteDialogViewAndroid::GoBack() {
  controller_->HandleBackNavigation(
      safe_browsing::SuspiciousSiteWarningUserInteraction::kBackToSafetyButton);
}

void SuspiciousSiteDialogViewAndroid::OnLearnMoreClicked() {
  controller_->OnHelpCenterLinkClicked();
}

void SuspiciousSiteDialogViewAndroid::Close(
    ui::ModalDialogWrapper::DismissalCause dismissalCause) {
  controller_->CloseDialog(dismissalCause);
}

static void
JNI_SafeBrowsingSuspiciousSiteDialogBridge_CreateControllerForTesting(  // IN-TEST
    content::WebContents* web_contents) {
  safe_browsing::SuspiciousSiteControllerAndroid::CreateForWebContents(
      web_contents);
}

}  // namespace safe_browsing

DEFINE_JNI(SafeBrowsingSuspiciousSiteDialogBridge)
