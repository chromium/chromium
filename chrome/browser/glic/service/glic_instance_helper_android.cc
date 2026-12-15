// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/service/glic_instance_helper.h"

#include <cstdint>
#include <string>

#include "base/android/jni_android.h"
#include "base/android/jni_string.h"
#include "chrome/browser/android/tab_android.h"
#include "content/public/browser/browser_thread.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/glic/android/jni_headers/GlicInstanceHelper_jni.h"  // nogncheck

namespace glic {

void GlicInstanceHelper::DestroyJavaObject() {
  if (!has_java_object_) {
    return;
  }
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  has_java_object_ = false;
  Java_GlicInstanceHelper_destroy(jni_zero::AttachCurrentThread(),
                                  reinterpret_cast<intptr_t>(this));
}

void GlicInstanceHelper::NotifyJavaInstanceChanged() {
  if (!has_java_object_) {
    return;
  }
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  Java_GlicInstanceHelper_onInstanceChanged(
      jni_zero::AttachCurrentThread(), reinterpret_cast<intptr_t>(this),
      GetConversationId().value_or(""), GetConversationTitle(),
      GetTaskId().value_or(0));
}

base::android::ScopedJavaLocalRef<jobject> GlicInstanceHelper::GetJavaObject() {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  JNIEnv* env = jni_zero::AttachCurrentThread();
  intptr_t native_ptr = reinterpret_cast<intptr_t>(this);
  if (has_java_object_) {
    return Java_GlicInstanceHelper_getJavaObject(env, native_ptr);
  }
  has_java_object_ = true;
  return Java_GlicInstanceHelper_createJavaObject(
      env, native_ptr, GetConversationId().value_or(""), GetConversationTitle(),
      GetTaskId().value_or(0));
}

static base::android::ScopedJavaLocalRef<jobject>
JNI_GlicInstanceHelper_GetForTab(JNIEnv* env, TabAndroid* tab) {
  if (!tab) {
    return nullptr;
  }
  GlicInstanceHelper* helper = GlicInstanceHelper::From(tab);
  if (!helper) {
    return nullptr;
  }
  return helper->GetJavaObject();
}

}  // namespace glic

DEFINE_JNI(GlicInstanceHelper)
