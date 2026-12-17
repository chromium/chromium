// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SEARCH_ENGINES_ANDROID_TEMPLATE_URL_ANDROID_H_
#define COMPONENTS_SEARCH_ENGINES_ANDROID_TEMPLATE_URL_ANDROID_H_

#include <jni.h>

#include "base/android/jni_weak_ref.h"
#include "base/android/scoped_java_ref.h"
#include "components/search_engines/android/jni_headers/TemplateUrl_shared_jni.h"
#include "components/search_engines/template_url.h"
#include "third_party/jni_zero/jni_zero.h"

base::android::ScopedJavaLocalRef<jobject> CreateTemplateUrlAndroid(
    JNIEnv* env,
    const TemplateURL* template_url);

TemplateURL* ToTemplateURL(
    JNIEnv* env,
    const base::android::JavaRef<jobject>& j_template_url);

namespace jni_zero {
template <>
struct FromJniTrait<TemplateURL*, JTemplateUrl> {
  static TemplateURL* Convert(JNIEnv* env,
                              JavaRef<JTemplateUrl> j_template_url) {
    return ToTemplateURL(env, j_template_url);
  }
};

template <>
struct FromJniTrait<const TemplateURL*, JTemplateUrl> {
  static const TemplateURL* Convert(JNIEnv* env,
                                    JavaRef<JTemplateUrl> j_template_url) {
    return ToTemplateURL(env, j_template_url);
  }
};

template <>
struct ToJniTrait<JTemplateUrl, TemplateURL> {
  static ScopedJavaLocalRef<JTemplateUrl> Convert(
      JNIEnv* env,
      const TemplateURL& template_url) {
    return CreateTemplateUrlAndroid(env, &template_url);
  }
};
}  // namespace jni_zero

#endif  // COMPONENTS_SEARCH_ENGINES_ANDROID_TEMPLATE_URL_ANDROID_H_
