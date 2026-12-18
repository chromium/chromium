// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/device_dialog/chrome_bluetooth_scanning_prompt_android_delegate.h"

#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ssl/chrome_security_state_util.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/ChromeBluetoothScanningPromptAndroidDelegate_jni.h"

ChromeBluetoothScanningPromptAndroidDelegate::
    ChromeBluetoothScanningPromptAndroidDelegate(Profile* profile) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_delegate_.Reset(
      Java_ChromeBluetoothScanningPromptAndroidDelegate_Constructor(
          env, profile->GetJavaObject()));
}

ChromeBluetoothScanningPromptAndroidDelegate::
    ~ChromeBluetoothScanningPromptAndroidDelegate() = default;

jni_zero::ScopedJavaLocalRef<jobject>
ChromeBluetoothScanningPromptAndroidDelegate::GetJavaObject() {
  return jni_zero::ScopedJavaLocalRef<jobject>(java_delegate_);
}

security_state::SecurityLevel
ChromeBluetoothScanningPromptAndroidDelegate::GetSecurityLevel(
    content::WebContents* web_contents) {
  return chrome_security_state::GetSecurityLevel(web_contents);
}

DEFINE_JNI(ChromeBluetoothScanningPromptAndroidDelegate)
