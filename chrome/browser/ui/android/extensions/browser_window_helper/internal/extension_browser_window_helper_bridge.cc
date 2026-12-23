// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/extensions/browser_window_helper/internal/extension_browser_window_helper_bridge.h"

#include <jni.h>

#include "base/check.h"
#include "base/check_deref.h"
#include "chrome/browser/extensions/extension_browser_window_helper.h"
#include "chrome/browser/ui/android/extensions/browser_window_helper/internal/jni/ExtensionBrowserWindowHelperBridgeImpl_jni.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "third_party/jni_zero/jni_zero.h"

namespace {
using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaLocalRef;
}  // namespace

// Implements Java |ExtensionBrowserWindowHelperBridgeImpl.Natives#create|.
static int64_t JNI_ExtensionBrowserWindowHelperBridgeImpl_Create(
    JNIEnv* env,
    JavaRef<JExtensionBrowserWindowHelperBridgeImpl> caller,
    BrowserWindowInterface* browser_window) {
  return reinterpret_cast<intptr_t>(
      new ExtensionBrowserWindowHelperBridge(env, caller, browser_window));
}

ExtensionBrowserWindowHelperBridge::ExtensionBrowserWindowHelperBridge(
    JNIEnv* env,
    JavaRef<JExtensionBrowserWindowHelperBridgeImpl> java_bridge,
    BrowserWindowInterface* browser_window)
    : java_bridge_(env, java_bridge),
      extension_browser_window_helper_(
          browser_window,
          CHECK_DEREF(browser_window).GetProfile()) {}

ExtensionBrowserWindowHelperBridge::~ExtensionBrowserWindowHelperBridge() {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JExtensionBrowserWindowHelperBridgeImpl> java_bridge =
      java_bridge_.get(env);
  CHECK(java_bridge)
      << "Java ExtensionBrowserWindowHelperBridge is the sole owner of "
         "C++ ExtensionBrowserWindowHelperBridge, so the Java object "
         "shouldn't be destroyed before the C++ object";
  java_bridge->clearNativePtr(env);
}

void ExtensionBrowserWindowHelperBridge::Destroy() {
  delete this;
}

DEFINE_JNI(ExtensionBrowserWindowHelperBridgeImpl)
