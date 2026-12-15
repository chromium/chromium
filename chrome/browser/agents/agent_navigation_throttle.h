// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_AGENT_NAVIGATION_THROTTLE_H_
#define CHROME_BROWSER_AGENTS_AGENT_NAVIGATION_THROTTLE_H_

#include "base/memory/weak_ptr.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_throttle.h"

namespace content {
class NavigationThrottleRegistry;
}  // namespace content

namespace agents {

class AgentService;

// Gates browser-initiated API navigations (such as WebDriver BiDi
// `browsingContext.navigate`) in tabs belonging to an active agent task's
// `allowed_write_tabs`, blocking navigations while actuation is paused by the
// user and checking unpaused navigations against the task's `allowed_origins`.
class AgentNavigationThrottle : public content::NavigationThrottle {
 public:
  static void MaybeCreateAndAdd(content::NavigationThrottleRegistry& registry);

  AgentNavigationThrottle(content::NavigationThrottleRegistry& registry,
                          tabs::TabHandle tab_handle);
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
  AgentService* GetAgentService() const;
  ThrottleCheckResult WillStartOrRedirectRequest();
  void OnGatingDecision(bool is_allowed);

  const tabs::TabHandle tab_handle_;
  base::WeakPtrFactory<AgentNavigationThrottle> weak_ptr_factory_{this};
};

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_AGENT_NAVIGATION_THROTTLE_H_
