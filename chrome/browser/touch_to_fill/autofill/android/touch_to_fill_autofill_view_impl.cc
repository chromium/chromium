// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/touch_to_fill/autofill/android/touch_to_fill_autofill_view_impl.h"

#include <jni.h>

#include "chrome/android/chrome_jni_headers/TouchToFillAutofillViewBridge_jni.h"
#include "chrome/browser/touch_to_fill/autofill/android/touch_to_fill_autofill_controller.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/window_android.h"

namespace autofill {

TouchToFillAutofillViewImpl::TouchToFillAutofillViewImpl(
    content::WebContents* web_contents)
    : web_contents_(web_contents) {}

TouchToFillAutofillViewImpl::~TouchToFillAutofillViewImpl() {
  if (java_object_) {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    java_object_->destroy(env);
  }
}

bool TouchToFillAutofillViewImpl::EnsureJavaBridge(
    TouchToFillAutofillController* controller) {
  if (!web_contents_ || !web_contents_->GetTopLevelNativeWindow()) {
    return false;
  }
  controller_ = controller;
  if (!java_object_) {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    java_object_ = TouchToFillAutofillViewBridgeJni::create(
        env, jni_zero::MakeRaw(this),
        web_contents_->GetTopLevelNativeWindow()->GetJavaObject(),
        web_contents_->GetJavaWebContents());
  }
  return !!java_object_;
}

bool TouchToFillAutofillViewImpl::ShowPersonalContextNotice(
    TouchToFillAutofillController* controller) {
  if (!EnsureJavaBridge(controller)) {
    return false;
  }
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_object_->showPersonalContextNotice(env);
  return true;
}

bool TouchToFillAutofillViewImpl::ShowPrivateInferenceNotice(
    TouchToFillAutofillController* controller) {
  if (!EnsureJavaBridge(controller)) {
    return false;
  }
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_object_->showPrivateInferenceNotice(env);
  return true;
}

void TouchToFillAutofillViewImpl::Hide() {
  if (java_object_) {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    java_object_->hide(env);
  }
}

void TouchToFillAutofillViewImpl::OnNoticeAcknowledged() {
  if (controller_) {
    controller_->OnNoticeAcknowledged();
  }
}

void TouchToFillAutofillViewImpl::OnSettingsLinkClicked() {
  if (controller_) {
    controller_->OnSettingsLinkClicked();
  }
}

void TouchToFillAutofillViewImpl::OnDismissed() {
  if (controller_) {
    controller_->OnDismissed();
  }
}

}  // namespace autofill

DEFINE_JNI(TouchToFillAutofillViewBridge)
