// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/preferences/android/chrome_shared_preferences.h"

#include <memory>

#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/preferences/jni_headers/ChromeSharedPreferences_jni.h"

using base::android::SharedPreferencesManager;
using jni_zero::AttachCurrentThread;
using jni_zero::ScopedJavaLocalRef;

namespace android::shared_preferences {

const SharedPreferencesManager GetChromeSharedPreferences() {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JSharedPreferencesManager> jshared_prefs_manager =
      Java_ChromeSharedPreferences_getInstance(env);
  return SharedPreferencesManager(jshared_prefs_manager, env);
}

}  // namespace android::shared_preferences

DEFINE_JNI(ChromeSharedPreferences)
