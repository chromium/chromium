// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/browser_command_delegate_android.h"

#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/ui/accelerator_table.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/BrowserCommandDelegate_jni.h"

BrowserCommandDelegateAndroid::BrowserCommandDelegateAndroid(
    jni_zero::JavaRef<JBrowserCommandDelegate> java_delegate)
    : java_delegate_(java_delegate) {}

BrowserCommandDelegateAndroid::~BrowserCommandDelegateAndroid() = default;

bool BrowserCommandDelegateAndroid::IsTabbedBrowserCommandSupported() const {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return java_delegate_->isTabbedBrowserCommandSupported(env);
}

bool BrowserCommandDelegateAndroid::IsReservedCommand(int command_id) const {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  if (java_delegate_->isFullscreen(env)) {
    return command_id == IDC_EXIT || command_id == IDC_FULLSCREEN;
  }
  return ::IsReservedCommand(command_id);
}

bool BrowserCommandDelegateAndroid::ExecuteCommand(int command_id) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return java_delegate_->executeCommand(env, command_id);
}

DEFINE_JNI(BrowserCommandDelegate)
