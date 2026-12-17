// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_BLOCKED_CONTENT_AD_SCRIPT_NAVIGATION_THROTTLE_H_
#define CHROME_BROWSER_UI_BLOCKED_CONTENT_AD_SCRIPT_NAVIGATION_THROTTLE_H_

#include "base/feature_list.h"
#include "content/public/browser/navigation_throttle.h"

namespace content {
class NavigationThrottleRegistry;
}

BASE_DECLARE_FEATURE(kBlockAdScriptMainFrameNavigationsWithoutUserGesture);

// A throttle that observes renderer-initiated cross-site main-frame navigations
// triggered by ad scripts without user gesture and records metrics for them.
// When `kBlockAdScriptMainFrameNavigationsWithoutUserGesture` is enabled, it
// also blocks the navigation and emits a DevTools issue and W3C intervention
// report.
class AdScriptNavigationThrottle : public content::NavigationThrottle {
 public:
  // Creates and adds an AdScriptNavigationThrottle if the navigation is in the
  // primary main frame.
  static void MaybeCreateAndAdd(content::NavigationThrottleRegistry& registry);

  explicit AdScriptNavigationThrottle(
      content::NavigationThrottleRegistry& registry);
  AdScriptNavigationThrottle(const AdScriptNavigationThrottle&) = delete;
  AdScriptNavigationThrottle& operator=(const AdScriptNavigationThrottle&) =
      delete;
  ~AdScriptNavigationThrottle() override;

  // content::NavigationThrottle:
  ThrottleCheckResult WillProcessResponse() override;
  const char* GetNameForLogging() override;

 private:
  // Whether the WebContents was visible when the throttle was created.
  bool started_in_foreground_ = false;
};

#endif  // CHROME_BROWSER_UI_BLOCKED_CONTENT_AD_SCRIPT_NAVIGATION_THROTTLE_H_
