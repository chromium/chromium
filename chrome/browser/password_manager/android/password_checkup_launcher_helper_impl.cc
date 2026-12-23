// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/android/password_checkup_launcher_helper_impl.h"

#include "base/android/jni_string.h"
#include "chrome/browser/profiles/profile.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/android/chrome_jni_headers/PasswordCheckupLauncher_jni.h"

PasswordCheckupLauncherHelperImpl::~PasswordCheckupLauncherHelperImpl() =
    default;

void PasswordCheckupLauncherHelperImpl::LaunchCheckupOnDevice(
    JNIEnv* env,
    Profile* profile,
    ui::WindowAndroid* windowAndroid,
    password_manager::PasswordCheckReferrerAndroid passwordCheckReferrer,
    std::string account_email) {
  if (!windowAndroid) {
    return;
  }
  PasswordCheckupLauncherJni::launchCheckupOnDevice(
      env, profile->GetJavaObject(), windowAndroid->GetJavaObject(),
      static_cast<int>(passwordCheckReferrer), account_email);
}

void PasswordCheckupLauncherHelperImpl::LaunchSafetyCheck(
    JNIEnv* env,
    ui::WindowAndroid* windowAndroid) {
  if (windowAndroid == nullptr) {
    return;
  }
  PasswordCheckupLauncherJni::launchSafetyCheck(env,
                                                windowAndroid->GetJavaObject());
}

void PasswordCheckupLauncherHelperImpl::LaunchSafetyHub(
    JNIEnv* env,
    ui::WindowAndroid* windowAndroid) {
  if (windowAndroid == nullptr) {
    return;
  }
  PasswordCheckupLauncherJni::launchSafetyHub(env,
                                              windowAndroid->GetJavaObject());
}

DEFINE_JNI(PasswordCheckupLauncher)
