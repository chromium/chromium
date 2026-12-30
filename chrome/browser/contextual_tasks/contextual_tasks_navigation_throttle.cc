// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_navigation_throttle.h"

#include <cstddef>
#include <optional>
#include <tuple>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/types/optional_util.h"
#include "base/uuid.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/contextual_search/contextual_search_web_contents_helper.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_eligibility_manager.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/contextual_tasks/guest_opener_user_data.h"
#include "chrome/browser/profiles/profile.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "components/contextual_tasks/public/features.h"
#include "components/lens/lens_features.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "net/base/url_util.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

using ThrottleCheckResult = content::NavigationThrottle::ThrottleCheckResult;

namespace contextual_tasks {

namespace {

std::optional<content::GlobalRenderFrameHostToken> ExtractInitiatorFrameToken(
    content::NavigationHandle& handle) {
  if (!handle.GetInitiatorFrameToken().has_value()) {
    return std::nullopt;
  }
  return content::GlobalRenderFrameHostToken(
      handle.GetInitiatorProcessId(), handle.GetInitiatorFrameToken().value());
}

bool ShouldCancelGuestOpenerNavigation(content::NavigationHandle& handle) {
  return handle.IsRendererInitiated() || !handle.GetURL().IsAboutBlank();
}

bool IsEmbeddedContextualTasksGuest(content::NavigationHandle& handle) {
  content::WebContents* const web_contents = handle.GetWebContents();
  content::WebContents* const responsible_web_contents =
      web_contents->GetResponsibleWebContents();
  const bool is_from_embedded_page =
      web_contents != responsible_web_contents || handle.IsGuestViewMainFrame();
  return is_from_embedded_page && responsible_web_contents &&
         ContextualTasksUiService::IsContextualTasksUrl(
             responsible_web_contents->GetLastCommittedURL());
}

bool ShouldCancelEmbeddedGuestRedirect(content::NavigationHandle& handle) {
  return handle.WasServerRedirect() && IsEmbeddedContextualTasksGuest(handle) &&
         !handle.GetURL().SchemeIsHTTPOrHTTPS();
}

bool IsCrossOriginEmbeddedGuestRedirect(content::NavigationHandle& handle) {
  if (!handle.WasServerRedirect() || !IsEmbeddedContextualTasksGuest(handle)) {
    return false;
  }
  const std::vector<GURL>& redirect_chain = handle.GetRedirectChain();
  for (size_t i = 0; i + 1 < redirect_chain.size(); ++i) {
    if (!url::IsSameOriginWith(redirect_chain[i], handle.GetURL())) {
      return true;
    }
  }
  return false;
}

}  // namespace

ContextualTasksNavigationThrottle::ContextualTasksNavigationThrottle(
    content::NavigationThrottleRegistry& registry)
    : content::NavigationThrottle(registry) {}

ContextualTasksNavigationThrottle::~ContextualTasksNavigationThrottle() =
    default;

const char* ContextualTasksNavigationThrottle::GetNameForLogging() {
  return "ContextualTasksNavigationThrottle";
}

ThrottleCheckResult ContextualTasksNavigationThrottle::WillStartRequest() {
  return ProcessNavigation();
}

ThrottleCheckResult ContextualTasksNavigationThrottle::WillRedirectRequest() {
  return ProcessNavigation();
}

ThrottleCheckResult
ContextualTasksNavigationThrottle::WillCommitWithoutUrlLoader() {
  content::WebContents* web_contents = navigation_handle()->GetWebContents();

  // Restrict guest openers to browser-initiated about:blank navigations.
  if (GuestOpenerUserData::IsGuestOpener(web_contents)) {
    return ShouldCancelGuestOpenerNavigation(*navigation_handle())
               ? CANCEL_AND_IGNORE
               : PROCEED;
  }

  // Enforce side-panel isolation for commits without a URL loader (such as
  // about:blank or about:srcdoc), bypassing URL-loader routing and redirects.
  if (ShouldCancelSidePanelNavigation(/*is_commit_without_url_loader=*/true)) {
    return CANCEL_AND_IGNORE;
  }

  return PROCEED;
}

ThrottleCheckResult ContextualTasksNavigationThrottle::ProcessNavigation() {
  content::WebContents* web_contents = navigation_handle()->GetWebContents();

  // Restrict guest openers to browser-initiated about:blank navigations.
  if (GuestOpenerUserData::IsGuestOpener(web_contents)) {
    return ShouldCancelGuestOpenerNavigation(*navigation_handle())
               ? CANCEL_AND_IGNORE
               : PROCEED;
  }

  // Block disallowed renderer-initiated side-panel navigations before skipping
  // subframes or about:blank and data: URLs below.
  if (ShouldCancelSidePanelNavigation(/*is_commit_without_url_loader=*/false)) {
    return CANCEL_AND_IGNORE;
  }

  // Subframes only undergo the side-panel guard above; skip routing and
  // redirect handling.
  if (!navigation_handle()->IsInOutermostMainFrame()) {
    return PROCEED;
  }

  // Block non-HTTP(S) server redirects inside embedded Contextual Tasks guests
  // before skipping about:blank and data: URLs below.
  if (ShouldCancelEmbeddedGuestRedirect(*navigation_handle())) {
    return CANCEL_AND_IGNORE;
  }

  // Do not intercept about:blank or data: URLs.
  if (navigation_handle()->GetURL().IsAboutBlank() ||
      navigation_handle()->GetURL().SchemeIs(url::kDataScheme)) {
    return PROCEED;
  }

  content::OpenURLParams url_params =
      content::OpenURLParams::FromNavigationHandle(navigation_handle());
  // Treat cross-origin server redirects inside embedded Contextual Tasks guests
  // as renderer-initiated so browser-reissued loads are re-validated by
  // `HandleNavigation`. Same-origin hops keep their original initiator flag.
  if (IsCrossOriginEmbeddedGuestRedirect(*navigation_handle())) {
    url_params.is_renderer_initiated = true;
  }
  content::RenderFrameHost* verified_initiator_rfh = nullptr;
  if (url_params.is_renderer_initiated && url_params.user_gesture) {
    if (navigation_handle()->GetInitiatorFrameToken().has_value()) {
      content::RenderFrameHost* initiator_rfh =
          content::RenderFrameHost::FromFrameToken(
              content::GlobalRenderFrameHostToken(
                  navigation_handle()->GetInitiatorProcessId(),
                  navigation_handle()->GetInitiatorFrameToken().value()));
      if (initiator_rfh &&
          content::WebContents::FromRenderFrameHost(initiator_rfh)
                  ->GetOutermostWebContents() ==
              web_contents->GetOutermostWebContents() &&
          HasUnconsumedUserActivation(initiator_rfh)) {
        verified_initiator_rfh = initiator_rfh;
      }
    }
    if (!verified_initiator_rfh) {
      url_params.user_gesture = false;
    }
  }

  ContextualTasksUiService* const ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(
          web_contents->GetBrowserContext());

  // TODO(b/485973605): Find a way to consolidate this logic into
  // ContextualTasksUiService if it gets more complicated or needs to handle in
  // other places.
  if (base::FeatureList::IsEnabled(
          contextual_tasks::kContextualTasksUrlRedirectToAimUrl)) {
    bool is_cobrowse_eligible =
        ui_service && ui_service->GetEligibilityManager() &&
        ui_service->GetEligibilityManager()->IsEligibleWithoutIdentity();
    base::Uuid task_id;
    std::string task_id_str;
    if (net::GetValueForKeyInQuery(url_params.url, kTaskQueryParam,
                                   &task_id_str)) {
      task_id = base::Uuid::ParseLowercase(task_id_str);
    }
    bool has_lens_override =
        ui_service &&
        ui_service->IsSessionAllowedWhileIneligible(web_contents, task_id);
    bool should_redirect = !contextual_tasks::IsContextualTasksUIEnabled() ||
                           (!is_cobrowse_eligible && !has_lens_override);

    if (should_redirect &&
        ContextualTasksUiService::IsContextualTasksUrl(url_params.url)) {
      // Redirect contextual tasks URL to aim page URL.
      const GURL ai_page_url = ContextualTasksUiService::GetAiPageUrl(
          *Profile::FromBrowserContext(web_contents->GetBrowserContext()));
      GURL url = ContextualTasksUiService::CopyParamsFromWebUIUrl(
          ai_page_url, url_params.url);
      if (url.is_empty()) {
        url = ai_page_url;
      }
      // Post a task to open the URL.
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(
              [](base::WeakPtr<content::WebContents> web_contents,
                 const GURL& url) {
                if (web_contents) {
                  web_contents->GetController().LoadURLWithParams(
                      content::NavigationController::LoadURLParams(url));
                }
              },
              web_contents->GetWeakPtr(), url));
      return CANCEL;
    }
  }

  if (!contextual_tasks::IsContextualTasksUIEnabled()) {
    return PROCEED;
  }

  content::SiteInstance* site = navigation_handle()->GetSourceSiteInstance();
  bool is_same_site_or_from_ui =
      !url_params.is_renderer_initiated ||
      (site && site->IsSameSiteWithURL(navigation_handle()->GetURL()));

  std::optional<url::Origin> initiator_origin =
      navigation_handle()->GetInitiatorOrigin();
  std::optional<content::GlobalRenderFrameHostToken> initiator_frame_token =
      ExtractInitiatorFrameToken(*navigation_handle());
  if (ui_service &&
      ui_service->HandleNavigation(
          std::move(url_params), web_contents->GetResponsibleWebContents(),
          /*is_from_embedded_page=*/web_contents !=
                  web_contents->GetResponsibleWebContents() ||
              navigation_handle()->IsGuestViewMainFrame(),
          /*from_can_create_window=*/false, is_same_site_or_from_ui,
          initiator_origin, initiator_frame_token,
          blink::mojom::WindowFeatures())) {
    if (verified_initiator_rfh) {
      std::ignore = ConsumeUserActivation(verified_initiator_rfh);
    }
    return CANCEL;
  }
  return PROCEED;
}

bool ContextualTasksNavigationThrottle::ShouldCancelSidePanelNavigation(
    bool is_commit_without_url_loader) const {
  content::NavigationHandle& handle = *navigation_handle();

  // Only renderer-initiated navigations are subject to side-panel blocking.
  if (!handle.IsRendererInitiated()) {
    return false;
  }

  content::WebContents* const web_contents = handle.GetWebContents();
  ContextualTasksUiService* const ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(
          web_contents->GetBrowserContext());
  if (!ui_service) {
    return false;
  }

  // Reject cross-WebContents navigations targeting either the side panel's
  // main frame or an embedded subframe.
  content::WebContents* const responsible_contents =
      web_contents->GetResponsibleWebContents();
  const std::optional<url::Origin> initiator_origin =
      handle.GetInitiatorOrigin();
  const std::optional<content::GlobalRenderFrameHostToken>
      initiator_frame_token = ExtractInitiatorFrameToken(handle);
  if (ui_service->ShouldBlockCrossWebContentsSidePanelNavigation(
          responsible_contents, base::OptionalToPtr(initiator_origin),
          base::OptionalToPtr(initiator_frame_token))) {
    return true;
  }

  // Scheme and allowlist restrictions below apply only to the outermost main
  // frame of a rearchitected side panel.
  if (!handle.IsInOutermostMainFrame() ||
      !IsContextualTasksSidePanelRearchitectureEnabled() ||
      !ui_service->IsWebContentsInSidePanel(responsible_contents)) {
    return false;
  }

  // For commits without a URL loader, permit only same-document navigations
  // and explicitly allowed side-panel URLs.
  if (is_commit_without_url_loader) {
    return !handle.IsSameDocument() &&
           !ui_service->IsAllowedSidePanelUrl(handle.GetURL());
  }

  // Allow user-activated mailto: and tel: navigations to reach external
  // protocol handlers while restricting other URL-loader navigations in the
  // outermost main frame to HTTP(S).
  const GURL& url = handle.GetURL();
  if ((url.SchemeIs(url::kMailToScheme) || url.SchemeIs(url::kTelScheme)) &&
      handle.HasUserGesture()) {
    return false;
  }
  return !url.SchemeIsHTTPOrHTTPS();
}

// static
void ContextualTasksNavigationThrottle::MaybeCreateAndAdd(
    content::NavigationThrottleRegistry& registry) {
  content::NavigationHandle& nav_handle = registry.GetNavigationHandle();
  if (GuestOpenerUserData::IsGuestOpener(nav_handle.GetWebContents())) {
    registry.AddThrottle(
        std::make_unique<ContextualTasksNavigationThrottle>(registry));
    return;
  }

  // Ignore prerendered main frame navigations.
  if (nav_handle.IsInPrerenderedMainFrame()) {
    return;
  }

  // For subframes, only attach the throttle to renderer-initiated navigations
  // inside a rearchitected side panel so cross-WebContents child tabs cannot
  // hijack a side-panel subframe proxy.
  if (!nav_handle.IsInOutermostMainFrame()) {
    if (!IsContextualTasksSidePanelRearchitectureEnabled() ||
        !nav_handle.IsRendererInitiated()) {
      return;
    }
    content::WebContents* const web_contents = nav_handle.GetWebContents();
    ContextualTasksUiService* const ui_service =
        ContextualTasksUiServiceFactory::GetForBrowserContextIfExists(
            web_contents->GetBrowserContext());
    if (!ui_service || !ui_service->IsWebContentsInSidePanel(
                           web_contents->GetResponsibleWebContents())) {
      return;
    }
  }

  registry.AddThrottle(
      std::make_unique<ContextualTasksNavigationThrottle>(registry));
}

// static
void ContextualTasksNavigationThrottle::
    MaybeCreateAndAddForCommitWithoutUrlLoader(
        content::NavigationThrottleRegistry& registry) {
  content::NavigationHandle& nav_handle = registry.GetNavigationHandle();
  if (GuestOpenerUserData::IsGuestOpener(nav_handle.GetWebContents())) {
    registry.AddThrottle(
        std::make_unique<ContextualTasksNavigationThrottle>(registry));
    return;
  }

  // Commits without a URL loader bypass WillStartRequest(). Attach only for
  // renderer-initiated non-prerender navigations inside a rearchitected side
  // panel so regular tabs avoid unnecessary throttle creation.
  if (nav_handle.IsInPrerenderedMainFrame() ||
      !IsContextualTasksSidePanelRearchitectureEnabled() ||
      !nav_handle.IsRendererInitiated()) {
    return;
  }
  content::WebContents* const web_contents = nav_handle.GetWebContents();
  ContextualTasksUiService* const ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContextIfExists(
          web_contents->GetBrowserContext());
  if (!ui_service || !ui_service->IsWebContentsInSidePanel(
                         web_contents->GetResponsibleWebContents())) {
    return;
  }

  registry.AddThrottle(
      std::make_unique<ContextualTasksNavigationThrottle>(registry));
}

}  // namespace contextual_tasks
