// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEB_APPLICATIONS_TABBED_WEB_APP_NAVIGATION_THROTTLE_H_
#define CHROME_BROWSER_UI_WEB_APPLICATIONS_TABBED_WEB_APP_NAVIGATION_THROTTLE_H_

#include "content/public/browser/navigation_throttle.h"

class BrowserWindowInterface;

namespace web_app {

class AppBrowserController;

// A navigation throttle that helps tabbed web apps with a pinned home tab
// to open links in the correct tab.
//
// The throttle cancels the navigation and posts the work in the other tab (open
// a new tab, or navigate and activate the home tab) as a task.
// `WillStartRequest()` can run deep inside other code that started the
// navigation, for example `NavigationController::LoadIfNecessary()`. If the
// throttle navigated or activated another tab synchronously, that code could
// use objects that the other tab deleted.
class TabbedWebAppNavigationThrottle : public content::NavigationThrottle {
 public:
  // Returns a navigation throttle when the navigation is happening inside
  // a tabbed web app and the tabbed web app has a pinned home tab.
  static void MaybeCreateAndAdd(content::NavigationThrottleRegistry& registry);

  explicit TabbedWebAppNavigationThrottle(
      content::NavigationThrottleRegistry& registry);
  ~TabbedWebAppNavigationThrottle() override;

  // content::NavigationThrottle:
  ThrottleCheckResult WillStartRequest() override;
  ThrottleCheckResult WillRedirectRequest() override;
  const char* GetNameForLogging() override;

 private:
  // Links clicked from the home tab should open in a new app tab. Posts a task
  // that opens the navigation URL in a new tab.
  void OpenInNewTab();
  // Navigations to the home tab URL should open in the home tab. Posts a task
  // that navigates and activates the home tab, and closes the navigating tab
  // when `close_blank_tab` is true.
  void FocusHomeTab(BrowserWindowInterface& browser_window,
                    const AppBrowserController& app_controller,
                    bool close_blank_tab);
};

}  // namespace web_app

#endif  // CHROME_BROWSER_UI_WEB_APPLICATIONS_TABBED_WEB_APP_NAVIGATION_THROTTLE_H_
