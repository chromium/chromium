// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PREFS_ANDROID_PREF_CHANGE_REGISTRAR_ANDROID_H_
#define COMPONENTS_PREFS_ANDROID_PREF_CHANGE_REGISTRAR_ANDROID_H_

#include "base/memory/raw_ptr.h"
#include "components/prefs/android/jni_headers/PrefChangeRegistrar_shared_jni.h"
#include "components/prefs/pref_change_registrar.h"
#include "third_party/jni_zero/jni_zero.h"

class PrefService;

// This class contains a PrefChangeRegistrar that observes PrefService changes
// for Android.
class PrefChangeRegistrarAndroid {
 public:
  PrefChangeRegistrarAndroid(jni_zero::JavaRef<JPrefChangeRegistrar> obj,
                             PrefService* prefs);
  void Destroy();

  PrefChangeRegistrarAndroid(const PrefChangeRegistrarAndroid&) = delete;
  PrefChangeRegistrarAndroid& operator=(const PrefChangeRegistrarAndroid&) =
      delete;

  void Add(JNIEnv* env, jni_zero::JavaRef<jstring> j_preference);
  void Remove(JNIEnv* env, jni_zero::JavaRef<jstring> j_preference);

 private:
  ~PrefChangeRegistrarAndroid();
  void OnPreferenceChange(std::string preference);

  PrefChangeRegistrar pref_change_registrar_;
  jni_zero::ScopedJavaGlobalRef<JPrefChangeRegistrar>
      pref_change_registrar_jobject_;
};

#endif  // COMPONENTS_PREFS_ANDROID_PREF_CHANGE_REGISTRAR_ANDROID_H_
