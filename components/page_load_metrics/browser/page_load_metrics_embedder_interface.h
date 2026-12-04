// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PAGE_LOAD_METRICS_BROWSER_PAGE_LOAD_METRICS_EMBEDDER_INTERFACE_H_
#define COMPONENTS_PAGE_LOAD_METRICS_BROWSER_PAGE_LOAD_METRICS_EMBEDDER_INTERFACE_H_

#include <memory>
#include <optional>
#include <string_view>

#include "components/page_load_metrics/browser/navigation_initiator.h"
#include "components/page_load_metrics/browser/navigation_scenario.h"

class GURL;

namespace base {
class OneShotTimer;
}  // namespace base

namespace content {
class NavigationHandle;
class WebContents;
}  // namespace content

namespace page_load_metrics {

class PageLoadTracker;

// This class serves as a functional interface to various chrome// features.
// Impl version is defined in components/page_load_metrics/browser.
class PageLoadMetricsEmbedderInterface {
 public:
  virtual ~PageLoadMetricsEmbedderInterface() = default;
  virtual bool IsNewTabPageUrl(const GURL& url) = 0;
  virtual void RegisterObservers(
      PageLoadTracker* metrics,
      content::NavigationHandle* navigation_handle) = 0;

  // Returns the navigation scenario classification for the given navigation.
  //
  // Embedders implement this method to categorize navigations based on
  // embedder-specific state (such as browser startup completion or window
  // counts).
  virtual NavigationScenario GetNavigationScenario(
      content::NavigationHandle* navigation_handle) const = 0;

  // Returns the embedder-supplied `NavigationInitiator` for
  // `navigation_handle`, if any (e.g. from upfront `NavigationUIData`).
  virtual std::optional<NavigationInitiator> GetNavigationInitiator(
      content::NavigationHandle& navigation_handle) const = 0;

  virtual std::unique_ptr<base::OneShotTimer> CreateTimer() = 0;
  virtual bool HasWebUIConfig(const GURL& url) = 0;
  virtual bool IsNoStatePrefetch(content::WebContents* web_contents) = 0;
  virtual bool IsExtensionUrl(const GURL& url) = 0;
  virtual bool IsNonTabWebUI(const GURL& url) = 0;
  virtual bool IsInternalWebUI(const GURL& url) = 0;
  virtual bool ShouldObserveScheme(std::string_view scheme) = 0;
};

}  // namespace page_load_metrics

#endif  // COMPONENTS_PAGE_LOAD_METRICS_BROWSER_PAGE_LOAD_METRICS_EMBEDDER_INTERFACE_H_
