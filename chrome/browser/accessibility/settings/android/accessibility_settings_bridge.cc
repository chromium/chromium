// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/profiles/profile.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/android/chrome_jni_headers/AccessibilitySettingsBridge_jni.h"

using jni_zero::JavaRef;

// static
static bool JNI_AccessibilitySettingsBridge_IsCaretBrowsingEnabled(
    JNIEnv* env,
    JavaRef<JProfile> j_profile) {
  Profile* profile = Profile::FromJavaObject(j_profile);
  return profile->GetPrefs()->GetBoolean(prefs::kCaretBrowsingEnabled);
}

// static
static void JNI_AccessibilitySettingsBridge_SetCaretBrowsingEnabled(
    JNIEnv* env,
    JavaRef<JProfile> j_profile,
    bool enabled) {
  Profile* profile = Profile::FromJavaObject(j_profile);
  profile->GetPrefs()->SetBoolean(prefs::kCaretBrowsingEnabled, enabled);
}

// static
static void
JNI_AccessibilitySettingsBridge_SetShowCaretBrowsingDialogPreference(
    JNIEnv* env,
    JavaRef<JProfile> j_profile,
    bool enabled) {
  Profile* profile = Profile::FromJavaObject(j_profile);
  profile->GetPrefs()->SetBoolean(prefs::kShowCaretBrowsingDialog, enabled);
}

// static
static bool JNI_AccessibilitySettingsBridge_IsShowCaretBrowsingDialogPreference(
    JNIEnv* env,
    JavaRef<JProfile> j_profile) {
  Profile* profile = Profile::FromJavaObject(j_profile);
  return profile->GetPrefs()->GetBoolean(prefs::kShowCaretBrowsingDialog);
}

DEFINE_JNI(AccessibilitySettingsBridge)
