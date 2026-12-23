// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_SIDE_PANEL_ANDROID_SIDE_PANEL_NATIVE_VIEW_ANDROID_H_
#define CHROME_BROWSER_UI_SIDE_PANEL_ANDROID_SIDE_PANEL_NATIVE_VIEW_ANDROID_H_

#include "chrome/browser/ui/side_panel/android/jni_headers/SidePanelBackPressDelegate_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/ui_android_jni_headers/ViewAndroidDelegate_shared_jni.h"
#include "ui/base/class_property.h"

class SidePanelNativeViewAndroid : public ui::PropertyHandler {
 public:
  explicit SidePanelNativeViewAndroid(jni_zero::JavaRef<JView> view);
  // `back_press_delegate` is an optional Java `SidePanelBackPressDelegate`
  // that lets the content handle back.
  SidePanelNativeViewAndroid(
      jni_zero::JavaRef<JView> view,
      jni_zero::JavaRef<JSidePanelBackPressDelegate> back_press_delegate);
  ~SidePanelNativeViewAndroid() override;

  const jni_zero::JavaRef<JView>& view() const { return view_; }
  const jni_zero::JavaRef<JSidePanelBackPressDelegate>& back_press_delegate()
      const {
    return back_press_delegate_;
  }

 private:
  jni_zero::ScopedJavaGlobalRef<JView> view_;
  jni_zero::ScopedJavaGlobalRef<JSidePanelBackPressDelegate>
      back_press_delegate_;
};

#endif  // CHROME_BROWSER_UI_SIDE_PANEL_ANDROID_SIDE_PANEL_NATIVE_VIEW_ANDROID_H_
