// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/side_panel/internal/android/window_scoped_side_panel_registry_bridge.h"

#include <jni.h>

#include <memory>

#include "base/check.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/side_panel/internal/android/jni_headers/WindowScopedSidePanelRegistryBridge_jni.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "third_party/jni_zero/jni_zero.h"

using jni_zero::JavaRef;
using jni_zero::ScopedJavaLocalRef;

// Implements Java `WindowScopedSidePanelRegistryBridge.Natives#create`.
static int64_t JNI_WindowScopedSidePanelRegistryBridge_Create(
    JNIEnv* env,
    JavaRef<JWindowScopedSidePanelRegistryBridge> caller,
    BrowserWindowInterface* browser_window) {
  return reinterpret_cast<intptr_t>(
      new WindowScopedSidePanelRegistryBridge(env, caller, browser_window));
}

WindowScopedSidePanelRegistryBridge::WindowScopedSidePanelRegistryBridge(
    JNIEnv* env,
    JavaRef<JWindowScopedSidePanelRegistryBridge> java_bridge,
    BrowserWindowInterface* browser)
    : java_bridge_(env, java_bridge),
      side_panel_registry_(std::make_unique<SidePanelRegistry>(browser)) {}

WindowScopedSidePanelRegistryBridge::~WindowScopedSidePanelRegistryBridge() {
  java_bridge()->clearNativePtr(jni_zero::AttachCurrentThread());
}

void WindowScopedSidePanelRegistryBridge::Destroy() {
  delete this;
}

SidePanelRegistry*
WindowScopedSidePanelRegistryBridge::GetSidePanelRegistryForTesting() const {
  return side_panel_registry_.get();
}

ScopedJavaLocalRef<JWindowScopedSidePanelRegistryBridge>
WindowScopedSidePanelRegistryBridge::java_bridge() const {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  // `ScopedJavaGlobalWeakRef` is untyped.
  ScopedJavaLocalRef<JWindowScopedSidePanelRegistryBridge> local_ref =
      java_bridge_.get(env).As<JWindowScopedSidePanelRegistryBridge>();

  CHECK(local_ref) << "Java WindowScopedSidePanelRegistryBridge is the sole "
                      "owner of its C++ counterpart, so the Java object "
                      "shouldn't be destroyed before the C++ object";
  return local_ref;
}

DEFINE_JNI(WindowScopedSidePanelRegistryBridge)
