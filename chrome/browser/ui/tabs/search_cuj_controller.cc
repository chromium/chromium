// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/search_cuj_controller.h"

#include <algorithm>
#include <cstdint>
#include <string>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey_browser_utils.h"
#include "chrome/browser/metrics/critical_user_journeys/features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "components/search_engines/template_url_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "net/base/url_util.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "url/gurl.h"

namespace {

ui::CustomElementEventType GetEntryEvent(
    SearchCujController::EntryPoint entry_point) {
  switch (entry_point) {
    case SearchCujController::EntryPoint::kOmnibox:
      return kSearchInitiatedFromOmniboxEventId;
    case SearchCujController::EntryPoint::kNtpSearchbox:
      return kSearchInitiatedFromNtpSearchboxEventId;
  }
}

BrowserWindowInterface* GetBrowserWindowForWebContents(
    content::WebContents* web_contents) {
  tabs::TabInterface* const tab =
      web_contents ? tabs::TabInterface::MaybeGetFromContents(web_contents)
                   : nullptr;
  return tab ? tab->GetBrowserWindowInterface() : nullptr;
}

// Returns whether `url` targets AI Mode (`udm=50` or any `nem` parameter,
// matching `contextual_search::UrlRoutesToAim()`). AI Mode has its own
// experience and is excluded from the classic Search journey.
bool IsAiModeUrl(const GURL& url) {
  std::string value;
  if (net::GetValueForKeyInQuery(url, "nem", &value)) {
    return true;
  }
  return net::GetValueForKeyInQuery(url, "udm", &value) && value == "50";
}

// Returns whether `url` is a classic search results page for `web_contents`'s
// default search provider, excluding AI Mode URLs.
bool IsClassicDefaultSearchResultsPage(content::WebContents* web_contents,
                                       const GURL& url) {
  if (!web_contents || !url.is_valid() || IsAiModeUrl(url)) {
    return false;
  }
  Profile* const profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  TemplateURLService* const template_url_service =
      profile ? TemplateURLServiceFactory::GetForProfile(profile) : nullptr;
  return template_url_service &&
         template_url_service->IsSearchResultsPageFromDefaultSearchProvider(
             url);
}

}  // namespace

SearchCujController::~SearchCujController() = default;

// static
bool SearchCujController::IsForegroundDisposition(
    ui::mojom::WindowOpenDisposition disposition) {
  switch (disposition) {
    case ui::mojom::WindowOpenDisposition::kCurrentTab:
    case ui::mojom::WindowOpenDisposition::kNewForegroundTab:
    case ui::mojom::WindowOpenDisposition::kNewWindow:
    case ui::mojom::WindowOpenDisposition::kNewSplitView:
      return true;
    default:
      return false;
  }
}

// static
void SearchCujController::MaybeStartSearch(
    EntryPoint entry_point,
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle || !navigation_handle->IsInPrimaryMainFrame() ||
      navigation_handle->IsSameDocument() ||
      !base::FeatureList::IsEnabled(metrics::kCriticalUserJourneyService) ||
      !base::FeatureList::IsEnabled(metrics::kSearchJourney)) {
    return;
  }

  content::WebContents* const web_contents =
      navigation_handle->GetWebContents();
  if (!web_contents || !IsClassicDefaultSearchResultsPage(
                           web_contents, navigation_handle->GetURL())) {
    return;
  }

  BrowserWindowInterface* const browser_window =
      GetBrowserWindowForWebContents(web_contents);
  if (!metrics::IsEligibleBrowserForCuj(browser_window)) {
    return;
  }

  // Replace any prior in-flight controller cleanly before starting a new one.
  web_contents->RemoveUserData(UserDataKey());
  CreateForWebContents(web_contents, navigation_handle->GetNavigationId());
  metrics::EmitBrowserCujEvent(browser_window, GetEntryEvent(entry_point));
}

SearchCujController::SearchCujController(content::WebContents* web_contents,
                                         int64_t tracked_navigation_id)
    : content::WebContentsUserData<SearchCujController>(*web_contents),
      content::WebContentsObserver(web_contents),
      tracked_navigation_id_(tracked_navigation_id) {}

void SearchCujController::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsInPrimaryMainFrame() ||
      navigation_handle->IsSameDocument()) {
    return;
  }

  if (navigation_handle->GetNavigationId() == tracked_navigation_id_) {
    if (!navigation_handle->HasCommitted() ||
        navigation_handle->IsErrorPage() ||
        !IsClassicDefaultSearchResultsPage(web_contents(),
                                           navigation_handle->GetURL())) {
      web_contents()->RemoveUserData(UserDataKey());
      return;
    }
    committed_ = true;
    if (web_contents()->IsDocumentOnLoadCompletedInPrimaryMainFrame()) {
      OnSearchResultsLoaded();
    }
    return;
  }

  // A different cross-document primary-main-frame navigation committed after
  // the tracked search committed (user navigated away before load or during
  // post-load delay). Gate on `committed_` so an earlier `READY_TO_COMMIT`
  // navigation finishing before the incoming search commits cannot cancel
  // tracking prematurely.
  if (committed_ && navigation_handle->HasCommitted()) {
    web_contents()->RemoveUserData(UserDataKey());
  }
}

void SearchCujController::DocumentOnLoadCompletedInPrimaryMainFrame() {
  if (committed_ && !post_load_timer_.IsRunning()) {
    OnSearchResultsLoaded();
  }
}

void SearchCujController::DidFailLoad(
    content::RenderFrameHost* render_frame_host,
    const GURL& /*validated_url*/,
    int /*error_code*/) {
  // Only cancel after the tracked search navigation has committed so aborting
  // the previous document's loader on a same-site re-search cannot cancel the
  // incoming search before it commits.
  if (committed_ && render_frame_host &&
      render_frame_host->IsInPrimaryMainFrame()) {
    web_contents()->RemoveUserData(UserDataKey());
  }
}

void SearchCujController::OnSearchResultsLoaded() {
  // Always dispatch via the timer (even when the delay is 0) so completion
  // never emits synchronously inside a `WebContentsObserver` callback.
  const base::TimeDelta delay =
      std::max(base::TimeDelta(), metrics::kSearchJourneyPostLoadDelay.Get());
  post_load_timer_.Start(FROM_HERE, delay,
                         base::BindOnce(&SearchCujController::CompleteSearch,
                                        base::Unretained(this)));
}

void SearchCujController::CompleteSearch() {
  base::WeakPtr<SearchCujController> weak_self = weak_factory_.GetWeakPtr();
  BrowserWindowInterface* const browser_window =
      GetBrowserWindowForWebContents(web_contents());
  metrics::EmitBrowserCujEvent(browser_window, kSearchResultsLoadedEventId);
  if (weak_self) {
    web_contents()->RemoveUserData(UserDataKey());
  }
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(SearchCujController);
