// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_EXTENSIONS_BROWSER_WINDOW_HELPER_INTERNAL_EXTENSION_BROWSER_WINDOW_HELPER_BRIDGE_H_
#define CHROME_BROWSER_UI_ANDROID_EXTENSIONS_BROWSER_WINDOW_HELPER_INTERNAL_EXTENSION_BROWSER_WINDOW_HELPER_BRIDGE_H_

#include <jni.h>

#include "chrome/browser/extensions/extension_browser_window_helper.h"
#include "chrome/browser/ui/android/extensions/browser_window_helper/internal/jni/ExtensionBrowserWindowHelperBridgeImpl_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

class BrowserWindowInterface;

// Native class for the Java |ExtensionBrowserWindowHelperBridge|.
//
// The primary purpose of this class is to own a cross-platform
// |extensions::ExtensionBrowserWindowHelper| and manage its lifecycle with the
// window.
class ExtensionBrowserWindowHelperBridge final {
 public:
  ExtensionBrowserWindowHelperBridge(
      JNIEnv* env,
      jni_zero::JavaRef<JExtensionBrowserWindowHelperBridgeImpl> java_bridge,
      BrowserWindowInterface* browser_window);
  ExtensionBrowserWindowHelperBridge(
      const ExtensionBrowserWindowHelperBridge&) = delete;
  ExtensionBrowserWindowHelperBridge& operator=(
      const ExtensionBrowserWindowHelperBridge&) = delete;
  ~ExtensionBrowserWindowHelperBridge();

  // Implements Java |ExtensionBrowserWindowHelperBridgeImpl.Natives#destroy|.
  void Destroy();

 private:
  jni_zero::ScopedJavaGlobalWeakRef<JExtensionBrowserWindowHelperBridgeImpl>
      java_bridge_;

  extensions::ExtensionBrowserWindowHelper extension_browser_window_helper_;
};

#endif  // CHROME_BROWSER_UI_ANDROID_EXTENSIONS_BROWSER_WINDOW_HELPER_INTERNAL_EXTENSION_BROWSER_WINDOW_HELPER_BRIDGE_H_
