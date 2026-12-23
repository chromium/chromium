// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/side_panel/android/side_panel_native_view_android.h"

SidePanelNativeViewAndroid::SidePanelNativeViewAndroid(
    jni_zero::JavaRef<JView> view)
    : view_(view) {}

SidePanelNativeViewAndroid::SidePanelNativeViewAndroid(
    jni_zero::JavaRef<JView> view,
    jni_zero::JavaRef<JSidePanelBackPressDelegate> back_press_delegate)
    : view_(view), back_press_delegate_(back_press_delegate) {}

SidePanelNativeViewAndroid::~SidePanelNativeViewAndroid() = default;
