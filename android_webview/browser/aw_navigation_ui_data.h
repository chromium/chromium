// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ANDROID_WEBVIEW_BROWSER_AW_NAVIGATION_UI_DATA_H_
#define ANDROID_WEBVIEW_BROWSER_AW_NAVIGATION_UI_DATA_H_

#include <memory>
#include <optional>

#include "components/page_load_metrics/browser/navigation_initiator.h"
#include "content/public/browser/navigation_ui_data.h"

namespace android_webview {

// Carries `//android_webview` navigation metadata supplied upfront on
// `LoadUrlParams`.
//
// This is the sole production subclass of `content::NavigationUIData` in
// `//android_webview`; future WebView navigation metadata should be added as
// members here rather than introducing a second subclass.
class AwNavigationUIData final : public content::NavigationUIData {
 public:
  // Creates an upfront instance. `navigation_initiator` must be passed
  // explicitly (`std::nullopt` if the caller has none).
  explicit AwNavigationUIData(
      std::optional<page_load_metrics::NavigationInitiator>
          navigation_initiator);
  AwNavigationUIData(const AwNavigationUIData&) = delete;
  AwNavigationUIData& operator=(const AwNavigationUIData&) = delete;
  ~AwNavigationUIData() override;

  // content::NavigationUIData:
  std::unique_ptr<content::NavigationUIData> Clone() override;
  std::unique_ptr<content::NavigationUIData>
  MaybeCreateForRedispatchedNavigation() override;

  std::optional<page_load_metrics::NavigationInitiator> navigation_initiator()
      const {
    return navigation_initiator_;
  }

 private:
  // Lifecycle:
  // - Creation: Set at construction.
  // - Same-navigation copy (`Clone()`): Copied.
  // - Re-dispatch (`MaybeCreateForRedispatchedNavigation()`): Kept.
  const std::optional<page_load_metrics::NavigationInitiator>
      navigation_initiator_;
};

}  // namespace android_webview

#endif  // ANDROID_WEBVIEW_BROWSER_AW_NAVIGATION_UI_DATA_H_
