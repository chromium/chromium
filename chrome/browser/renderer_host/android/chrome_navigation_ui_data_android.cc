// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/renderer_host/chrome_navigation_ui_data.h"

#include <cstdint>
#include <optional>

#include "base/check.h"
#include "chrome/browser/page_load_metrics/chrome_navigation_initiator.h"
#include "components/page_load_metrics/browser/navigation_initiator.h"
#include "content/public/browser/navigation_ui_data.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/renderer_host/android/chrome_navigation_ui_data_jni/ChromeNavigationUiData_jni.h"

static int64_t JNI_ChromeNavigationUiData_Create(
    JNIEnv* env,
    std::optional<int64_t> bookmark_id,
    std::optional<int64_t> twa_launch_token,
    bool force_no_https_upgrade,
    std::optional<int32_t> navigation_initiator_id) {
  std::optional<page_load_metrics::NavigationInitiator> navigation_initiator;
  if (navigation_initiator_id.has_value()) {
    navigation_initiator =
        chrome_navigation_initiator::FromId(*navigation_initiator_id);
    CHECK(navigation_initiator.has_value())
        << "Unknown ChromeNavigationInitiator id: " << *navigation_initiator_id;
  }
  ChromeNavigationUIData* ui_data =
      new ChromeNavigationUIData(navigation_initiator);
  ui_data->set_bookmark_id(bookmark_id);
  ui_data->set_twa_launch_token(twa_launch_token);
  ui_data->set_force_no_https_upgrade(force_no_https_upgrade);
  return reinterpret_cast<intptr_t>(
      static_cast<content::NavigationUIData*>(ui_data));
}

DEFINE_JNI(ChromeNavigationUiData)
