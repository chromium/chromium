// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ANDROID_WEBVIEW_BROWSER_PAGE_LOAD_METRICS_AW_NAVIGATION_INITIATOR_H_
#define ANDROID_WEBVIEW_BROWSER_PAGE_LOAD_METRICS_AW_NAVIGATION_INITIATOR_H_

#include <optional>

#include "components/page_load_metrics/browser/navigation_initiator.h"

// `page_load_metrics::NavigationInitiator`s that are specific to
// //android_webview.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused. Both the value and the name must be
// unique across all the layers; use 200-255 for new ones.
//
// Note that an initiator that `ui::PageTransition` can tell (e.g. a link click
// or a reload) must not be defined here. See
// `page_load_metrics::NavigationInitiator` for more details.
//
// LINT.IfChange(AwNavigationInitiator)
namespace aw_navigation_initiator {

// Numeric IDs backing the `NavigationInitiator` definitions below and the
// generated Java `@AwNavigationInitiator` `@IntDef`. Define every new
// initiator's ID here and pass `static_cast<int>(Id::k...)` when defining its
// `NavigationInitiator` constant.
// GENERATED_JAVA_ENUM_PACKAGE: org.chromium.android_webview
// GENERATED_JAVA_CLASS_NAME_OVERRIDE: AwNavigationInitiator
// GENERATED_JAVA_PREFIX_TO_STRIP: k
enum class Id : int {
  // Navigation triggered from framework `WebView.loadUrl()`
  // (`AwContents.loadUrl()`).
  kWebViewLoadUrl = 201,

  // Navigation triggered from AndroidX `WebViewCompat.navigate()`
  // (`AwContents.navigate()`).
  kWebViewNavigate = 202,
};

inline constexpr page_load_metrics::NavigationInitiator kWebViewLoadUrl{
    static_cast<int>(Id::kWebViewLoadUrl), "WebViewLoadUrl"};
inline constexpr page_load_metrics::NavigationInitiator kWebViewNavigate{
    static_cast<int>(Id::kWebViewNavigate), "WebViewNavigate"};
// LINT.ThenChange(
//     //tools/metrics/histograms/metadata/navigation/enums.xml:NavigationInitiatorType,
//     //tools/metrics/histograms/metadata/preloading/histograms.xml:NavigationInitiator
// )

// Resolves a numeric initiator `id` to its `//android_webview`
// `NavigationInitiator`, or returns `std::nullopt` if `id` does not match a
// known `//android_webview` initiator.
inline constexpr std::optional<page_load_metrics::NavigationInitiator> FromId(
    int id) {
  switch (static_cast<Id>(id)) {
    case Id::kWebViewLoadUrl:
      return kWebViewLoadUrl;
    case Id::kWebViewNavigate:
      return kWebViewNavigate;
  }
  return std::nullopt;
}

}  // namespace aw_navigation_initiator

#endif  // ANDROID_WEBVIEW_BROWSER_PAGE_LOAD_METRICS_AW_NAVIGATION_INITIATOR_H_
