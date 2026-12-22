// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/device_dialog/chrome_bluetooth_chooser_android_delegate.h"

#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ssl/chrome_security_state_util.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/ChromeBluetoothChooserAndroidDelegate_jni.h"

ChromeBluetoothChooserAndroidDelegate::ChromeBluetoothChooserAndroidDelegate(
    Profile* profile) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  // Upcast because generated JNI mirror types have a flat hierarchy.
  java_delegate_.Reset(ChromeBluetoothChooserAndroidDelegateJni::New(
                           env, profile->GetJavaObject())
                           .As<JBluetoothChooserAndroidDelegate>());
}

ChromeBluetoothChooserAndroidDelegate::
    ~ChromeBluetoothChooserAndroidDelegate() = default;

jni_zero::ScopedJavaLocalRef<JBluetoothChooserAndroidDelegate>
ChromeBluetoothChooserAndroidDelegate::GetJavaObject() {
  return jni_zero::ScopedJavaLocalRef<JBluetoothChooserAndroidDelegate>(
      java_delegate_);
}

security_state::SecurityLevel
ChromeBluetoothChooserAndroidDelegate::GetSecurityLevel(
    content::WebContents* web_contents) {
  return chrome_security_state::GetSecurityLevel(web_contents);
}

DEFINE_JNI(ChromeBluetoothChooserAndroidDelegate)
