// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_PERSISTENT_WIDGETS_PERSISTENT_WIDGET_NAVIGATION_THROTTLE_H_
#define CONTENT_BROWSER_PERSISTENT_WIDGETS_PERSISTENT_WIDGET_NAVIGATION_THROTTLE_H_

#include "base/types/pass_key.h"
#include "content/public/browser/navigation_throttle.h"
#include "url/origin.h"

namespace content {

// Enforces that the main frame of a persistent widget
// (FrameType::kPersistentWidgetMainFrame) only navigates to non-opaque origins
// that are same-origin with both its outer embedding document and the outermost
// main frame. Subframes inside a persistent widget (FrameType::kSubframe) are
// not restricted by this throttle and may load cross-origin content normally.
class PersistentWidgetNavigationThrottle : public NavigationThrottle {
 public:
  static void MaybeCreateAndAdd(NavigationThrottleRegistry& registry);

  PersistentWidgetNavigationThrottle(
      base::PassKey<PersistentWidgetNavigationThrottle>,
      NavigationThrottleRegistry& registry);
  PersistentWidgetNavigationThrottle(
      const PersistentWidgetNavigationThrottle&) = delete;
  PersistentWidgetNavigationThrottle& operator=(
      const PersistentWidgetNavigationThrottle&) = delete;
  ~PersistentWidgetNavigationThrottle() override;

  // NavigationThrottle:
  ThrottleCheckResult WillStartRequest() override;
  ThrottleCheckResult WillRedirectRequest() override;
  ThrottleCheckResult WillProcessResponse() override;
  ThrottleCheckResult WillCommitWithoutUrlLoader() override;
  const char* GetNameForLogging() override;

 private:
  ThrottleCheckResult CheckOrigin(const url::Origin& target_origin);
};

}  // namespace content

#endif  // CONTENT_BROWSER_PERSISTENT_WIDGETS_PERSISTENT_WIDGET_NAVIGATION_THROTTLE_H_
