// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/browser_window/internal/android/android_base_window.h"

#include <jni.h>

#include "base/android/jni_array.h"
#include "base/notimplemented.h"
#include "base/notreached.h"
#include "chrome/browser/ui/browser_window/internal/jni/AndroidBaseWindow_jni.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/window_android.h"
#include "ui/base/ui_base_types.h"
#include "ui/gfx/geometry/rect.h"

namespace {
using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaLocalRef;
}  // namespace

// Implements Java |AndroidBaseWindow.Natives#create|.
static int64_t JNI_AndroidBaseWindow_Create(
    JavaRef<JAndroidBaseWindow> caller) {
  return reinterpret_cast<intptr_t>(new AndroidBaseWindow(caller));
}

AndroidBaseWindow::AndroidBaseWindow(
    JavaRef<JAndroidBaseWindow> java_android_base_window)
    : java_android_base_window_(java_android_base_window) {}

AndroidBaseWindow::~AndroidBaseWindow() {
  java_android_base_window_->clearNativePtr(AttachCurrentThread());
}

void AndroidBaseWindow::Destroy() {
  delete this;
}

bool AndroidBaseWindow::IsActive() const {
  return java_android_base_window_->isActive(AttachCurrentThread());
}

bool AndroidBaseWindow::IsMaximized() const {
  return java_android_base_window_->isMaximized(AttachCurrentThread());
}

bool AndroidBaseWindow::IsMinimized() const {
  return java_android_base_window_->isMinimized(AttachCurrentThread());
}

bool AndroidBaseWindow::IsFullscreen() const {
  return java_android_base_window_->isFullscreen(AttachCurrentThread());
}

gfx::NativeWindow AndroidBaseWindow::GetNativeWindow() const {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JWindowAndroid> j_window_android =
      java_android_base_window_->getWindowAndroid(env);
  return ui::WindowAndroid::FromJavaWindowAndroid(j_window_android);
}

gfx::Rect AndroidBaseWindow::GetRestoredBounds() const {
  std::vector<int> sizes =
      java_android_base_window_->getRestoredBounds(AttachCurrentThread());
  gfx::Rect bounds = gfx::Rect(
      /*x=*/sizes[0], /*y=*/sizes[1], /*width=*/sizes[2], /*height=*/sizes[3]);
  return bounds;
}

ui::mojom::WindowShowState AndroidBaseWindow::GetRestoredState() const {
  NOTREACHED();
}

gfx::Rect AndroidBaseWindow::GetBounds() const {
  std::vector<int> sizes =
      java_android_base_window_->getBounds(AttachCurrentThread());
  gfx::Rect bounds = gfx::Rect(
      /*x=*/sizes[0], /*y=*/sizes[1], /*width=*/sizes[2], /*height=*/sizes[3]);
  return bounds;
}

void AndroidBaseWindow::Show() {
  java_android_base_window_->show(AttachCurrentThread());
}

void AndroidBaseWindow::Hide() {
  NOTREACHED();
}

bool AndroidBaseWindow::IsVisible() const {
  return java_android_base_window_->isVisible(AttachCurrentThread());
}

void AndroidBaseWindow::ShowInactive() {
  java_android_base_window_->showInactive(AttachCurrentThread());
}

void AndroidBaseWindow::Close() {
  java_android_base_window_->close(AttachCurrentThread());
}

void AndroidBaseWindow::Activate() {
  java_android_base_window_->activate(AttachCurrentThread());
}

void AndroidBaseWindow::Deactivate() {
  java_android_base_window_->deactivate(AttachCurrentThread());
}

bool AndroidBaseWindow::CanResize(
    ui::WindowResizePrecheckResult& result) const {
  result = static_cast<ui::WindowResizePrecheckResult>(
      java_android_base_window_->canResize(AttachCurrentThread()));
  return result == ui::WindowResizePrecheckResult::kOk;
}

void AndroidBaseWindow::Maximize() {
  java_android_base_window_->maximize(AttachCurrentThread());
}

void AndroidBaseWindow::Minimize() {
  java_android_base_window_->minimize(AttachCurrentThread());
}

void AndroidBaseWindow::Restore() {
  java_android_base_window_->restore(AttachCurrentThread());
}

void AndroidBaseWindow::SetBounds(const gfx::Rect& bounds) {
  java_android_base_window_->setBounds(AttachCurrentThread(), bounds.x(),
                                       bounds.y(), bounds.right(),
                                       bounds.bottom());
}

void AndroidBaseWindow::FlashFrame(bool flash) {
  // As of Sep 16, 2025, Android OS didn't support |FlashFrame|.
}

ui::ZOrderLevel AndroidBaseWindow::GetZOrderLevel() const {
  return ui::ZOrderLevel::kNormal;
}

void AndroidBaseWindow::SetZOrderLevel(ui::ZOrderLevel order) {
  // Android doesn't support |SetZOrderLevel|.
  // Per documentation of |ui::ZOrderLevel|, Android ZOrderLevel should always
  // be |ui::ZOrderLevel::kNormal|.
}

DEFINE_JNI(AndroidBaseWindow)
