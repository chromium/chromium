// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/data_sharing/android/data_sharing_ui_delegate_android.h"

#include "base/android/jni_string.h"
#include "chrome/browser/profiles/profile.h"
#include "url/android/gurl_android.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/data_sharing/jni_headers/DataSharingUiDelegateAndroid_jni.h"

namespace data_sharing {

DataSharingUIDelegateAndroid::DataSharingUIDelegateAndroid(Profile* profile)
    : profile_(profile) {}

DataSharingUIDelegateAndroid::~DataSharingUIDelegateAndroid() = default;

void DataSharingUIDelegateAndroid::HandleShareURLIntercepted(
    const GURL& url,
    std::unique_ptr<ShareURLInterceptionContext> context) {
  LazyInitializeIfNeeded();
  JNIEnv* env = jni_zero::AttachCurrentThread();
  Java_DataSharingUiDelegateAndroid_handleShareURLIntercepted(env, java_obj_,
                                                              url);
}

jni_zero::ScopedJavaLocalRef<JDataSharingUIDelegate>
DataSharingUIDelegateAndroid::GetJavaObject() {
  LazyInitializeIfNeeded();
  return jni_zero::ScopedJavaLocalRef<JDataSharingUIDelegate>(java_obj_);
}

void DataSharingUIDelegateAndroid::LazyInitializeIfNeeded() {
  if (java_obj_) {
    return;
  }
  // TODO(ritikagup): Add UMA metrics to track number of times init happens.
  JNIEnv* env = jni_zero::AttachCurrentThread();
  auto j_profile = profile_->GetJavaObject();
  java_obj_.Reset(env,
                  Java_DataSharingUiDelegateAndroid_create(env, j_profile));
}

}  // namespace data_sharing

DEFINE_JNI(DataSharingUiDelegateAndroid)
