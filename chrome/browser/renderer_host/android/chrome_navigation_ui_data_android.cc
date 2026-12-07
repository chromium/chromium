// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/renderer_host/chrome_navigation_ui_data.h"

#include <optional>

#include "base/android/jni_android.h"
#include "content/public/browser/navigation_ui_data.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/renderer_host/android/chrome_navigation_ui_data_jni/ChromeNavigationUiData_jni.h"

static int64_t JNI_ChromeNavigationUiData_Create(
    JNIEnv* env,
    std::optional<int64_t> bookmark_id,
    std::optional<int64_t> twa_launch_token,
    bool force_no_https_upgrade) {
  ChromeNavigationUIData* ui_data =
      new ChromeNavigationUIData(/*navigation_initiator=*/std::nullopt);
  ui_data->set_bookmark_id(bookmark_id);
  ui_data->set_twa_launch_token(twa_launch_token);
  ui_data->set_force_no_https_upgrade(force_no_https_upgrade);
  return reinterpret_cast<intptr_t>(
      static_cast<content::NavigationUIData*>(ui_data));
}

DEFINE_JNI(ChromeNavigationUiData)
