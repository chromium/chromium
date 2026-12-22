// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/web_distiller/core/web_distiller_service_android.h"

#include <jni.h>

#include "base/android/jni_string.h"
#include "components/web_distiller/core/distilled_page_prefs.h"
#include "components/web_distiller/core/distilled_page_prefs_android.h"
#include "components/web_distiller/core/web_distiller_service.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/web_distiller/core/android/jni_headers/WebDistillerService_jni.h"

using base::android::ConvertUTF8ToJavaString;
using jni_zero::ScopedJavaLocalRef;

namespace web_distiller {
namespace android {

WebDistillerServiceAndroid::WebDistillerServiceAndroid(
    WebDistillerService* service)
    : service_(service) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  ScopedJavaLocalRef<JWebDistillerService> local_java_ref =
      WebDistillerServiceJni::create(env, reinterpret_cast<intptr_t>(this));
  java_ref_.Reset(env, local_java_ref);
}

WebDistillerServiceAndroid::~WebDistillerServiceAndroid() = default;

void WebDistillerServiceAndroid::Destroy() {
  delete this;
}

int64_t WebDistillerServiceAndroid::GetDistilledPagePrefsPtr() {
  return reinterpret_cast<intptr_t>(service_->GetDistilledPagePrefs());
}

ScopedJavaLocalRef<JWebDistillerService>
WebDistillerServiceAndroid::GetJavaObject() const {
  return ScopedJavaLocalRef<JWebDistillerService>(java_ref_);
}

}  // namespace android
}  // namespace web_distiller

DEFINE_JNI(WebDistillerService)
