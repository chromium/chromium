// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/extensions/side_panel/internal/extension_side_panel_contents_android.h"

#include "base/check.h"
#include "base/feature_list.h"
#include "chrome/browser/extensions/extension_view_host.h"
#include "components/input/native_web_keyboard_event.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/ui_android_features.h"
#include "ui/android/window_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/ui/android/extensions/side_panel/internal/jni/ExtensionSidePanelContents_jni.h"

namespace extensions {

namespace {

jni_zero::ScopedJavaLocalRef<JExtensionSidePanelContents> CreateJavaObject(
    ExtensionViewHost* host,
    ui::WindowAndroid* window_android) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return ExtensionSidePanelContentsJni::create(env, host->host_contents(),
                                               window_android->GetJavaObject());
}

jni_zero::ScopedJavaLocalRef<JView> GetViewFromJavaObject(
    jni_zero::JavaRef<JExtensionSidePanelContents> java_obj) {
  if (!java_obj) {
    return nullptr;
  }
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return java_obj->getView(env);
}

}  // namespace

ExtensionSidePanelContentsAndroid::ExtensionSidePanelContentsAndroid(
    ExtensionViewHost* host,
    ui::WindowAndroid* window_android)
    : ExtensionSidePanelContentsAndroid(
          host,
          CreateJavaObject(host, window_android)) {}

ExtensionSidePanelContentsAndroid::ExtensionSidePanelContentsAndroid(
    ExtensionViewHost* host,
    jni_zero::JavaRef<JExtensionSidePanelContents> java_object)
    : SidePanelNativeViewAndroid(GetViewFromJavaObject(java_object)),
      host_(host),
      java_object_(java_object) {
  CHECK(host_);
  // `java_object_` may be null if Java-side initialization failed (e.g.
  // uninitialized window context) or in tests.
  if (java_object_) {
    host_->set_view(this);
    host_->CreateRendererSoon();
  }
}

ExtensionSidePanelContentsAndroid::~ExtensionSidePanelContentsAndroid() {
  if (java_object_) {
    host_->set_view(nullptr);
    JNIEnv* env = jni_zero::AttachCurrentThread();
    java_object_->destroy(env);
  }
  for (auto& observer : observers_) {
    observer.OnViewDestroying();
  }
}

void ExtensionSidePanelContentsAndroid::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void ExtensionSidePanelContentsAndroid::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

// ExtensionView overrides:
void ExtensionSidePanelContentsAndroid::ResizeDueToAutoResize(
    content::WebContents* /*web_contents*/,
    const gfx::Size& /*new_size*/) {
  // Side panels are sized and managed by the browser UI container rather than
  // auto-resizing to content.
}

void ExtensionSidePanelContentsAndroid::RenderFrameCreated(
    content::RenderFrameHost* /*render_frame_host*/) {
  // No frame-specific setup needed for side panels.
}

bool ExtensionSidePanelContentsAndroid::HandleKeyboardEvent(
    content::WebContents* /*source*/,
    const input::NativeWebKeyboardEvent& event) {
  if (!base::FeatureList::IsEnabled(ui::kAndroidUnifiedKeyboardShortcuts) ||
      !java_object_ || event.os_event.is_null()) {
    return false;
  }
  JNIEnv* env = jni_zero::AttachCurrentThread();
  // `gfx::NativeEvent` is an untyped `jobject` ref on Android; for a
  // `NativeWebKeyboardEvent` it holds a `KeyEvent`.
  return java_object_->handleKeyboardEvent(env, event.os_event.As<JKeyEvent>());
}

void ExtensionSidePanelContentsAndroid::OnLoaded() {
  // Side panel visibility and `onOpened` dispatch are handled by
  // ExtensionSidePanelCoordinator.
}

}  // namespace extensions
