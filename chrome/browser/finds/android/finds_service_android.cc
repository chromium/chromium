// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/finds/android/finds_service_android.h"

#include <jni.h>

#include "base/check.h"
#include "base/memory/ptr_util.h"
#include "chrome/browser/finds/core/finds_service.h"
#include "chrome/browser/finds/finds_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/finds/android/jni_headers/FindsService_jni.h"

namespace finds {

static void JNI_FindsService_OnCheckAreFindsNotificationsEnabled(
    JNIEnv* env,
    int64_t callbackId,
    bool result) {
  auto* callback =
      reinterpret_cast<base::OnceCallback<void(bool)>*>(callbackId);
  std::move(*callback).Run(result);
  delete callback;
}

// static
void FindsServiceAndroid::CheckAreFindsNotificationsEnabledAndroid(
    base::OnceCallback<void(bool)> callback) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  auto* callback_ptr = new base::OnceCallback<void(bool)>(std::move(callback));
  Java_FindsService_checkAreFindsNotificationsEnabled(
      env, reinterpret_cast<intptr_t>(callback_ptr));
}

FindsServiceAndroid::FindsServiceAndroid(FindsService* service)
    : service_(service) {
  service_->AddObserver(this);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_ref_.Reset(
      Java_FindsService_create(env, reinterpret_cast<intptr_t>(this)));
}

FindsServiceAndroid::~FindsServiceAndroid() {
  service_->RemoveObserver(this);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  if (java_ref_) {
    Java_FindsService_clearNativePtr(env, java_ref_);
    java_ref_.Reset();
  }
}

void FindsServiceAndroid::OnOptInCriteriaFulfilled() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  Java_FindsService_onOptInCriteriaFulfilled(env, GetJavaObject());
}

void FindsServiceAndroid::MaybeRescheduleNotifications(JNIEnv* env) {
  CHECK(service_);
  service_->MaybeRescheduleNotifications();
}

jni_zero::ScopedJavaLocalRef<jobject> FindsServiceAndroid::GetJavaObject() {
  return jni_zero::ScopedJavaLocalRef<jobject>(java_ref_);
}

}  // namespace finds

DEFINE_JNI(FindsService)
