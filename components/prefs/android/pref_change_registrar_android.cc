// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/prefs/android/pref_change_registrar_android.h"

#include "base/android/jni_string.h"
#include "base/functional/bind.h"
#include "components/prefs/android/pref_service_android.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/prefs/android/jni_headers/PrefChangeRegistrar_jni.h"

using base::android::ConvertJavaStringToUTF8;
using base::android::ConvertUTF8ToJavaString;
using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;

PrefChangeRegistrarAndroid::PrefChangeRegistrarAndroid(JNIEnv* env,
                                                       JavaRef<jobject> obj,
                                                       PrefService* prefs) {
  pref_change_registrar_.Init(prefs);
  pref_change_registrar_jobject_.Reset(env, obj);
}

PrefChangeRegistrarAndroid::~PrefChangeRegistrarAndroid() = default;

void PrefChangeRegistrarAndroid::Destroy() {
  delete this;
}

void PrefChangeRegistrarAndroid::Add(JNIEnv* env,
                                     JavaRef<jstring> j_preference) {
  std::string preference =
      base::android::ConvertJavaStringToUTF8(env, j_preference);
  pref_change_registrar_.Add(
      preference,
      base::BindRepeating(&PrefChangeRegistrarAndroid::OnPreferenceChange,
                          base::Unretained(this), preference));
}

void PrefChangeRegistrarAndroid::Remove(JNIEnv* env,
                                        JavaRef<jstring> j_preference) {
  pref_change_registrar_.Remove(
      base::android::ConvertJavaStringToUTF8(env, j_preference));
}

void PrefChangeRegistrarAndroid::OnPreferenceChange(std::string preference) {
  JNIEnv* env = AttachCurrentThread();
  Java_PrefChangeRegistrar_onPreferenceChange(
      env, pref_change_registrar_jobject_,
      base::android::ConvertUTF8ToJavaString(env, preference));
}

static int64_t JNI_PrefChangeRegistrar_Init(JNIEnv* env,
                                            JavaRef<jobject> obj,
                                            PrefService* prefs) {
  return reinterpret_cast<intptr_t>(
      new PrefChangeRegistrarAndroid(env, obj, prefs));
}

DEFINE_JNI(PrefChangeRegistrar)
