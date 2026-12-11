// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/aw_navigation_ui_data.h"

#include <memory>
#include <optional>

namespace android_webview {

AwNavigationUIData::AwNavigationUIData(
    std::optional<page_load_metrics::NavigationInitiator> navigation_initiator)
    : navigation_initiator_(navigation_initiator) {}

AwNavigationUIData::~AwNavigationUIData() = default;

std::unique_ptr<content::NavigationUIData> AwNavigationUIData::Clone() {
  return std::make_unique<AwNavigationUIData>(navigation_initiator_);
}

std::unique_ptr<content::NavigationUIData>
AwNavigationUIData::MaybeCreateForRedispatchedNavigation() {
  if (!navigation_initiator_.has_value()) {
    return nullptr;
  }
  return std::make_unique<AwNavigationUIData>(navigation_initiator_);
}

}  // namespace android_webview
