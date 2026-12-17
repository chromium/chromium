// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_navigation_throttle.h"

#include <memory>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "build/build_config.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_features.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle_registry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/agents/agent_pane_manager.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "content/public/browser/page_navigator.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace agents {

namespace {

#if !BUILDFLAG(IS_ANDROID)
// Intercepts user-initiated renderer cross-origin link clicks inside a docked
// `kCobrowse` agent pane and opens them in a new foreground tab in the pane's
// browser window instead of navigating the docked pane away.
class AgentPaneLinkThrottle : public content::NavigationThrottle {
 public:
  explicit AgentPaneLinkThrottle(content::NavigationThrottleRegistry& registry)
      : content::NavigationThrottle(registry) {}
  AgentPaneLinkThrottle(const AgentPaneLinkThrottle&) = delete;
  AgentPaneLinkThrottle& operator=(const AgentPaneLinkThrottle&) = delete;
  ~AgentPaneLinkThrottle() override = default;

  ThrottleCheckResult WillStartRequest() override {
    content::NavigationHandle* handle = navigation_handle();
    if (!handle->IsInPrimaryMainFrame() || !handle->IsRendererInitiated() ||
        !handle->HasUserGesture() || handle->WasServerRedirect() ||
        !ui::PageTransitionCoreTypeIs(handle->GetPageTransition(),
                                      ui::PAGE_TRANSITION_LINK)) {
      return PROCEED;
    }

    const GURL& url = handle->GetURL();
    if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS()) {
      return PROCEED;
    }

    content::WebContents* web_contents = handle->GetWebContents();
    if (!web_contents) {
      return PROCEED;
    }
    Profile* profile =
        Profile::FromBrowserContext(web_contents->GetBrowserContext());
    AgentService* service =
        profile ? AgentServiceFactory::GetForProfile(profile) : nullptr;
    AgentPaneManager* pane_manager =
        service ? service->GetPaneManager() : nullptr;
    if (!pane_manager) {
      return PROCEED;
    }

    std::optional<AgentPaneInfo> pane =
        pane_manager->GetPaneForWebContents(web_contents);
    if (!pane || pane->mode != AgentPaneMode::kCobrowse) {
      return PROCEED;
    }

    const Agent* agent = service->GetAgent(pane->agent_id);
    if (!agent || AgentPaneManager::IsUrlAllowedForAgent(*agent, url)) {
      return PROCEED;
    }

    BrowserWindowInterface* window =
        pane->window_id
            ? BrowserWindowInterface::FromSessionID(*pane->window_id)
            : nullptr;
    if (!window || window->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
        window->IsDeleteScheduled()) {
      return PROCEED;
    }

    content::OpenURLParams params =
        content::OpenURLParams::FromNavigationHandle(handle);
    params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    params.frame_tree_node_id = content::FrameTreeNodeId();
    window->OpenURL(params, /*navigation_handle_callback=*/{});
    return CANCEL_AND_IGNORE;
  }

  const char* GetNameForLogging() override { return "AgentPaneLinkThrottle"; }
};
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace

// static
void AgentNavigationThrottle::MaybeCreateAndAdd(
    content::NavigationThrottleRegistry& registry) {
  if (!base::FeatureList::IsEnabled(features::kAgents)) {
    return;
  }

  content::NavigationHandle& handle = registry.GetNavigationHandle();
  if (!handle.IsInPrimaryMainFrame()) {
    return;
  }

  content::WebContents* web_contents = handle.GetWebContents();
  if (!web_contents) {
    return;
  }

  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  AgentService* service =
      profile ? AgentServiceFactory::GetForProfile(profile) : nullptr;
  if (!service) {
    return;
  }

#if !BUILDFLAG(IS_ANDROID)
  if (handle.IsRendererInitiated()) {
    if (AgentPaneManager* pane_manager = service->GetPaneManager()) {
      std::optional<AgentPaneInfo> pane =
          pane_manager->GetPaneForWebContents(web_contents);
      if (pane && pane->mode == AgentPaneMode::kCobrowse) {
        registry.AddThrottle(std::make_unique<AgentPaneLinkThrottle>(registry));
      }
    }
    return;
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  if (handle.IsRendererInitiated() ||
      !(handle.GetPageTransition() & ui::PAGE_TRANSITION_FROM_API)) {
    return;
  }

  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents);
  if (!tab || !service->IsTabInAnyActiveTaskWriteSet(tab->GetHandle())) {
    return;
  }

  registry.AddThrottle(
      std::make_unique<AgentNavigationThrottle>(registry, tab->GetHandle()));
}

AgentNavigationThrottle::AgentNavigationThrottle(
    content::NavigationThrottleRegistry& registry,
    tabs::TabHandle tab_handle)
    : content::NavigationThrottle(registry), tab_handle_(tab_handle) {}

AgentNavigationThrottle::~AgentNavigationThrottle() = default;

content::NavigationThrottle::ThrottleCheckResult
AgentNavigationThrottle::WillStartRequest() {
  return WillStartOrRedirectRequest();
}

content::NavigationThrottle::ThrottleCheckResult
AgentNavigationThrottle::WillRedirectRequest() {
  return WillStartOrRedirectRequest();
}

content::NavigationThrottle::ThrottleCheckResult
AgentNavigationThrottle::WillFailRequest() {
  return GetAgentService()->IsTabActuationPaused(tab_handle_)
             ? CANCEL_AND_IGNORE
             : PROCEED;
}

content::NavigationThrottle::ThrottleCheckResult
AgentNavigationThrottle::WillProcessResponse() {
  return GetAgentService()->IsTabActuationPaused(tab_handle_)
             ? CANCEL_AND_IGNORE
             : PROCEED;
}

const char* AgentNavigationThrottle::GetNameForLogging() {
  return "AgentNavigationThrottle";
}

AgentService* AgentNavigationThrottle::GetAgentService() const {
  content::WebContents* web_contents = navigation_handle()->GetWebContents();
  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  CHECK(profile);
  AgentService* service = AgentServiceFactory::GetForProfile(profile);
  CHECK(service);
  return service;
}

content::NavigationThrottle::ThrottleCheckResult
AgentNavigationThrottle::WillStartOrRedirectRequest() {
  AgentService* service = GetAgentService();

  if (service->IsTabActuationPaused(tab_handle_)) {
    return CANCEL_AND_IGNORE;
  }
  if (!base::FeatureList::IsEnabled(features::kAgentsOriginGating)) {
    return PROCEED;
  }

  // Avoid treating an error page or sandboxed document's URL as a committed
  // origin for same-origin checks.
  content::WebContents* web_contents = navigation_handle()->GetWebContents();
  const GURL source =
      web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin().opaque()
          ? GURL()
          : web_contents->GetLastCommittedURL();
  service->IsNavigationAllowed(
      tab_handle_, source, navigation_handle()->GetURL(),
      base::BindOnce(&AgentNavigationThrottle::OnGatingDecision,
                     weak_ptr_factory_.GetWeakPtr()));
  return DEFER;
}

void AgentNavigationThrottle::OnGatingDecision(bool is_allowed) {
  if (is_allowed) {
    Resume();
    return;
  }
  CancelDeferredNavigation(CANCEL_AND_IGNORE);
}

}  // namespace agents
