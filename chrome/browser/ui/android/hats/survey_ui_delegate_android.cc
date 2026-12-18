// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/hats/survey_ui_delegate_android.h"

#include "base/logging.h"
#include "components/messages/android/message_wrapper.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/window_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/ui/android/hats/internal/jni_headers/SurveyUiDelegateBridge_jni.h"

using jni_zero::JavaRef;

namespace hats {

SurveyUiDelegateAndroid::SurveyUiDelegateAndroid() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jobj_ = Java_SurveyUiDelegateBridge_create(env, jni_zero::MakeRaw(this));
}

SurveyUiDelegateAndroid::SurveyUiDelegateAndroid(
    messages::MessageWrapper* messages,
    ui::WindowAndroid* window) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jobj_ = Java_SurveyUiDelegateBridge_createFromMessage(
      env, messages->GetJavaMessageWrapper(), window->GetJavaObject());
}

SurveyUiDelegateAndroid::~SurveyUiDelegateAndroid() {
  if (jobj_) {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    Java_SurveyUiDelegateBridge_clearNativePtr(env, jobj_);
  }
}

void SurveyUiDelegateAndroid::ShowSurveyInvitation(
    JNIEnv* env,
    JavaRef<jobject> on_accepted_callback,
    JavaRef<jobject> on_declined_callback,
    JavaRef<jobject> on_presentation_failed_callback) {
  LOG(WARNING) << "Unimplemented SurveyUiDelegateAndroid::ShowSurveyInvitation";
}

void SurveyUiDelegateAndroid::Dismiss(JNIEnv* env) {
  LOG(WARNING) << "Unimplemented SurveyUiDelegateAndroid::Dismiss";
}

const JavaRef<jobject>& SurveyUiDelegateAndroid::GetJavaObject(
    JNIEnv* env) const {
  return jobj_;
}

}  // namespace hats

DEFINE_JNI(SurveyUiDelegateBridge)
