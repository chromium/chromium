// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/prefs/android/local_state_prefs_android.h"

#include "chrome/browser/browser_process.h"
#include "chrome/browser/metrics/chrome_feature_list_creator.h"
#include "components/prefs/pref_service.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/prefs/android/jni_headers/LocalStatePrefs_jni.h"

namespace {

PrefService* GetLocalState() {
  return g_browser_process
             ? g_browser_process->local_state()
             : ChromeFeatureListCreator::GetInstance()->local_state();
}

}  // namespace

namespace chrome_browser_prefs {

void OnLocalStatePrefsLoaded() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  LocalStatePrefsJni::setNativePrefsLoaded(env);
}

static jni_zero::ScopedJavaLocalRef<JPrefService>
JNI_LocalStatePrefs_GetPrefService() {
  return GetLocalState()->GetJavaObject();
}

}  // namespace chrome_browser_prefs

DEFINE_JNI(LocalStatePrefs)
