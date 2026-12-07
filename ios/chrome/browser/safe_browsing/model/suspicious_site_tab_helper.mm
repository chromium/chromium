// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/safe_browsing/model/suspicious_site_tab_helper.h"

#import <algorithm>
#import <string>
#import <string_view>
#import <utility>
#import <vector>

#import "base/check.h"
#import "base/metrics/histogram_functions.h"
#import "components/content_settings/core/browser/host_content_settings_map.h"
#import "components/security_interstitials/core/unsafe_resource.h"
#import "ios/chrome/browser/safe_browsing/model/suspicious_site_tab_helper_delegate.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_tab_helper.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/web_state.h"

namespace {

constexpr std::string_view kWarningOutcomeHistogram =
    "SafeBrowsing.SuspiciousSiteWarning.WarningOutcome";
constexpr std::string_view kUserInteractionHistogram =
    "SafeBrowsing.SuspiciousSiteWarning.UserInteraction";

// Records `interaction` to
// `SafeBrowsing.SuspiciousSiteWarning.UserInteraction`.
void RecordUserInteraction(
    safe_browsing::SuspiciousSiteWarningUserInteraction interaction) {
  base::UmaHistogramEnumeration(kUserInteractionHistogram, interaction);
}

// Records `outcome` to `SafeBrowsing.SuspiciousSiteWarning.WarningOutcome`.
void RecordWarningOutcome(safe_browsing::SuspiciousSiteWarningOutcome outcome) {
  base::UmaHistogramEnumeration(kWarningOutcomeHistogram, outcome);
}

}  // namespace

SuspiciousSiteTabHelper::SuspiciousSiteTabHelper(
    web::WebState* web_state,
    scoped_refptr<HostContentSettingsMap> host_content_settings_map)
    : web_state_(web_state), allowlist_(std::move(host_content_settings_map)) {
  CHECK(web_state_);
  web_state_observation_.Observe(web_state_);
  if (SafeBrowsingQueryManager* query_manager =
          SafeBrowsingQueryManager::FromWebState(web_state_)) {
    query_manager_observation_.Observe(query_manager);
  }
}

SuspiciousSiteTabHelper::~SuspiciousSiteTabHelper() = default;

#pragma mark - Public

void SuspiciousSiteTabHelper::SetDelegate(
    id<SuspiciousSiteTabHelperDelegate> delegate) {
  if (!delegate && is_warning_visible_) {
    is_warning_visible_ = false;
    [delegate_ dismissSuspiciousSiteWarning];
  }
  delegate_ = delegate;
  if (delegate_) {
    MaybeShowWarning();
  }
}

void SuspiciousSiteTabHelper::OnSuspiciousSiteWarningTriggered(
    const security_interstitials::UnsafeResource& resource) {
  if (!resource.url.is_valid() || !resource.url.has_host()) {
    // Ignore malformed resources with an invalid or hostless URL.
    return;
  }

  SafeBrowsingTabHelper* sb_tab_helper =
      SafeBrowsingTabHelper::FromWebState(web_state_);
  if (sb_tab_helper &&
      !sb_tab_helper->IsUrlInCurrentOrPendingNavigation(resource.url)) {
    // Ignore stale triggers from cancelled or superseded navigations without
    // disrupting any currently active warning.
    return;
  }

  if (has_shown_warning_) {
    // Ignore duplicate/late triggers while a warning is already active for the
    // committed navigation. If a new navigation is already in flight, queue the
    // URL without tearing down the active warning yet; `DidFinishNavigation`
    // will dismiss the active warning and evaluate `pending_suspicious_urls_`
    // when the new navigation commits.
    if (!sb_tab_helper ||
        (has_committed_navigation_ &&
         !sb_tab_helper->HasPendingMainFrameChecks() &&
         std::ranges::contains(sb_tab_helper->GetRedirectChain(),
                               resource.url.GetWithoutRef()))) {
      return;
    }
  }

  if (!std::ranges::contains(pending_suspicious_urls_, resource.url)) {
    pending_suspicious_urls_.push_back(resource.url);
  }
  MaybeShowWarning();
}

void SuspiciousSiteTabHelper::OnBackToSafetyClicked() {
  if (!has_shown_warning_) {
    // Ignore duplicate or late callbacks after the warning has already been
    // resolved.
    return;
  }

  RecordUserInteraction(
      safe_browsing::SuspiciousSiteWarningUserInteraction::kBackToSafetyButton);
  RecordWarningOutcome(safe_browsing::SuspiciousSiteWarningOutcome::kAdhered);
  ResetWarningState();

  web::NavigationManager* navigation_manager =
      web_state_->GetNavigationManager();
  if (!navigation_manager) {
    // `WebState` may not have a `NavigationManager` in minimal test setups.
    return;
  }

  const std::string suspicious_host(web_state_->GetLastCommittedURL().host());
  const int last_committed_index =
      navigation_manager->GetLastCommittedItemIndex();
  for (int i = last_committed_index - 1; i >= 0; --i) {
    web::NavigationItem* item = navigation_manager->GetItemAtIndex(i);
    if (item && item->GetURL().host() != suspicious_host) {
      navigation_manager->GoToIndex(i);
      return;
    }
  }

  navigation_manager->LoadURLWithParams(
      web::NavigationManager::WebLoadParams(GURL(kChromeUINewTabURL)));
}

void SuspiciousSiteTabHelper::OnMarkAsSafeClicked() {
  if (!has_shown_warning_) {
    // Ignore duplicate or late callbacks after the warning has already been
    // resolved.
    return;
  }

  if (active_suspicious_url_.is_valid() && active_suspicious_url_.has_host()) {
    allowlist_.AllowSiteForHost(std::string(active_suspicious_url_.host()));
  }

  RecordUserInteraction(
      safe_browsing::SuspiciousSiteWarningUserInteraction::kMarkAsSafe);
  RecordWarningOutcome(safe_browsing::SuspiciousSiteWarningOutcome::kBypassed);
  ResetWarningState();
}

void SuspiciousSiteTabHelper::OnWarningDismissedBySystem() {
  if (!has_shown_warning_ || !is_warning_visible_) {
    // Ignore dismissal callbacks triggered by programmatic suspension (e.g.
    // tab switch in `WasHidden`) or after the warning was already resolved.
    return;
  }

  RecordWarningOutcome(
      safe_browsing::SuspiciousSiteWarningOutcome::kDismissedBySystem);
  ResetWarningState();
}

#pragma mark - web::WebStateObserver

void SuspiciousSiteTabHelper::WasShown(web::WebState* web_state) {
  MaybeShowWarning();
}

void SuspiciousSiteTabHelper::WasHidden(web::WebState* web_state) {
  if (is_warning_visible_) {
    is_warning_visible_ = false;
    [delegate_ dismissSuspiciousSiteWarning];
  }
}

void SuspiciousSiteTabHelper::DidStartNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  if (!navigation_context->IsSameDocument()) {
    has_committed_navigation_ = false;
  }
}

void SuspiciousSiteTabHelper::DidFinishNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  if (navigation_context->IsSameDocument()) {
    return;
  }

  if (!navigation_context->HasCommitted()) {
    if (has_shown_warning_) {
      // Restore `has_committed_navigation_` so that an aborted navigation (such
      // as a download or external scheme launch) does not prevent re-presenting
      // the active warning for the committed page when `WasShown` is called.
      has_committed_navigation_ = true;
    }
    MaybeShowWarning();
    return;
  }

  if (has_shown_warning_) {
    RecordUserInteraction(
        safe_browsing::SuspiciousSiteWarningUserInteraction::kManualNavigation);
    RecordWarningOutcome(safe_browsing::SuspiciousSiteWarningOutcome::kAdhered);
    if (is_warning_visible_) {
      [delegate_ dismissSuspiciousSiteWarning];
    }
    active_suspicious_url_ = GURL();
    has_shown_warning_ = false;
    is_warning_visible_ = false;
  }

  if (navigation_context->GetError() != nil) {
    has_committed_navigation_ = false;
    ResetWarningState();
    return;
  }

  has_committed_navigation_ = true;
  MaybeShowWarning();
}

void SuspiciousSiteTabHelper::WebStateDestroyed(web::WebState* web_state) {
  if (has_shown_warning_) {
    RecordUserInteraction(
        safe_browsing::SuspiciousSiteWarningUserInteraction::kCloseTab);
    RecordWarningOutcome(safe_browsing::SuspiciousSiteWarningOutcome::kAdhered);
    if (is_warning_visible_) {
      [delegate_ dismissSuspiciousSiteWarning];
    }
    ResetWarningState();
  }
  web_state_observation_.Reset();
  query_manager_observation_.Reset();
  web_state_ = nullptr;
}

#pragma mark - SafeBrowsingQueryManager::Observer

void SuspiciousSiteTabHelper::SafeBrowsingSyncQueryFinished(
    const SafeBrowsingQueryManager::QueryData& query_data) {
  // `SafeBrowsingQueryManager` only runs main-frame queries on iOS. In
  // `WKWebView`, `ShouldAllowRequest` runs before `DidStartNavigation`. Since
  // `ShouldAllowResponse` waits for sync checks before allowing a navigation to
  // commit, a proceeding navigation for a completed sync check has not
  // committed yet. Resetting `has_committed_navigation_` here prevents a reload
  // of an already-committed suspicious URL from mistaking the previous commit
  // for the new navigation's commit before `DidStartNavigation` arrives.
  if (query_data.result->proceed) {
    has_committed_navigation_ = false;
  }
  MaybeShowWarning();
}

void SuspiciousSiteTabHelper::SafeBrowsingAsyncQueryFinished(
    const SafeBrowsingQueryManager::QueryData& query_data) {
  MaybeShowWarning();
}

void SuspiciousSiteTabHelper::SafeBrowsingQueryManagerDestroyed(
    SafeBrowsingQueryManager* manager) {
  query_manager_observation_.Reset();
}

#pragma mark - Private

void SuspiciousSiteTabHelper::MaybeShowWarning() {
  if (is_warning_visible_) {
    return;
  }

  if (has_shown_warning_) {
    if (!active_suspicious_url_.is_valid() || !has_committed_navigation_ ||
        !web_state_->IsVisible() || !delegate_) {
      return;
    }
    if (![delegate_ showSuspiciousSiteWarning]) {
      return;
    }
    is_warning_visible_ = true;
    return;
  }

  if (pending_suspicious_urls_.empty()) {
    return;
  }

  SafeBrowsingTabHelper* sb_tab_helper =
      SafeBrowsingTabHelper::FromWebState(web_state_);
  if (sb_tab_helper) {
    std::erase_if(pending_suspicious_urls_, [sb_tab_helper](const GURL& url) {
      return !sb_tab_helper->IsUrlInCurrentOrPendingNavigation(url);
    });
    if (pending_suspicious_urls_.empty()) {
      return;
    }
    if (sb_tab_helper->HasPendingMainFrameChecks()) {
      // Wait until all sync and async checks in the redirect chain complete so
      // that blocking interstitials take precedence over suspicious site
      // warnings.
      return;
    }
  }

  if (!has_committed_navigation_) {
    return;
  }

  const GURL& committed_url = web_state_->GetLastCommittedURL();
  if (!committed_url.is_valid() || !committed_url.has_host()) {
    return;
  }

  GURL matched_url;
  if (sb_tab_helper) {
    const std::vector<GURL> redirect_chain = sb_tab_helper->GetRedirectChain();
    bool any_in_committed_chain = false;
    for (const GURL& url : pending_suspicious_urls_) {
      if (std::ranges::contains(redirect_chain, url.GetWithoutRef())) {
        any_in_committed_chain = true;
        if (url.has_host() && url.host() == committed_url.host()) {
          matched_url = url;
          break;
        }
      }
    }
    if (!any_in_committed_chain) {
      // None of the pending flagged URLs belong to the committed redirect chain
      // yet.
      return;
    }
  } else {
    for (const GURL& url : pending_suspicious_urls_) {
      if (url.has_host() && url.host() == committed_url.host()) {
        matched_url = url;
        break;
      }
    }
  }

  if (!matched_url.is_valid()) {
    // Suppress and clear the warning if the navigation redirected across hosts
    // from flagged hop(s) to a different destination host.
    ResetWarningState();
    return;
  }

  if (allowlist_.IsSiteAllowedForHost(std::string(matched_url.host()))) {
    ResetWarningState();
    return;
  }

  if (!web_state_->IsVisible() || !delegate_) {
    return;
  }

  if (![delegate_ showSuspiciousSiteWarning]) {
    return;
  }

  active_suspicious_url_ = matched_url;
  pending_suspicious_urls_.clear();
  is_warning_visible_ = true;
  has_shown_warning_ = true;
  RecordUserInteraction(
      safe_browsing::SuspiciousSiteWarningUserInteraction::kShown);
}

void SuspiciousSiteTabHelper::ResetWarningState() {
  pending_suspicious_urls_.clear();
  active_suspicious_url_ = GURL();
  has_shown_warning_ = false;
  is_warning_visible_ = false;
}
