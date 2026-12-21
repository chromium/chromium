// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/android/scoped_service_binding_batch.h"

#include "third_party/jni_zero/jni_zero.h"

// Must come after headers that provide symbols used by @JniType.
#include "base/process_launcher_jni/ScopedServiceBindingBatch_jni.h"

namespace base::android {

ScopedServiceBindingBatch::ScopedServiceBindingBatch() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  // The Java method can return null if the feature is not activated.
  jni_zero::ScopedJavaLocalRef<JScopedServiceBindingBatch>
      java_scoped_batch_update = Java_ScopedServiceBindingBatch_scoped(env);
  if (java_scoped_batch_update) {
    java_object_.Reset(java_scoped_batch_update);
  }
}

ScopedServiceBindingBatch::~ScopedServiceBindingBatch() {
  // If java_object_ is null, it means the batch update was not started,
  // so there is no need to close it.
  if (java_object_) {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    Java_ScopedServiceBindingBatch_close(env, java_object_);
  }
}

}  // namespace base::android

DEFINE_JNI(ScopedServiceBindingBatch)
