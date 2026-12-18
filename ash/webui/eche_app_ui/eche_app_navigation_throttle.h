// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ASH_WEBUI_ECHE_APP_UI_ECHE_APP_NAVIGATION_THROTTLE_H_
#define ASH_WEBUI_ECHE_APP_UI_ECHE_APP_NAVIGATION_THROTTLE_H_

#include "content/public/browser/navigation_throttle.h"

namespace content {
class NavigationThrottleRegistry;
class WebContents;
}  // namespace content

namespace ash::eche_app {

// Restricts navigations to chrome://eche-app and chrome-untrusted://eche-app
// to WebContents explicitly marked as an allowed Eche host (i.e., EcheTray's
// AshWebView).
class EcheAppNavigationThrottle : public content::NavigationThrottle {
 public:
  explicit EcheAppNavigationThrottle(
      content::NavigationThrottleRegistry& registry);
  ~EcheAppNavigationThrottle() override;

  EcheAppNavigationThrottle(const EcheAppNavigationThrottle&) = delete;
  EcheAppNavigationThrottle& operator=(const EcheAppNavigationThrottle&) =
      delete;

  // Marks `web_contents` as allowed to host chrome://eche-app and
  // chrome-untrusted://eche-app navigations.
  static void AllowWebContents(content::WebContents* web_contents);

  static void MaybeCreateAndAdd(content::NavigationThrottleRegistry& registry);

  // content::NavigationThrottle:
  ThrottleCheckResult WillStartRequest() override;
  const char* GetNameForLogging() override;
};

}  // namespace ash::eche_app

#endif  // ASH_WEBUI_ECHE_APP_UI_ECHE_APP_NAVIGATION_THROTTLE_H_
