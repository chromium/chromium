// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_BROWSER_WINDOW_INTERNAL_ANDROID_ANDROID_BASE_WINDOW_H_
#define CHROME_BROWSER_UI_BROWSER_WINDOW_INTERNAL_ANDROID_ANDROID_BASE_WINDOW_H_

#include "chrome/browser/ui/browser_window/internal/jni/AndroidBaseWindow_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/base/base_window.h"

// Android implementation of |ui::BaseWindow|.
class AndroidBaseWindow final : public ui::BaseWindow {
 public:
  explicit AndroidBaseWindow(
      jni_zero::JavaRef<JAndroidBaseWindow> java_android_base_window);
  AndroidBaseWindow(const AndroidBaseWindow&) = delete;
  AndroidBaseWindow& operator=(const AndroidBaseWindow&) = delete;
  ~AndroidBaseWindow();

  // Implements Java |AndroidBaseWindow.Natives#destroy|.
  void Destroy();

  // Implements |ui::BaseWindow|.
  bool IsActive() const override;
  bool IsMaximized() const override;
  bool IsMinimized() const override;
  bool IsFullscreen() const override;
  gfx::NativeWindow GetNativeWindow() const override;
  gfx::Rect GetRestoredBounds() const override;
  ui::mojom::WindowShowState GetRestoredState() const override;
  gfx::Rect GetBounds() const override;
  void Show() override;
  void Hide() override;
  bool IsVisible() const override;
  void ShowInactive() override;
  void Close() override;
  void Activate() override;
  void Deactivate() override;
  bool CanResize(ui::WindowResizePrecheckResult& result) const override;
  void Maximize() override;
  void Minimize() override;
  void Restore() override;
  void SetBounds(const gfx::Rect& bounds) override;
  void FlashFrame(bool flash) override;
  ui::ZOrderLevel GetZOrderLevel() const override;
  void SetZOrderLevel(ui::ZOrderLevel order) override;

 private:
  jni_zero::ScopedJavaGlobalRef<JAndroidBaseWindow> java_android_base_window_;
};

#endif  // CHROME_BROWSER_UI_BROWSER_WINDOW_INTERNAL_ANDROID_ANDROID_BASE_WINDOW_H_
