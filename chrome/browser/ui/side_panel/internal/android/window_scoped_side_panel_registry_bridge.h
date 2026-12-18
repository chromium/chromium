// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_SIDE_PANEL_INTERNAL_ANDROID_WINDOW_SCOPED_SIDE_PANEL_REGISTRY_BRIDGE_H_
#define CHROME_BROWSER_UI_SIDE_PANEL_INTERNAL_ANDROID_WINDOW_SCOPED_SIDE_PANEL_REGISTRY_BRIDGE_H_

#include <jni.h>

#include <memory>

#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "third_party/jni_zero/jni_zero.h"

class BrowserWindowInterface;

// JNI bridge that owns a window-scoped `SidePanelRegistry` and is owned by the
// Java `WindowScopedSidePanelRegistryBridge`.
class WindowScopedSidePanelRegistryBridge final {
 public:
  WindowScopedSidePanelRegistryBridge(JNIEnv* env,
                                      jni_zero::JavaRef<jobject> java_bridge,
                                      BrowserWindowInterface* browser);
  WindowScopedSidePanelRegistryBridge(
      const WindowScopedSidePanelRegistryBridge&) = delete;
  WindowScopedSidePanelRegistryBridge& operator=(
      const WindowScopedSidePanelRegistryBridge&) = delete;

  ~WindowScopedSidePanelRegistryBridge();

  // Implements Java `WindowScopedSidePanelRegistryBridge.Natives#destroy`.
  void Destroy(JNIEnv* env);

  SidePanelRegistry* GetSidePanelRegistryForTesting() const;

 private:
  jni_zero::ScopedJavaLocalRef<jobject> java_bridge() const;

  jni_zero::ScopedJavaGlobalWeakRef java_bridge_;
  std::unique_ptr<SidePanelRegistry> side_panel_registry_;
};

#endif  // CHROME_BROWSER_UI_SIDE_PANEL_INTERNAL_ANDROID_WINDOW_SCOPED_SIDE_PANEL_REGISTRY_BRIDGE_H_
