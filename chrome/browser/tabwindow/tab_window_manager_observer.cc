// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/tabwindow/tab_window_manager_observer.h"

#include "chrome/android/chrome_jni_headers/TabWindowManagerObserver_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace tab_window {

TabWindowManagerObserver::TabWindowManagerObserver() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_obj_.Reset(
      TabWindowManagerObserverJni::create(env, jni_zero::MakeRaw(this)));
}

TabWindowManagerObserver::~TabWindowManagerObserver() {
  java_obj_->destroy(jni_zero::AttachCurrentThread());
}

}  // namespace tab_window

DEFINE_JNI(TabWindowManagerObserver)
