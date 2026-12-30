// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_AGENT_NAVIGATION_THROTTLE_H_
#define CHROME_BROWSER_AGENTS_AGENT_NAVIGATION_THROTTLE_H_

#include <string>

#include "base/memory/weak_ptr.h"
#include "content/public/browser/navigation_throttle.h"

namespace content {
class NavigationThrottleRegistry;
}  // namespace content

namespace agents {

class AgentService;

// Intercepts primary-main-frame API and renderer-initiated navigations in tabs
// belonging to an active agent task's `allowed_write_tabs`, blocking API
// navigations while actuation is paused by the user and running unpaused
// navigations through `AgentService::ReviewWriteableTabNavigation()`. Also
// intercepts all primary-main-frame navigations in background headless tabs and
// routes them through `AgentService::ReviewHeadlessTabNavigation()` (profile
// origin settings -> Chrome policy stub -> agent self-critic).
class AgentNavigationThrottle : public content::NavigationThrottle {
 public:
  static void MaybeCreateAndAdd(content::NavigationThrottleRegistry& registry);

  AgentNavigationThrottle(content::NavigationThrottleRegistry& registry,
                          base::WeakPtr<AgentService> service,
                          bool is_api_initiated);
  AgentNavigationThrottle(const AgentNavigationThrottle&) = delete;
  AgentNavigationThrottle& operator=(const AgentNavigationThrottle&) = delete;
  ~AgentNavigationThrottle() override;

  // content::NavigationThrottle:
  ThrottleCheckResult WillStartRequest() override;
  ThrottleCheckResult WillRedirectRequest() override;
  ThrottleCheckResult WillFailRequest() override;
  ThrottleCheckResult WillProcessResponse() override;
  const char* GetNameForLogging() override;

 private:
  ThrottleCheckResult CancelIfPausedApiNavigation();
  ThrottleCheckResult WillStartOrRedirectRequest(bool is_redirect);
  void OnReviewDecision(bool is_allowed);

  base::WeakPtr<AgentService> service_;
  const bool is_api_initiated_;
  std::string pending_review_id_;
  base::WeakPtrFactory<AgentNavigationThrottle> weak_ptr_factory_{this};
};

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_AGENT_NAVIGATION_THROTTLE_H_
