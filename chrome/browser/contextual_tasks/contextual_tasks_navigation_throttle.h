// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_NAVIGATION_THROTTLE_H_
#define CHROME_BROWSER_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_NAVIGATION_THROTTLE_H_

#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/navigation_throttle_registry.h"

namespace content {
class WebContents;
}  // namespace content

namespace contextual_tasks {

// A navigation throttle used for the "Contextual Tasks" feature. This throttle
// delegates the decision of whether we intercept out to the
// `ContextualTasksUiService`. If this throttle is created, the action is always
// to cancel the navigation.
class ContextualTasksNavigationThrottle : public content::NavigationThrottle {
 public:
  using ThrottleCheckResult = content::NavigationThrottle::ThrottleCheckResult;

  explicit ContextualTasksNavigationThrottle(
      content::NavigationThrottleRegistry& registry);
  ContextualTasksNavigationThrottle(const ContextualTasksNavigationThrottle&) =
      delete;
  ContextualTasksNavigationThrottle& operator=(
      const ContextualTasksNavigationThrottle&) = delete;
  ~ContextualTasksNavigationThrottle() override;

  const char* GetNameForLogging() override;
  ThrottleCheckResult WillStartRequest() override;
  ThrottleCheckResult WillRedirectRequest() override;
  ThrottleCheckResult WillCommitWithoutUrlLoader() override;

  // Adds the navigation throttle if the URL being navigated to and its host
  // WebContents meet specific criteria. See `ContextualTasksUiService` for more
  // details.
  static void MaybeCreateAndAdd(content::NavigationThrottleRegistry& registry);

  // Adds the navigation throttle for commits without a URL loader when
  // targeting a guest opener or a renderer-initiated non-prerender navigation
  // inside a rearchitected side panel.
  static void MaybeCreateAndAddForCommitWithoutUrlLoader(
      content::NavigationThrottleRegistry& registry);

 private:
  // A helper to handle both normal navigation and reidrects.
  ThrottleCheckResult ProcessNavigation();

  // Returns whether a renderer-initiated navigation targeting the side panel
  // must be canceled (cross-WebContents hijacking or disallowed empty/non-HTTP
  // outermost main-frame commits).
  bool ShouldCancelSidePanelNavigation(bool is_commit_without_url_loader) const;
};

}  // namespace contextual_tasks

#endif  // CHROME_BROWSER_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_NAVIGATION_THROTTLE_H_
