// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_navigation_throttle.h"

#include <memory>
#include <optional>
#include <utility>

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
#include "chrome/browser/agents/agent_headless_tab_manager.h"
#include "chrome/browser/agents/agent_pane_manager.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "content/public/browser/page_navigator.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace agents {

namespace {

#if !BUILDFLAG(IS_ANDROID)
// Returns true if external links in `pane` should open in a new tab instead of
// navigating it away: if it is docked, or if it is privileged (see
// `pwc::PrivilegedWebContents`), which can't leave the agent's origin.
bool OpensExternalLinksInNewTab(const AgentPaneInfo& pane,
                                content::WebContents& web_contents) {
  return pane.mode == AgentPaneMode::kCobrowse || web_contents.IsPrivileged();
}

// Intercepts user-initiated renderer cross-origin link clicks inside an agent
// pane that `OpensExternalLinksInNewTab()`, and opens them in a new foreground
// tab, in the pane's browser window if it can have tabs.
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
    if (!pane || !OpensExternalLinksInNewTab(*pane, *web_contents)) {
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
    const BrowserWindowInterface::Type expected_type =
        pane->mode == AgentPaneMode::kPip
            ? BrowserWindowInterface::TYPE_FLOATING
            : BrowserWindowInterface::TYPE_NORMAL;
    if (!window || window->GetType() != expected_type ||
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

struct NavigationTarget {
  tabs::TabHandle tab_handle;
  std::optional<int> headless_tab_id;
};

// Resolves the live ownership of `web_contents` (headless tab vs. normal tab)
// on every throttle callback so mid-navigation `adoptFromTab()` cannot bypass
// redirect gating and `toTab()` does not fail closed on a stale headless ID.
NavigationTarget ResolveNavigationTarget(const AgentService& service,
                                         content::WebContents* web_contents) {
  if (!web_contents) {
    return {};
  }
#if !BUILDFLAG(IS_ANDROID)
  if (const AgentHeadlessTabManager* headless =
          service.GetHeadlessTabManager()) {
    if (std::optional<AgentHeadlessTabInfo> htab =
            headless->GetByWebContents(web_contents)) {
      return {.headless_tab_id = htab->id};
    }
  }
#endif  // !BUILDFLAG(IS_ANDROID)
  if (tabs::TabInterface* tab =
          tabs::TabInterface::MaybeGetFromContents(web_contents)) {
    return {.tab_handle = tab->GetHandle()};
  }
  return {};
}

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
      if (pane && OpensExternalLinksInNewTab(*pane, *web_contents)) {
        registry.AddThrottle(std::make_unique<AgentPaneLinkThrottle>(registry));
        if (pane->mode == AgentPaneMode::kCobrowse) {
          return;
        }
      }
    }
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  const bool is_renderer_initiated = handle.IsRendererInitiated();
  // Key off `PAGE_TRANSITION_FROM_API` directly so extension APIs like
  // `chrome.tabs.update()` (which set both `is_renderer_initiated` and
  // `PAGE_TRANSITION_FROM_API`) are classified as API-initiated rather than
  // plain page/renderer navigations.
  const bool is_api_initiated =
      (handle.GetPageTransition() & ui::PAGE_TRANSITION_FROM_API) != 0;

#if !BUILDFLAG(IS_ANDROID)
  // Background headless tabs have no browser UI/omnibox user, so gate every
  // primary main-frame navigation against the owning task's origin policy.
  if (const AgentHeadlessTabManager* headless =
          service->GetHeadlessTabManager()) {
    if (std::optional<AgentHeadlessTabInfo> htab =
            headless->GetByWebContents(web_contents)) {
      registry.AddThrottle(std::make_unique<AgentNavigationThrottle>(
          registry, service->GetWeakPtr(), is_api_initiated));
      return;
    }
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  // TODO(crbug.com/593046030): Navigations that begin before `adoptFromTab()`
  // without an attached throttle (explicit browser-UI navigations or unlocked
  // user-gesture renderer navigations) are not retroactively throttled if the
  // tab is later adopted mid-navigation; cancel non-committed navigations on
  // adoption or attach a throttle to all writeable-tab navigations before
  // launch.
  if (!is_api_initiated && !is_renderer_initiated) {
    // Skip explicit user browser-UI navigations (e.g. omnibox, bookmarks).
    return;
  }

  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents);
  if (!tab || !service->IsTabInAnyActiveTaskWriteSet(tab->GetHandle())) {
    return;
  }

  registry.AddThrottle(std::make_unique<AgentNavigationThrottle>(
      registry, service->GetWeakPtr(), is_api_initiated));
}

AgentNavigationThrottle::AgentNavigationThrottle(
    content::NavigationThrottleRegistry& registry,
    base::WeakPtr<AgentService> service,
    bool is_api_initiated)
    : content::NavigationThrottle(registry),
      service_(std::move(service)),
      is_api_initiated_(is_api_initiated) {}

AgentNavigationThrottle::~AgentNavigationThrottle() {
  if (service_ && !pending_review_id_.empty()) {
    service_->CancelPendingNavigationReview(pending_review_id_);
  }
}

content::NavigationThrottle::ThrottleCheckResult
AgentNavigationThrottle::WillStartRequest() {
  return WillStartOrRedirectRequest(/*is_redirect=*/false);
}

content::NavigationThrottle::ThrottleCheckResult
AgentNavigationThrottle::WillRedirectRequest() {
  return WillStartOrRedirectRequest(/*is_redirect=*/true);
}

content::NavigationThrottle::ThrottleCheckResult
AgentNavigationThrottle::WillFailRequest() {
  return CancelIfPausedApiNavigation();
}

content::NavigationThrottle::ThrottleCheckResult
AgentNavigationThrottle::WillProcessResponse() {
  return CancelIfPausedApiNavigation();
}

content::NavigationThrottle::ThrottleCheckResult
AgentNavigationThrottle::CancelIfPausedApiNavigation() {
  if (!is_api_initiated_ || !service_) {
    return PROCEED;
  }
  const NavigationTarget target =
      ResolveNavigationTarget(*service_, navigation_handle()->GetWebContents());
  if (target.headless_tab_id || target.tab_handle == tabs::TabHandle::Null()) {
    return PROCEED;
  }
  return service_->IsTabActuationPaused(target.tab_handle) ? CANCEL_AND_IGNORE
                                                           : PROCEED;
}

const char* AgentNavigationThrottle::GetNameForLogging() {
  return "AgentNavigationThrottle";
}

content::NavigationThrottle::ThrottleCheckResult
AgentNavigationThrottle::WillStartOrRedirectRequest(bool is_redirect) {
  // `AgentHeadlessTabManager` owns each headless `WebContents` and destroys it
  // synchronously on close, `OnProfileWillBeDestroyed()`, and
  // `AgentService::Shutdown()`, so `!service_` cannot run for a headless tab.
  if (!service_) {
    return PROCEED;
  }
  content::WebContents* web_contents = navigation_handle()->GetWebContents();
  const NavigationTarget target =
      ResolveNavigationTarget(*service_, web_contents);
  if (target.headless_tab_id) {
    if (!base::FeatureList::IsEnabled(features::kAgentsOriginGating)) {
      return PROCEED;
    }
#if !BUILDFLAG(IS_ANDROID)
    const GURL source =
        web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin().opaque()
            ? GURL()
            : web_contents->GetLastCommittedURL();
    pending_review_id_ = service_->ReviewHeadlessTabNavigation(
        *target.headless_tab_id, source, navigation_handle()->GetURL(),
        is_redirect, is_api_initiated_,
        base::BindOnce(&AgentNavigationThrottle::OnReviewDecision,
                       weak_ptr_factory_.GetWeakPtr()));
    return DEFER;
#else
    return PROCEED;
#endif  // !BUILDFLAG(IS_ANDROID)
  }

  // TODO(crbug.com/593046030): Because this throttle only reviews navigations
  // while the tab is in an active task's write set, an agent could remove a
  // tab via `setTaskPermissions()`/`stopTask()`, navigate it with
  // `chrome.tabs.update()`, and re-add it (for example via
  // `IsTabImplicitlyAuthorized()` for an agent-created tab) to reach an
  // unreviewed or always-disallowed origin. Validate the tab's committed
  // origin when it enters or re-enters a write set.
  if (target.tab_handle == tabs::TabHandle::Null() ||
      !service_->IsTabInAnyActiveTaskWriteSet(target.tab_handle)) {
    return PROCEED;
  }

  if (service_->IsTabActuationPaused(target.tab_handle)) {
    return is_api_initiated_ ? CANCEL_AND_IGNORE : PROCEED;
  }
  if (!base::FeatureList::IsEnabled(features::kAgentsOriginGating)) {
    return PROCEED;
  }

  // Avoid treating an error page or sandboxed document's URL as a committed
  // origin for same-origin checks.
  const GURL source =
      web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin().opaque()
          ? GURL()
          : web_contents->GetLastCommittedURL();

  pending_review_id_ = service_->ReviewWriteableTabNavigation(
      target.tab_handle, source, navigation_handle()->GetURL(), is_redirect,
      is_api_initiated_,
      base::BindOnce(&AgentNavigationThrottle::OnReviewDecision,
                     weak_ptr_factory_.GetWeakPtr()));
  return DEFER;
}

void AgentNavigationThrottle::OnReviewDecision(bool is_allowed) {
  pending_review_id_.clear();
  if (is_allowed) {
    Resume();
    return;
  }
  CancelDeferredNavigation(CANCEL_AND_IGNORE);
}

}  // namespace agents
