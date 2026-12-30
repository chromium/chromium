// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/components/security_interstitials/safe_browsing/safe_browsing_tab_helper.h"

#import <Foundation/Foundation.h>

#import <algorithm>
#import <iterator>
#import <utility>
#import <vector>

#import "base/feature_list.h"
#import "base/functional/bind.h"
#import "base/functional/function_ref.h"
#import "base/ios/ns_error_util.h"
#import "base/memory/weak_ptr.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/histogram_macros.h"
#import "base/numerics/safe_conversions.h"
#import "base/strings/sys_string_conversions.h"
#import "components/prefs/pref_service.h"
#import "components/safe_browsing/core/browser/client_side_detection/client_side_detection_host_base.h"
#import "components/safe_browsing/core/browser/url_checker/safe_browsing_url_checker_impl.h"
#import "components/safe_browsing/core/common/features.h"
#import "components/safe_browsing/core/common/safe_browsing_prefs.h"
#import "components/safe_browsing/core/common/safebrowsing_constants.h"
#import "components/safe_browsing/ios/browser/safe_browsing_url_allow_list.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_client.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_error.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_service.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_tab_helper_delegate.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_unsafe_resource_container.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/thread/web_task_traits.h"
#import "ios/web/public/web_state.h"
#import "net/base/apple/url_conversions.h"
#import "url/origin.h"

using safe_browsing::SafeBrowsingUrlCheckerImpl;
using security_interstitials::UnsafeResource;

namespace {

// Returns whether `error` represents a Safe Browsing error page.
bool IsSafeBrowsingError(NSError* error) {
  if (!error) {
    return false;
  }
  NSError* final_error = base::ios::GetFinalUnderlyingErrorFromError(error);
  return [final_error.domain isEqualToString:kSafeBrowsingErrorDomain];
}

// Creates a PolicyDecision that cancels a navigation to show a safe browsing
// error for an unsafe `resource`.
web::WebStatePolicyDecider::PolicyDecision CreateSafeBrowsingErrorDecision(
    const UnsafeResource& resource) {
  SafeBrowsingErrorCode error_code;
  switch (resource.threat_type) {
    case safe_browsing::SBThreatType::SB_THREAT_TYPE_MANAGED_POLICY_BLOCK:
      error_code = SafeBrowsingErrorCode::kEnterpriseBlock;
      break;

    case safe_browsing::SBThreatType::SB_THREAT_TYPE_MANAGED_POLICY_WARN:
      error_code = SafeBrowsingErrorCode::kEnterpriseWarn;
      break;

    default:
      error_code = SafeBrowsingErrorCode::kUnsafeResource;
      break;
  }

  return web::WebStatePolicyDecider::PolicyDecision::CancelAndDisplayError(
      [NSError errorWithDomain:kSafeBrowsingErrorDomain
                          code:base::checked_cast<NSInteger>(error_code)
                      userInfo:nil]);
}

// Records a histogram tracking how often Safe Browsing delays navigations.
void RecordCheckCompletedOnResponseMetric(bool check_completed) {
  base::UmaHistogramBoolean(
      "SafeBrowsing.IOS.IsCheckCompletedOnShouldAllowResponse",
      check_completed);
}

// Records histograms tracking the amount of time that navigations are delayed
// by Safe Browsing, broken down by the type of Safe Browsing check that was
// performed. Unlike `RecordTotalDelayMetricForDelayedAllowedNavigation`, this
// should be called for all completed checks, even those that don't cause any
// delay and those that are blocked by Safe Browsing.
void RecordTotalDelay2MetricForNavigation(
    base::TimeDelta delay,
    SafeBrowsingUrlCheckerImpl::PerformedCheck performed_check) {
  std::string performed_check_str;
  switch (performed_check) {
    case SafeBrowsingUrlCheckerImpl::PerformedCheck::kUrlRealTimeCheck:
      performed_check_str = ".FullUrlLookup";
      break;
    case SafeBrowsingUrlCheckerImpl::PerformedCheck::kHashDatabaseCheck:
      performed_check_str = ".HashPrefixDatabaseCheck";
      break;
    case SafeBrowsingUrlCheckerImpl::PerformedCheck::kCheckSkipped:
      performed_check_str = ".SkippedCheck";
      break;
    case SafeBrowsingUrlCheckerImpl::PerformedCheck::kHashRealTimeCheck:
      performed_check_str = ".HashPrefixRealTimeCheck";
      break;
    case SafeBrowsingUrlCheckerImpl::PerformedCheck::kUnknown:
      NOTREACHED();
  }

  base::UmaHistogramTimes("SafeBrowsing.IOS.TotalDelay2" + performed_check_str,
                          delay);
}

// Records a histogram tracking the amount of time that navigations are delayed
// by Safe Browsing but ultimately allowed to proceed.
void RecordTotalDelayMetricForDelayedAllowedNavigation(
    base::TimeTicks delay_start_time,
    SafeBrowsingUrlCheckerImpl::PerformedCheck performed_check) {
  base::TimeDelta delay = base::TimeTicks::Now() - delay_start_time;
  base::UmaHistogramTimes("SafeBrowsing.IOS.TotalDelay", delay);
  RecordTotalDelay2MetricForNavigation(delay, performed_check);
}
}  // namespace

#pragma mark - SafeBrowsingTabHelper

SafeBrowsingTabHelper::SafeBrowsingTabHelper(web::WebState* web_state,
                                             SafeBrowsingClient* client)
    : web_state_(web_state),
      client_(client),
      policy_decider_(web_state, client),
      query_observer_(web_state, &policy_decider_),
      navigation_observer_(web_state, &policy_decider_) {
  if (client_ && client_->GetPrefs()) {
    PrefService* prefs = client_->GetPrefs();
    if (prefs->FindPreference(prefs::kSafeBrowsingEnabled)) {
      pref_change_registrar_.Init(prefs);
      pref_change_registrar_.Add(
          prefs::kSafeBrowsingEnabled,
          base::BindRepeating(
              &SafeBrowsingTabHelper::UpdateClientSideDetectionHost,
              base::Unretained(this)));
      if (prefs->FindPreference(prefs::kSafeBrowsingEnhanced)) {
        pref_change_registrar_.Add(
            prefs::kSafeBrowsingEnhanced,
            base::BindRepeating(
                &SafeBrowsingTabHelper::UpdateClientSideDetectionHost,
                base::Unretained(this)));
      }
    }
  }
  UpdateClientSideDetectionHost();
}

SafeBrowsingTabHelper::~SafeBrowsingTabHelper() = default;

void SafeBrowsingTabHelper::UpdateClientSideDetectionHost() {
  if (!client_ || !web_state_) {
    csd_host_.reset();
    return;
  }
  PrefService* prefs = client_->GetPrefs();
  bool safe_browsing_enabled =
      prefs && prefs->FindPreference(prefs::kSafeBrowsingEnabled) &&
      safe_browsing::IsSafeBrowsingEnabled(*prefs);
  if (safe_browsing_enabled) {
    if (!csd_host_) {
      csd_host_ = client_->CreateClientSideDetectionHost(web_state_);
    }
  } else {
    csd_host_.reset();
  }
}

void SafeBrowsingTabHelper::SetDelegate(
    id<SafeBrowsingTabHelperDelegate> delegate) {
  delegate_ = delegate;
}

void SafeBrowsingTabHelper::RemoveDelegate() {
  delegate_ = nil;
}

void SafeBrowsingTabHelper::OpenSafeBrowsingSettings() {
  if (delegate_) {
    [delegate_ openSafeBrowsingSettings];
  }
}

void SafeBrowsingTabHelper::ShowEnhancedSafeBrowsingInfobar() {
  if (delegate_) {
    [delegate_ showEnhancedSafeBrowsingInfobar];
  }
}

// static
void SafeBrowsingTabHelper::ReportSecurityInterstitialShown(
    web::WebState* web_state,
    const security_interstitials::UnsafeResource& resource) {
  if (!web_state) {
    return;
  }
  SafeBrowsingTabHelper* helper =
      SafeBrowsingTabHelper::FromWebState(web_state);
  if (helper && helper->policy_decider_.client()) {
    helper->policy_decider_.client()->OnSecurityInterstitialShown(web_state,
                                                                  resource);
  }
}

// static
GURL SafeBrowsingTabHelper::GetCanonicalizedUrl(const GURL& url) {
  if (!url.is_valid()) {
    return url;
  }

  std::string hostname;
  std::string path;
  std::string query;
  safe_browsing::SBProtocolManagerUtil::CanonicalizeUrl(url, &hostname, &path,
                                                        &query);

  GURL::Replacements replacements;
  if (hostname.length()) {
    replacements.SetHostStr(hostname);
  }
  if (path.length()) {
    replacements.SetPathStr(path);
  }
  if (query.length()) {
    replacements.SetQueryStr(query);
  }
  replacements.ClearRef();

  return url.ReplaceComponents(replacements);
}

std::vector<GURL> SafeBrowsingTabHelper::GetRedirectChain() const {
  return policy_decider_.GetRedirectChain();
}

bool SafeBrowsingTabHelper::HasPendingMainFrameChecks() const {
  return policy_decider_.HasPendingMainFrameChecks();
}

bool SafeBrowsingTabHelper::IsUrlInCurrentOrPendingNavigation(
    const GURL& url) const {
  return policy_decider_.IsUrlInCurrentOrPendingNavigation(url);
}

#pragma mark - SafeBrowsingTabHelper::PolicyDecider

SafeBrowsingTabHelper::PolicyDecider::PolicyDecider(web::WebState* web_state,
                                                    SafeBrowsingClient* client)
    : web::WebStatePolicyDecider(web_state),
      web_state_(web_state),
      client_(client) {}

SafeBrowsingTabHelper::PolicyDecider::~PolicyDecider() = default;

bool SafeBrowsingTabHelper::PolicyDecider::IsQueryStale(
    const SafeBrowsingQueryManager::Query& query) {
  const GURL& url = query.url;
  return !GetOldestPendingMainFrameQuery(url);
}

bool SafeBrowsingTabHelper::PolicyDecider::IsQueryStale(
    const SafeBrowsingQueryManager::QueryData& query_data) {
  if (query_data.type == QueryType::kSync) {
    return !GetOldestPendingMainFrameQuery(query_data);
  }

  return GetPendingSupersededCommittedQuery(query_data) ==
             superseded_committed_async_queries_.end() &&
         !GetOldestPendingMainFrameQuery(query_data) &&
         !GetOldestPendingToBeCommittedQuery(query_data) &&
         !GetOldestPendingCommittedQuery(query_data);
}

void SafeBrowsingTabHelper::PolicyDecider::SetCommittedRedirectChain(
    const web::NavigationContext& navigation_context) {
  const int64_t navigation_id = navigation_context.GetNavigationId();
  const GURL& committed_url = navigation_context.GetUrl();
  const GURL canonical_committed_url =
      committed_url.is_valid()
          ? SafeBrowsingTabHelper::GetCanonicalizedUrl(committed_url)
          : GURL();
  // An invalid `committed_url` is treated as checkable to accommodate unit
  // tests whose `NavigationContext` omits `SetUrl()`.
  const bool can_check_committed_url =
      !committed_url.is_valid() ||
      client_->GetSafeBrowsingService()->CanCheckUrl(canonical_committed_url);
  const bool is_error_page = navigation_context.GetError() != nil;
  const bool is_safe_browsing_error_page =
      IsSafeBrowsingError(navigation_context.GetError());
  const bool owns_to_be_committed = OwnsToBeCommittedRedirectChain(
      navigation_id, canonical_committed_url, is_error_page);
  // Require `pending_main_frame_query_` to match `canonical_committed_url`
  // when valid so a commit that bypassed `ShouldAllowRequest()` does not adopt
  // a different navigation's pending query.
  // TODO(crbug.com/574569480): Track per-query navigation IDs on pending
  // queries so non-response commits can verify ownership by ID and preserve
  // pending queries belonging to strictly newer navigations.
  const bool matches_pending_query =
      pending_main_frame_query_ &&
      (!canonical_committed_url.is_valid() ||
       pending_main_frame_query_->url == canonical_committed_url);
  const GURL& effective_committed_url =
      committed_url.is_valid()
          ? committed_url
          : (owns_to_be_committed
                 ? to_be_committed_redirect_chain_.back().url
                 : (matches_pending_query ? pending_main_frame_query_->url
                                          : committed_url));
  // A request cancelled immediately in `ShouldAllowRequest()` via a
  // pre-existing `UnsafeResource` has `has_sync_check == false`.
  const bool is_cancelled_request_commit =
      can_check_committed_url && !owns_to_be_committed &&
      matches_pending_query && !pending_main_frame_query_->has_sync_check;

  const url::Origin new_origin =
      (!is_error_page && !is_cancelled_request_commit &&
       effective_committed_url.is_valid())
          ? url::Origin::Create(effective_committed_url)
          : url::Origin();

  MaybeRetainSupersededAsyncQueries(is_error_page, is_cancelled_request_commit,
                                    navigation_context.IsRendererInitiated(),
                                    new_origin);

  // Move `committed_redirect_chain_` onto the stack so all member updates
  // finish before any `MainFrameUrlQuery` destructor invokes a pending
  // `response_callback`.
  std::list<MainFrameUrlQuery> old_committed_redirect_chain =
      std::move(committed_redirect_chain_);
  committed_redirect_chain_.clear();
  committed_origin_ = new_origin;

  const bool can_commit_chain = !is_safe_browsing_error_page &&
                                !is_cancelled_request_commit &&
                                can_check_committed_url;
  if (can_commit_chain && owns_to_be_committed) {
    committed_navigation_id_ = navigation_id;
    committed_redirect_chain_ = std::move(to_be_committed_redirect_chain_);
    // When the committed chain is taken from `to_be_committed_redirect_chain_`,
    // any pending main frame query state belongs to a newer navigation that
    // started after `ShouldAllowResponse()`, so keep pending state and only
    // discard the to-be-committed state.
    DiscardToBeCommittedState();
  } else if (can_commit_chain && matches_pending_query &&
             pending_main_frame_query_->has_sync_check) {
    committed_navigation_id_ = navigation_id;
    if (!previous_main_frame_query_) {
      // Only include `pending_main_frame_redirect_chain_` when
      // `previous_main_frame_query_` is unset; otherwise it belongs to a
      // superseded prior navigation.
      committed_redirect_chain_ = std::move(pending_main_frame_redirect_chain_);
    }
    committed_redirect_chain_.push_back(std::move(*pending_main_frame_query_));
    ClearUncommittedMainFrameState();
  } else {
    // No checked query is associated with the committed navigation, so the
    // previous document's chain must not outlive it.
    committed_navigation_id_.reset();
    ClearUncommittedMainFrameState();
  }
}

void SafeBrowsingTabHelper::PolicyDecider::MaybeUpdatePreviousMainFrameQuery(
    const SafeBrowsingQueryManager::QueryData& query_data,
    const web::WebStatePolicyDecider::PolicyDecision& policy_decision) {
  if (!previous_main_frame_query_ ||
      !previous_main_frame_query_->MatchesQuery(*query_data.query)) {
    return;
  }
  if ((query_data.type == QueryType::kSync &&
       !previous_main_frame_query_->sync_check_complete) ||
      (query_data.type == QueryType::kAsync &&
       !previous_main_frame_query_->async_check_complete)) {
    previous_main_frame_query_->has_async_check =
        query_data.result->has_async_check;
    UpdateQuery(&previous_main_frame_query_.value(), query_data.type,
                policy_decision);
  }
}

std::vector<GURL> SafeBrowsingTabHelper::PolicyDecider::GetRedirectChain()
    const {
  std::vector<GURL> redirect_chain;
  redirect_chain.reserve(committed_redirect_chain_.size());
  for (const auto& query : committed_redirect_chain_) {
    redirect_chain.push_back(query.url);
  }
  return redirect_chain;
}

bool SafeBrowsingTabHelper::PolicyDecider::HasPendingMainFrameChecks() const {
  if (!superseded_committed_async_queries_.empty()) {
    return true;
  }
  return AnyActiveMainFrameQueryMatches([](const MainFrameUrlQuery& query) {
    return (query.has_sync_check && !query.sync_check_complete) ||
           (query.has_async_check && !query.async_check_complete);
  });
}

bool SafeBrowsingTabHelper::PolicyDecider::IsUrlInCurrentOrPendingNavigation(
    const GURL& url) const {
  if (!url.is_valid()) {
    return false;
  }
  const GURL canonical_url = SafeBrowsingTabHelper::GetCanonicalizedUrl(url);
  return AnyActiveMainFrameQueryMatches(
      [&canonical_url](const MainFrameUrlQuery& query) {
        return query.url == canonical_url;
      });
}

bool SafeBrowsingTabHelper::PolicyDecider::AnyActiveMainFrameQueryMatches(
    base::FunctionRef<bool(const MainFrameUrlQuery&)> predicate) const {
  auto is_query_cancelled = [](const MainFrameUrlQuery& query) {
    return query.IsCancelled();
  };
  auto chain_matches = [&](const std::list<MainFrameUrlQuery>& chain) {
    if (std::ranges::any_of(chain, is_query_cancelled)) {
      return false;
    }
    return std::ranges::any_of(chain, predicate);
  };

  if (pending_main_frame_query_) {
    bool pending_cancelled =
        is_query_cancelled(*pending_main_frame_query_) ||
        std::ranges::any_of(pending_main_frame_redirect_chain_,
                            is_query_cancelled);
    if (!pending_cancelled) {
      if (predicate(*pending_main_frame_query_) ||
          std::ranges::any_of(pending_main_frame_redirect_chain_, predicate)) {
        return true;
      }
      if (previous_main_frame_query_ &&
          !is_query_cancelled(*previous_main_frame_query_) &&
          predicate(*previous_main_frame_query_)) {
        return true;
      }
    }
  }

  return chain_matches(to_be_committed_redirect_chain_) ||
         chain_matches(committed_redirect_chain_);
}

bool SafeBrowsingTabHelper::PolicyDecider::IsReloadWithPendingUnsafeDecision(
    const web::WebStatePolicyDecider::RequestInfo& request_info,
    const GURL& request_url) const {
  // Only reloads and back/forward navigations can be repair loads. Regular
  // navigations and redirects on an unsafe host must stay allowed here; they
  // are evaluated in `ShouldAllowResponse()` once their check completes.
  bool is_reload_or_back_forward =
      ui::PageTransitionCoreTypeIs(request_info.transition_type,
                                   ui::PAGE_TRANSITION_RELOAD) ||
      (request_info.transition_type & ui::PAGE_TRANSITION_FORWARD_BACK);
  if (!is_reload_or_back_forward) {
    return false;
  }

  // The flagged document cannot be recognized by URL: `history.replaceState()`
  // rewrites both its NavigationItem and its WKBackForwardList item to an
  // attacker-chosen URL before the web layer re-loads it. Since
  // SafeBrowsingUrlAllowList keys decisions per origin, a decision still
  // pending for `request_url` means this reload targets the origin Safe
  // Browsing flagged, so it is blocked in favor of the stored resource.
  SafeBrowsingUrlAllowList* allow_list =
      SafeBrowsingUrlAllowList::FromWebState(web_state());
  return allow_list &&
         allow_list->IsUnsafeNavigationDecisionPending(request_url);
}

void SafeBrowsingTabHelper::PolicyDecider::ReloadPage(const GURL& url) {
  const GURL reload_url = url;
  base::WeakPtr<web::WebState> weak_web_state = web_state()->GetWeakPtr();
  ClearTrackedQueriesForReload();
  if (!weak_web_state) {
    return;
  }

  web::NavigationManager* navigation_manager =
      web_state()->GetNavigationManager();
  navigation_manager->DiscardNonCommittedItems();

  if (!navigation_manager->GetLastCommittedItem()) {
    // Without a committed item there is nothing to swap out, so fall back to
    // the standard reload.
    navigation_manager->Reload(web::ReloadType::NORMAL,
                               /*check_for_repost=*/false);
    return;
  }

  // A standard `navigation_manager->Reload()` call does nothing on iOS
  // if the WKWebView is currently displaying a custom HTML string. Since
  // this method is frequently called to swap out a local error page or a
  // committed page with a Safe Browsing interstitial, we must force a brand
  // new navigation to `reload_url` instead of relying on the native reload
  // command or the last committed item URL (which may have been rewritten by
  // same-document history operations such as `history.replaceState()`).
  web::NavigationManager::WebLoadParams params(reload_url);
  params.transition_type = ui::PAGE_TRANSITION_RELOAD;
  navigation_manager->LoadURLWithParams(params);
}

web::WebStatePolicyDecider::PolicyDecision
SafeBrowsingTabHelper::PolicyDecider::CreatePolicyDecision(
    const SafeBrowsingQueryManager::Query& query,
    const SafeBrowsingQueryManager::Result& result,
    web::WebState* web_state,
    bool is_stale) {
  // Create a policy decision using the query result.
  web::WebStatePolicyDecider::PolicyDecision policy_decision =
      web::WebStatePolicyDecider::PolicyDecision::Allow();
  if (result.show_error_page) {
    CHECK(result.resource);
    policy_decision = CreateSafeBrowsingErrorDecision(*result.resource);
  } else if (!result.proceed) {
    policy_decision = web::WebStatePolicyDecider::PolicyDecision::Cancel();
  }

  // If an error page needs to be displayed, record the pending decision and
  // store the unsafe resource.
  if (policy_decision.ShouldDisplayError()) {
    DCHECK(result.resource);

    // Store the navigation URL for the resource.
    UnsafeResource resource = *result.resource;
    resource.navigation_url = query.url;
    SafeBrowsingUrlAllowList::FromWebState(web_state)
        ->AddPendingUnsafeNavigationDecision(resource.navigation_url,
                                             resource.threat_type);

    // Store the UnsafeResource to be fetched later to populate the error page.
    // When `is_stale` is true and the container already holds an unsafe
    // resource for an active navigation, avoid overwriting the container's
    // single slot so that the live interstitial is not corrupted.
    // TODO(crbug.com/574569480): Store unsafe resources per origin. The allow
    // list still records a stale verdict's pending decision, so a later reload
    // of that origin is blocked using the live navigation's resource.
    SafeBrowsingUnsafeResourceContainer* container =
        SafeBrowsingUnsafeResourceContainer::FromWebState(web_state);
    if (!is_stale || !container->GetMainFrameUnsafeResource()) {
      container->StoreMainFrameUnsafeResource(resource);
    }
  }

  return policy_decision;
}

void SafeBrowsingTabHelper::PolicyDecider::HandlePolicyDecision(
    const SafeBrowsingQueryManager::Query& query,
    const web::WebStatePolicyDecider::PolicyDecision& policy_decision,
    SafeBrowsingUrlCheckerImpl::PerformedCheck performed_check) {
  DCHECK(!IsQueryStale(query));
  OnMainFrameUrlQueryDecided(query.url, policy_decision, performed_check);
}

void SafeBrowsingTabHelper::PolicyDecider::HandlePolicyDecision(
    const SafeBrowsingQueryManager::QueryData& query_data,
    const web::WebStatePolicyDecider::PolicyDecision& policy_decision) {
  DCHECK(!IsQueryStale(query_data));

  if (query_data.type == QueryType::kAsync) {
    OnMainFrameUrlAsyncQueryDecided(query_data, policy_decision);
  } else if (query_data.type == QueryType::kSync) {
    OnMainFrameUrlSyncQueryDecided(query_data, policy_decision);
  }
}

void SafeBrowsingTabHelper::PolicyDecider::UpdateForMainFrameDocumentChange(
    const web::NavigationContext& navigation_context) {
  NSError* error = navigation_context.GetError();
  const bool is_error_page = error != nil;
  const bool is_safe_browsing_error_page = IsSafeBrowsingError(error);
  if (is_error_page && !is_safe_browsing_error_page &&
      committed_navigation_id_ == navigation_context.GetNavigationId()) {
    // A post-commit error page reuses the initial navigation's
    // `NavigationContext` (and thus matches `committed_navigation_id_`), so its
    // redirect chain and any retained superseded async queries are preserved.
    return;
  }

  if (is_safe_browsing_error_page) {
    // A Safe Browsing error page is already committing; reset tracked query
    // state.
    SetCommittedRedirectChain(navigation_context);
    return;
  }

  // Discarded `MainFrameUrlQuery` destructors may synchronously run pending
  // `response_callback`s during `SetCommittedRedirectChain()`.
  base::WeakPtr<web::WebState> weak_web_state = web_state()->GetWeakPtr();
  SetCommittedRedirectChain(navigation_context);
  if (!weak_web_state) {
    return;
  }

  // While `SafeBrowsingUnsafeResourceContainer` holds a single main-frame
  // resource, prefer reloading the flagged hop matching that resource so the
  // interstitial shows the stored threat details when multiple hops in the
  // chain are flagged before commit. Fall back to the earliest flagged hop if
  // none matches.
  SafeBrowsingUnsafeResourceContainer* container =
      SafeBrowsingUnsafeResourceContainer::FromWebState(web_state());
  const UnsafeResource* main_frame_resource =
      container ? container->GetMainFrameUnsafeResource() : nullptr;
  auto it = committed_redirect_chain_.end();
  if (main_frame_resource) {
    it = std::ranges::find_if(committed_redirect_chain_,
                              [&](const MainFrameUrlQuery& query) {
                                return query.reload_on_commit &&
                                       query.url == main_frame_resource->url;
                              });
  }
  if (it == committed_redirect_chain_.end()) {
    it = std::ranges::find_if(committed_redirect_chain_,
                              &MainFrameUrlQuery::reload_on_commit);
  }
  if (it != committed_redirect_chain_.end()) {
    ReloadPage(it->url);
  }
}

void SafeBrowsingTabHelper::PolicyDecider::UpdateForMainFrameServerRedirect() {
  // The current `pending_main_frame_query_` is a server redirect from
  // `previous_main_frame_query_`, so add the latter to the pending redirect
  // chain. However, when a URL redirects to itself, ShouldAllowRequest may not
  // be called again, and in that case `previous_main_frame_query_` will not
  // have a new URL to add to the redirect chain.
  if (previous_main_frame_query_) {
    pending_main_frame_redirect_chain_.push_back(
        std::move(*previous_main_frame_query_));
    previous_main_frame_query_ = std::nullopt;

    const MainFrameUrlQuery& moved_query =
        pending_main_frame_redirect_chain_.back();
    if (moved_query.decision &&
        moved_query.decision->ShouldCancelNavigation()) {
      GURL moved_url = moved_query.url;
      client_->OnMainFrameUrlQueryCancellationDecided(web_state(), moved_url);
    }
  }
}

void SafeBrowsingTabHelper::PolicyDecider::OnMainFrameNavigationStarted(
    int64_t navigation_id,
    const GURL& url) {
  const GURL canonical_url = url.is_valid() ? GetCanonicalizedUrl(url) : url;
  std::erase_if(in_flight_navigations_, [navigation_id](const auto& entry) {
    return entry.first == navigation_id;
  });
  in_flight_navigations_.emplace_back(navigation_id, canonical_url);
  if (in_flight_navigations_.size() > kMaxInFlightNavigations) {
    in_flight_navigations_.erase(in_flight_navigations_.begin());
  }
}

void SafeBrowsingTabHelper::PolicyDecider::OnMainFrameNavigationRedirected(
    int64_t navigation_id,
    const GURL& url) {
  auto it = std::ranges::find_if(in_flight_navigations_,
                                 [navigation_id](const auto& entry) {
                                   return entry.first == navigation_id;
                                 });
  if (it != in_flight_navigations_.end()) {
    it->second = url.is_valid() ? GetCanonicalizedUrl(url) : url;
  }
}

void SafeBrowsingTabHelper::PolicyDecider::OnMainFrameNavigationCommitted(
    int64_t navigation_id) {
  auto it = std::ranges::find_if(in_flight_navigations_,
                                 [navigation_id](const auto& entry) {
                                   return entry.first == navigation_id;
                                 });
  if (it != in_flight_navigations_.end()) {
    in_flight_navigations_.erase(in_flight_navigations_.begin(), std::next(it));
    return;
  }
  std::erase_if(in_flight_navigations_, [navigation_id](const auto& entry) {
    return entry.first <= navigation_id;
  });
}

void SafeBrowsingTabHelper::PolicyDecider::
    OnMainFrameNavigationFinishedWithoutCommit(int64_t navigation_id) {
  // Any navigation present in `in_flight_navigations_` when
  // `to_be_committed_navigation_id_` is unknown did not match
  // `ShouldAllowResponse()`'s lookup, so it cannot own the chain.
  // TODO(crbug.com/574569480): Once pending queries are stamped with their
  // owning navigation ID on start/redirect, also discard any pending or
  // previous query owned by `navigation_id` here without disturbing a newer
  // navigation's request.
  const bool was_in_flight =
      std::erase_if(in_flight_navigations_, [navigation_id](const auto& entry) {
        return entry.first == navigation_id;
      }) > 0;
  if ((to_be_committed_navigation_id_.has_value() &&
       *to_be_committed_navigation_id_ == navigation_id) ||
      (!to_be_committed_navigation_id_.has_value() && !was_in_flight)) {
    DiscardToBeCommittedState();
  }
}

std::optional<int64_t>
SafeBrowsingTabHelper::PolicyDecider::FindInFlightNavigationId(
    const GURL& response_url) const {
  auto find_latest = [this](auto predicate) -> std::optional<int64_t> {
    for (auto it = in_flight_navigations_.rbegin();
         it != in_flight_navigations_.rend(); ++it) {
      if (predicate(*it)) {
        return it->first;
      }
    }
    return std::nullopt;
  };

  if (std::optional<int64_t> exact_match =
          find_latest([&response_url](const auto& entry) {
            return entry.second == response_url;
          })) {
    return exact_match;
  }
  for (auto hop_it = pending_main_frame_redirect_chain_.rbegin();
       hop_it != pending_main_frame_redirect_chain_.rend(); ++hop_it) {
    if (std::optional<int64_t> hop_match =
            find_latest([&hop_it](const auto& entry) {
              return entry.second == hop_it->url;
            })) {
      return hop_match;
    }
  }
  return std::nullopt;
}

bool SafeBrowsingTabHelper::PolicyDecider::OwnsToBeCommittedRedirectChain(
    int64_t navigation_id,
    const GURL& canonical_committed_url,
    bool is_error_page) const {
  if (to_be_committed_redirect_chain_.empty()) {
    return false;
  }
  if (to_be_committed_navigation_id_.has_value()) {
    return *to_be_committed_navigation_id_ == navigation_id;
  }
  if (pending_main_frame_query_ && is_error_page) {
    return false;
  }
  return !canonical_committed_url.is_valid() ||
         to_be_committed_redirect_chain_.back().url == canonical_committed_url;
}

void SafeBrowsingTabHelper::PolicyDecider::DiscardToBeCommittedState() {
  std::list<MainFrameUrlQuery> discarded_to_be_committed_redirect_chain =
      std::move(to_be_committed_redirect_chain_);
  to_be_committed_redirect_chain_.clear();
  to_be_committed_navigation_id_.reset();
}

void SafeBrowsingTabHelper::PolicyDecider::DiscardPendingMainFrameState() {
  std::optional<MainFrameUrlQuery> discarded_pending_query =
      std::move(pending_main_frame_query_);
  std::list<MainFrameUrlQuery> discarded_pending_redirect_chain =
      std::move(pending_main_frame_redirect_chain_);
  pending_main_frame_query_.reset();
  pending_main_frame_redirect_chain_.clear();
}

void SafeBrowsingTabHelper::PolicyDecider::ClearUncommittedMainFrameState() {
  // Move discarded query containers onto the stack so all member updates
  // finish before any `MainFrameUrlQuery` destructor invokes a pending
  // `response_callback`. Destroying these locals at scope exit may
  // synchronously destroy `web_state()` (and therefore `this`), so callers must
  // not access members afterward without checking a `WeakPtr` to `web_state()`.
  std::optional<MainFrameUrlQuery> discarded_pending_query =
      std::move(pending_main_frame_query_);
  std::optional<MainFrameUrlQuery> discarded_previous_query =
      std::move(previous_main_frame_query_);
  std::list<MainFrameUrlQuery> discarded_pending_redirect_chain =
      std::move(pending_main_frame_redirect_chain_);
  std::list<MainFrameUrlQuery> discarded_to_be_committed_redirect_chain =
      std::move(to_be_committed_redirect_chain_);
  pending_main_frame_query_.reset();
  previous_main_frame_query_.reset();
  pending_main_frame_redirect_chain_.clear();
  to_be_committed_redirect_chain_.clear();
  to_be_committed_navigation_id_.reset();
}

#pragma mark web::WebStatePolicyDecider

void SafeBrowsingTabHelper::PolicyDecider::ShouldAllowRequest(
    NSURLRequest* request,
    web::WebStatePolicyDecider::RequestInfo request_info,
    web::WebStatePolicyDecider::PolicyDecisionCallback callback) {
  bool is_main_frame = request_info.target_frame_is_main;
  if (!is_main_frame) {
    std::move(callback).Run(
        web::WebStatePolicyDecider::PolicyDecision::Allow());
    return;
  }

  // Allow navigations for URLs that cannot be checked by the service.
  GURL request_url = SafeBrowsingTabHelper::GetCanonicalizedUrl(
      net::GURLWithNSURL(request.URL));

  SafeBrowsingService* safe_browsing_service =
      client_->GetSafeBrowsingService();
  if (!safe_browsing_service->CanCheckUrl(request_url)) {
    return std::move(callback).Run(
        web::WebStatePolicyDecider::PolicyDecision::Allow());
  }

  // Track all pending URL queries.
  if (pending_main_frame_query_) {
    previous_main_frame_query_ = std::move(pending_main_frame_query_);
  }

  pending_main_frame_query_ = MainFrameUrlQuery(
      request_url, base::SysNSStringToUTF8([request HTTPMethod]));

  // If there is a pre-existing main frame unsafe resource that hasn't yet
  // resulted in an error page, this resource can be used to show the error page
  // for the current load. This can occur in back/forward navigations to safe
  // browsing error pages, where `ShouldAllowRequest()` is called multiple times
  // consecutively for the same URL, or when the web layer re-loads a committed
  // document whose URL was rewritten by history.replaceState().
  SafeBrowsingUnsafeResourceContainer* unsafe_resource_container =
      SafeBrowsingUnsafeResourceContainer::FromWebState(web_state());
  const security_interstitials::UnsafeResource* main_frame_resource =
      unsafe_resource_container->GetMainFrameUnsafeResource();
  if (main_frame_resource &&
      (main_frame_resource->url == request_url ||
       IsReloadWithPendingUnsafeDecision(request_info, request_url))) {
    return std::move(callback).Run(
        CreateSafeBrowsingErrorDecision(*main_frame_resource));
  }

  // Start the URL check.
  SafeBrowsingQueryManager* query_manager =
      SafeBrowsingQueryManager::FromWebState(web_state_);
  CHECK(query_manager);
  SafeBrowsingQueryManager::Query query(
      request_url, base::SysNSStringToUTF8([request HTTPMethod]));
  pending_main_frame_query_->query_id = query.query_id;
  pending_main_frame_query_->has_sync_check = true;
  pending_main_frame_query_->has_async_check = query_manager->StartQuery(query);

  // Allow all requests to continue.  If a safe browsing error is detected, the
  // navigation will be cancelled using the response policy decision.
  std::move(callback).Run(web::WebStatePolicyDecider::PolicyDecision::Allow());
}

void SafeBrowsingTabHelper::PolicyDecider::ShouldAllowResponse(
    NSURLResponse* response,
    web::WebStatePolicyDecider::ResponseInfo response_info,
    web::WebStatePolicyDecider::PolicyDecisionCallback callback) {
  if (!response_info.for_main_frame) {
    std::move(callback).Run(
        web::WebStatePolicyDecider::PolicyDecision::Allow());
    return;
  }

  // Allow navigations for URLs that cannot be checked by the service.
  SafeBrowsingService* safe_browsing_service =
      client_->GetSafeBrowsingService();
  GURL response_url = SafeBrowsingTabHelper::GetCanonicalizedUrl(
      net::GURLWithNSURL(response.URL));

  if (!safe_browsing_service->CanCheckUrl(response_url)) {
    // Discarded `MainFrameUrlQuery` destructors may synchronously run pending
    // `response_callback`s and destroy `web_state()`.
    base::WeakPtr<web::WebState> weak_web_state = web_state()->GetWeakPtr();
    ClearUncommittedMainFrameState();
    if (!weak_web_state) {
      std::move(callback).Run(
          web::WebStatePolicyDecider::PolicyDecision::Cancel());
      return;
    }
    return std::move(callback).Run(
        web::WebStatePolicyDecider::PolicyDecision::Allow());
  }

  if (!pending_main_frame_query_) {
    base::UmaHistogramBoolean("SafeBrowsing.IOS.RepeatedResponseCalled", true);
    return std::move(callback).Run(
        web::WebStatePolicyDecider::PolicyDecision::Allow());
  }

  base::UmaHistogramBoolean("SafeBrowsing.IOS.RepeatedResponseCalled", false);

  // When there's a server redirect, a ShouldAllowRequest call sometimes
  // doesn't happen for the target of the redirection. This seems to be fixed
  // in trunk WebKit. If a mismatch is detected, initiate an on-demand check
  // for the actual response URL.
  if (pending_main_frame_query_->url != response_url) {
    bool matching_hosts =
        pending_main_frame_query_->url.GetHost() == response_url.GetHost();
    UMA_HISTOGRAM_BOOLEAN(
        "IOS.SafeBrowsing.RedirectedRequestResponseHostsMatch", matching_hosts);

    std::string method = pending_main_frame_query_->http_method;
    previous_main_frame_query_ = std::move(pending_main_frame_query_);
    // `UpdateForMainFrameServerRedirect()` may call
    // `OnMainFrameUrlQueryCancellationDecided()` and synchronously destroy
    // `web_state()`.
    base::WeakPtr<web::WebState> weak_web_state = web_state()->GetWeakPtr();
    UpdateForMainFrameServerRedirect();
    if (!weak_web_state) {
      std::move(callback).Run(
          web::WebStatePolicyDecider::PolicyDecision::Cancel());
      return;
    }

    pending_main_frame_query_ = MainFrameUrlQuery(response_url, method);

    SafeBrowsingQueryManager* query_manager =
        SafeBrowsingQueryManager::FromWebState(web_state_);
    CHECK(query_manager);
    SafeBrowsingQueryManager::Query query(response_url, method);
    pending_main_frame_query_->query_id = query.query_id;
    pending_main_frame_query_->has_sync_check = true;
    pending_main_frame_query_->has_async_check =
        query_manager->StartQuery(query);
  } else if (!pending_main_frame_redirect_chain_.empty()) {
    UMA_HISTOGRAM_BOOLEAN(
        "IOS.SafeBrowsing.RedirectedRequestResponseHostsMatch", true);
  }
  // If the previous query wasn't added to a pending redirect chain, the
  // pending chain is no longer active, since DidRedirectNavigation() is
  // guaranteed to be called before ShouldAllowResponse() is called for the
  // redirection target.
  if (previous_main_frame_query_) {
    // The previous query was never added to a redirect chain, so the current
    // query is not a redirect. Move discarded queries onto the stack so member
    // state is cleared before any `MainFrameUrlQuery` destructor invokes a
    // pending `response_callback`.
    base::WeakPtr<web::WebState> weak_web_state = web_state()->GetWeakPtr();
    const std::optional<size_t> pending_query_id =
        pending_main_frame_query_->query_id;
    const GURL pending_url = pending_main_frame_query_->url;
    {
      std::optional<MainFrameUrlQuery> discarded_previous_query =
          std::move(previous_main_frame_query_);
      std::list<MainFrameUrlQuery> discarded_pending_redirect_chain =
          std::move(pending_main_frame_redirect_chain_);
      previous_main_frame_query_.reset();
      pending_main_frame_redirect_chain_.clear();
    }
    if (!weak_web_state || !pending_main_frame_query_ ||
        pending_main_frame_query_->query_id != pending_query_id ||
        pending_main_frame_query_->url != pending_url) {
      std::move(callback).Run(
          web::WebStatePolicyDecider::PolicyDecision::Cancel());
      return;
    }
  }

  // Record the owning navigation ID before the response callback can run so
  // `UpdateToBeCommittedRedirectChain()` can tie the chain to its navigation.
  pending_main_frame_query_->navigation_id =
      FindInFlightNavigationId(response_url);

  // Logic only needs to check if sync queries in the redirect chain are
  // completed since async queries can respond after navigation.
  std::optional<web::WebStatePolicyDecider::PolicyDecision> decision =
      RedirectChainDecisionWithFilter(RedirectChain::kPendingMainFrame,
                                      RedirectChainFilter::kSyncQueries);

  if (decision) {
    RecordCheckCompletedOnResponseMetric(/*check_completed=*/true);
    base::WeakPtr<web::WebState> weak_web_state = web_state()->GetWeakPtr();
    if (decision->ShouldAllowNavigation()) {
      UpdateToBeCommittedRedirectChain();
    } else {
      DiscardPendingMainFrameState();
    }
    if (!weak_web_state) {
      std::move(callback).Run(
          web::WebStatePolicyDecider::PolicyDecision::Cancel());
      return;
    }
    std::move(callback).Run(*decision);
  } else {
    RecordCheckCompletedOnResponseMetric(/*check_completed=*/false);
    pending_main_frame_query_->response_callback = std::move(callback);
    pending_main_frame_query_->delay_start_time = base::TimeTicks::Now();
  }
}

#pragma mark URL Check Completion Helpers

SafeBrowsingTabHelper::PolicyDecider::MainFrameUrlQuery*
SafeBrowsingTabHelper::PolicyDecider::GetOldestPendingMainFrameQuery(
    const GURL& url) {
  for (auto& query : pending_main_frame_redirect_chain_) {
    if (query.url == url && !query.decision) {
      return &query;
    }
  }

  if (pending_main_frame_query_ && pending_main_frame_query_->url == url &&
      !pending_main_frame_query_->decision) {
    return &pending_main_frame_query_.value();
  }

  return nullptr;
}

SafeBrowsingTabHelper::PolicyDecider::MainFrameUrlQuery*
SafeBrowsingTabHelper::PolicyDecider::GetOldestPendingMainFrameQuery(
    const SafeBrowsingQueryManager::QueryData& query_data) {
  MainFrameUrlQuery* redirect_chain_query = GetUnansweredQueryForRedirectChain(
      RedirectChain::kPendingMainFrame, query_data);
  if (redirect_chain_query) {
    return redirect_chain_query;
  }

  if (pending_main_frame_query_ &&
      pending_main_frame_query_->MatchesQuery(*query_data.query)) {
    if (query_data.type == QueryType::kSync &&
        !pending_main_frame_query_->sync_check_complete) {
      return &pending_main_frame_query_.value();
    }

    if (query_data.type == QueryType::kAsync &&
        !pending_main_frame_query_->async_check_complete) {
      return &pending_main_frame_query_.value();
    }
  }

  return nullptr;
}

SafeBrowsingTabHelper::PolicyDecider::MainFrameUrlQuery*
SafeBrowsingTabHelper::PolicyDecider::GetOldestPendingToBeCommittedQuery(
    const SafeBrowsingQueryManager::QueryData& query_data) {
  MainFrameUrlQuery* redirect_chain_query = GetUnansweredQueryForRedirectChain(
      RedirectChain::kToBeCommitted, query_data);
  return redirect_chain_query;
}

SafeBrowsingTabHelper::PolicyDecider::MainFrameUrlQuery*
SafeBrowsingTabHelper::PolicyDecider::GetOldestPendingCommittedQuery(
    const SafeBrowsingQueryManager::QueryData& query_data) {
  MainFrameUrlQuery* redirect_chain_query =
      GetUnansweredQueryForRedirectChain(RedirectChain::kCommitted, query_data);
  return redirect_chain_query;
}

std::map<size_t, GURL>::iterator
SafeBrowsingTabHelper::PolicyDecider::GetPendingSupersededCommittedQuery(
    const SafeBrowsingQueryManager::QueryData& query_data) {
  if (query_data.type != QueryType::kAsync) {
    return superseded_committed_async_queries_.end();
  }
  auto it =
      superseded_committed_async_queries_.find(query_data.query->query_id);
  if (it != superseded_committed_async_queries_.end() &&
      it->second == query_data.query->url) {
    return it;
  }
  return superseded_committed_async_queries_.end();
}

SafeBrowsingTabHelper::PolicyDecider::MainFrameUrlQuery*
SafeBrowsingTabHelper::PolicyDecider::GetUnansweredQueryForRedirectChain(
    RedirectChain redirect_chain,
    const SafeBrowsingQueryManager::QueryData& query_data) {
  std::list<MainFrameUrlQuery>* selected_redirect_chain = nullptr;

  switch (redirect_chain) {
    case RedirectChain::kPendingMainFrame:
      selected_redirect_chain = &pending_main_frame_redirect_chain_;
      break;
    case RedirectChain::kToBeCommitted:
      selected_redirect_chain = &to_be_committed_redirect_chain_;
      break;
    case RedirectChain::kCommitted:
      selected_redirect_chain = &committed_redirect_chain_;
      break;
    default:
      break;
  }

  for (auto& query : *selected_redirect_chain) {
    if (query.MatchesQuery(*query_data.query)) {
      if (query_data.type == QueryType::kAsync && !query.async_check_complete) {
        return &query;
      }

      if (query_data.type == QueryType::kSync && !query.sync_check_complete) {
        return &query;
      }
    }
  }

  return nullptr;
}

SafeBrowsingTabHelper::PolicyDecider::MainFrameUrlQuery*
SafeBrowsingTabHelper::PolicyDecider::FindUncommittedQuery(
    const SafeBrowsingQueryManager::Query& query) {
  for (auto& entry : to_be_committed_redirect_chain_) {
    if (entry.MatchesQuery(query)) {
      return &entry;
    }
  }
  for (auto& entry : pending_main_frame_redirect_chain_) {
    if (entry.MatchesQuery(query)) {
      return &entry;
    }
  }
  if (pending_main_frame_query_ &&
      pending_main_frame_query_->MatchesQuery(query)) {
    return &pending_main_frame_query_.value();
  }
  if (previous_main_frame_query_ &&
      previous_main_frame_query_->MatchesQuery(query)) {
    return &previous_main_frame_query_.value();
  }
  return nullptr;
}

void SafeBrowsingTabHelper::PolicyDecider::OnMainFrameUrlQueryDecided(
    const GURL& url,
    web::WebStatePolicyDecider::PolicyDecision decision,
    SafeBrowsingUrlCheckerImpl::PerformedCheck performed_check) {
  GetOldestPendingMainFrameQuery(url)->decision = decision;

  // If ShouldAllowResponse() has already been called for this URL, and if
  // an overall decision for the redirect chain can be computed, invoke this
  // URL's callback with the overall decision.
  if (!pending_main_frame_query_->response_callback.is_null()) {
    std::optional<web::WebStatePolicyDecider::PolicyDecision> overall_decision =
        MainFrameRedirectChainDecision();
    if (overall_decision) {
      web::WebStatePolicyDecider::PolicyDecisionCallback response_callback =
          std::move(pending_main_frame_query_->response_callback);
      if (overall_decision->ShouldAllowNavigation()) {
        RecordTotalDelayMetricForDelayedAllowedNavigation(
            pending_main_frame_query_->delay_start_time, performed_check);
      } else {
        base::TimeDelta delay = base::TimeTicks::Now() -
                                pending_main_frame_query_->delay_start_time;
        RecordTotalDelay2MetricForNavigation(delay, performed_check);
        pending_main_frame_query_.reset();
      }
      pending_main_frame_redirect_chain_.clear();
      base::WeakPtr<web::WebState> weak_web_state = web_state()->GetWeakPtr();
      std::move(response_callback).Run(*overall_decision);
      if (!weak_web_state) {
        return;
      }
    }
  } else {
    RecordTotalDelay2MetricForNavigation(base::TimeDelta(), performed_check);
  }

  if (decision.ShouldCancelNavigation()) {
    client_->OnMainFrameUrlQueryCancellationDecided(web_state(), url);
  }
}

void SafeBrowsingTabHelper::PolicyDecider::OnMainFrameUrlSyncQueryDecided(
    const SafeBrowsingQueryManager::QueryData& query_data,
    web::WebStatePolicyDecider::PolicyDecision decision) {
  const GURL& url = query_data.query->url;
  SafeBrowsingUrlCheckerImpl::PerformedCheck performed_check =
      query_data.performed_check;
  MainFrameUrlQuery* query = GetOldestPendingMainFrameQuery(query_data);
  query->has_async_check = query_data.result->has_async_check;
  UpdateQuery(query, query_data.type, decision);

  // If ShouldAllowResponse() has already been called for this URL, and if
  // an overall decision for the redirect chain can be computed, invoke this
  // URL's callback with the overall decision.
  if (!pending_main_frame_query_->response_callback.is_null()) {
    std::optional<web::WebStatePolicyDecider::PolicyDecision> sync_decision =
        RedirectChainDecisionWithFilter(RedirectChain::kPendingMainFrame,
                                        RedirectChainFilter::kSyncQueries);
    if (sync_decision) {
      // Move `response_callback` out before updating or resetting
      // `pending_main_frame_query_`.
      web::WebStatePolicyDecider::PolicyDecisionCallback response_callback =
          std::move(pending_main_frame_query_->response_callback);
      base::WeakPtr<web::WebState> weak_web_state = web_state()->GetWeakPtr();
      if (sync_decision->ShouldAllowNavigation()) {
        RecordTotalDelayMetricForDelayedAllowedNavigation(
            pending_main_frame_query_->delay_start_time, performed_check);
        UpdateToBeCommittedRedirectChain();
      } else {
        base::TimeDelta delay = base::TimeTicks::Now() -
                                pending_main_frame_query_->delay_start_time;
        RecordTotalDelay2MetricForNavigation(delay, performed_check);
        DiscardPendingMainFrameState();
      }
      if (!weak_web_state) {
        std::move(response_callback)
            .Run(web::WebStatePolicyDecider::PolicyDecision::Cancel());
        return;
      }
      std::move(response_callback).Run(*sync_decision);
      if (!weak_web_state) {
        return;
      }
    }
  } else {
    RecordTotalDelay2MetricForNavigation(base::TimeDelta(), performed_check);
  }

  if (decision.ShouldCancelNavigation()) {
    client_->OnMainFrameUrlQueryCancellationDecided(web_state(), url);
  }
}

void SafeBrowsingTabHelper::PolicyDecider::OnMainFrameUrlAsyncQueryDecided(
    const SafeBrowsingQueryManager::QueryData& query_data,
    web::WebStatePolicyDecider::PolicyDecision decision) {
  const SafeBrowsingQueryManager::Query query = *query_data.query;
  const GURL url = query.url;
  if (auto superseded_it = GetPendingSupersededCommittedQuery(query_data);
      superseded_it != superseded_committed_async_queries_.end()) {
    superseded_committed_async_queries_.erase(superseded_it);
    HandleCommittedAsyncQueryDecision(url, decision);
    return;
  }

  MainFrameUrlQuery* committed_query =
      GetOldestPendingCommittedQuery(query_data);
  if (committed_query) {
    UpdateQuery(committed_query, query_data.type, decision);
    HandleCommittedAsyncQueryDecision(url, decision);
    return;
  }

  if (MainFrameUrlQuery* to_be_committed_query =
          GetOldestPendingToBeCommittedQuery(query_data)) {
    UpdateQuery(to_be_committed_query, query_data.type, decision);
    to_be_committed_query = nullptr;
    if (decision.ShouldCancelNavigation()) {
      base::WeakPtr<web::WebState> weak_web_state = web_state()->GetWeakPtr();
      bool should_display_error =
          client_->OnMainFrameUrlQueryCancellationDecided(web_state(), url);
      if (weak_web_state && should_display_error &&
          decision.ShouldDisplayError()) {
        if (MainFrameUrlQuery* matching_query = FindUncommittedQuery(query)) {
          matching_query->reload_on_commit = true;
        }
      }
    }
    return;
  }

  if (MainFrameUrlQuery* oldest_pending_main_frame_query =
          GetOldestPendingMainFrameQuery(query_data)) {
    oldest_pending_main_frame_query->has_async_check =
        query_data.result->has_async_check;
    UpdateQuery(oldest_pending_main_frame_query, query_data.type, decision);
    oldest_pending_main_frame_query = nullptr;
    bool response_callback_was_null =
        pending_main_frame_query_->response_callback.is_null();
    base::WeakPtr<web::WebState> weak_web_state = web_state()->GetWeakPtr();

    // If an async check has an "unsafe" decision and hasn't ran the callback,
    // don't wait for sync checks to complete as the decision to block
    // navigation is decided.
    if (!response_callback_was_null && decision.ShouldDisplayError()) {
      web::WebStatePolicyDecider::PolicyDecisionCallback response_callback =
          std::move(pending_main_frame_query_->response_callback);
      DiscardPendingMainFrameState();
      if (!weak_web_state) {
        std::move(response_callback)
            .Run(web::WebStatePolicyDecider::PolicyDecision::Cancel());
        return;
      }
      std::move(response_callback).Run(decision);
      if (!weak_web_state) {
        return;
      }
    }

    if (decision.ShouldCancelNavigation()) {
      // Cancelling a prerender may synchronously destroy `web_state()` (and
      // this tab helper), so guard subsequent member access with
      // `weak_web_state`. Re-lookup `query` afterwards rather than holding a
      // raw pointer across the delegate call.
      bool should_display_error =
          client_->OnMainFrameUrlQueryCancellationDecided(web_state(), url);
      if (weak_web_state && should_display_error &&
          response_callback_was_null && decision.ShouldDisplayError()) {
        if (MainFrameUrlQuery* matching_query = FindUncommittedQuery(query)) {
          matching_query->reload_on_commit = true;
        }
      }
    }
  }
}

void SafeBrowsingTabHelper::PolicyDecider::HandleCommittedAsyncQueryDecision(
    const GURL& url,
    web::WebStatePolicyDecider::PolicyDecision decision) {
  if (!decision.ShouldCancelNavigation()) {
    return;
  }

  const GURL reload_url = url;
  base::WeakPtr<web::WebState> weak_web_state = web_state()->GetWeakPtr();
  bool should_display_error =
      client_->OnMainFrameUrlQueryCancellationDecided(web_state(), reload_url);
  if (weak_web_state && should_display_error && decision.ShouldDisplayError()) {
    ReloadPage(reload_url);
  }
}

void SafeBrowsingTabHelper::PolicyDecider::UpdateQuery(
    MainFrameUrlQuery* query,
    QueryType query_type,
    web::WebStatePolicyDecider::PolicyDecision decision) {
  if (query_type == QueryType::kSync) {
    query->sync_check_complete = true;
  } else if (query_type == QueryType::kAsync) {
    query->async_check_complete = true;
  }

  std::optional<web::WebStatePolicyDecider::PolicyDecision>& query_decision =
      query->decision;

  if (!query_decision || query_decision->ShouldAllowNavigation()) {
    query_decision = decision;
  }
}

std::optional<web::WebStatePolicyDecider::PolicyDecision>
SafeBrowsingTabHelper::PolicyDecider::MainFrameRedirectChainDecision() {
  if (pending_main_frame_query_->decision &&
      pending_main_frame_query_->decision->ShouldCancelNavigation()) {
    return pending_main_frame_query_->decision;
  }

  // If some query has received a decision to cancel the navigation or if
  // every query has received a decision to allow the navigation, there is
  // enough information to make an overall decision.
  std::optional<web::WebStatePolicyDecider::PolicyDecision> decision =
      pending_main_frame_query_->decision;
  for (auto& query : pending_main_frame_redirect_chain_) {
    if (!query.decision) {
      decision = std::nullopt;
    } else if (query.decision->ShouldCancelNavigation()) {
      decision = query.decision;
      break;
    }
  }

  return decision;
}

std::optional<web::WebStatePolicyDecider::PolicyDecision>
SafeBrowsingTabHelper::PolicyDecider::RedirectChainDecisionWithFilter(
    RedirectChain redirect_chain,
    RedirectChainFilter filter) {
  std::optional<web::WebStatePolicyDecider::PolicyDecision> decision =
      std::nullopt;
  std::list<MainFrameUrlQuery>* selected_redirect_chain = nullptr;

  if (redirect_chain == RedirectChain::kPendingMainFrame) {
    if (pending_main_frame_query_) {
      if (pending_main_frame_query_->decision &&
          pending_main_frame_query_->decision->ShouldCancelNavigation()) {
        return pending_main_frame_query_->decision;
      }

      decision =
          QueryDecisionFromFilter(*pending_main_frame_query_,
                                  pending_main_frame_query_->decision, filter);
    }

    selected_redirect_chain = &pending_main_frame_redirect_chain_;
  }

  if (redirect_chain == RedirectChain::kToBeCommitted) {
    selected_redirect_chain = &to_be_committed_redirect_chain_;
  }

  if (redirect_chain == RedirectChain::kCommitted) {
    selected_redirect_chain = &committed_redirect_chain_;
  }

  for (auto& query : *selected_redirect_chain) {
    if (!query.decision) {
      decision = std::nullopt;
    } else if (query.decision->ShouldCancelNavigation()) {
      decision = query.decision;
      break;
    } else {
      decision = QueryDecisionFromFilter(query, decision, filter);
    }
  }

  return decision;
}

std::optional<web::WebStatePolicyDecider::PolicyDecision>
SafeBrowsingTabHelper::PolicyDecider::QueryDecisionFromFilter(
    const MainFrameUrlQuery& query,
    std::optional<web::WebStatePolicyDecider::PolicyDecision> decision,
    RedirectChainFilter filter) {
  switch (filter) {
    case RedirectChainFilter::kSyncQueries:
      if (!query.sync_check_complete) {
        return std::nullopt;
      }
      break;
    case RedirectChainFilter::kAllQueries:
      if (!query.sync_check_complete || !query.async_check_complete) {
        return std::nullopt;
      }
      break;
    default:
      break;
  }

  return decision;
}

void SafeBrowsingTabHelper::PolicyDecider::UpdateToBeCommittedRedirectChain() {
  // Move replaced queries onto the stack so all member updates finish before
  // any `MainFrameUrlQuery` destructor invokes a pending `response_callback`.
  std::list<MainFrameUrlQuery> old_to_be_committed_redirect_chain =
      std::move(to_be_committed_redirect_chain_);
  to_be_committed_redirect_chain_.clear();
  to_be_committed_navigation_id_ =
      pending_main_frame_query_ ? pending_main_frame_query_->navigation_id
                                : std::nullopt;
  for (auto& query : pending_main_frame_redirect_chain_) {
    to_be_committed_redirect_chain_.push_back(std::move(query));
  }
  if (pending_main_frame_query_) {
    to_be_committed_redirect_chain_.push_back(
        std::move(*pending_main_frame_query_));
    pending_main_frame_query_.reset();
  }
  pending_main_frame_redirect_chain_.clear();
}

void SafeBrowsingTabHelper::PolicyDecider::MaybeRetainSupersededAsyncQueries(
    bool is_error_page,
    bool is_cancelled_request_commit,
    bool is_renderer_initiated,
    const url::Origin& new_origin) {
  if (!base::FeatureList::IsEnabled(
          safe_browsing::kSafeBrowsingRetainSameOriginAsyncQueries) ||
      is_error_page || is_cancelled_request_commit ||
      // WKWebView swipe-back BFCache restores are reported as
      // renderer-initiated with no user gesture by `ios/web`, so same-origin
      // swipe-backs also retain outgoing checks. Filtering
      // `ui::PAGE_TRANSITION_FORWARD_BACK` would also exclude script-initiated
      // `history.back()` navigations, so keep relying on
      // `is_renderer_initiated`.
      !is_renderer_initiated || new_origin.opaque() ||
      committed_origin_.opaque() ||
      !committed_origin_.IsSameOriginWith(new_origin)) {
    superseded_committed_async_queries_.clear();
    return;
  }

  bool has_incomplete_outgoing_async = false;
  for (const auto& query : committed_redirect_chain_) {
    if (query.IsCancelled()) {
      superseded_committed_async_queries_.clear();
      return;
    }
    if (query.HasIncompleteAsyncCheck()) {
      has_incomplete_outgoing_async = true;
    }
  }

  if (has_incomplete_outgoing_async) {
    for (const auto& query : committed_redirect_chain_) {
      if (query.HasIncompleteAsyncCheck()) {
        superseded_committed_async_queries_.emplace(*query.query_id, query.url);
      }
    }
  }
}

void SafeBrowsingTabHelper::PolicyDecider::ClearTrackedQueriesForReload() {
  // Move all query containers onto the stack so every member field is cleared
  // before any `MainFrameUrlQuery` destructor invokes a pending
  // `response_callback`.
  std::optional<MainFrameUrlQuery> pending_query =
      std::move(pending_main_frame_query_);
  std::optional<MainFrameUrlQuery> previous_query =
      std::move(previous_main_frame_query_);
  std::list<MainFrameUrlQuery> pending_redirect_chain =
      std::move(pending_main_frame_redirect_chain_);
  std::list<MainFrameUrlQuery> to_be_committed_redirect_chain =
      std::move(to_be_committed_redirect_chain_);
  std::list<MainFrameUrlQuery> committed_redirect_chain =
      std::move(committed_redirect_chain_);
  pending_main_frame_query_.reset();
  previous_main_frame_query_.reset();
  pending_main_frame_redirect_chain_.clear();
  to_be_committed_redirect_chain_.clear();
  to_be_committed_navigation_id_.reset();
  committed_redirect_chain_.clear();

  superseded_committed_async_queries_.clear();
  committed_navigation_id_.reset();
  committed_origin_ = url::Origin();
}

#pragma mark SafeBrowsingTabHelper::PolicyDecider::MainFrameUrlQuery

SafeBrowsingTabHelper::PolicyDecider::MainFrameUrlQuery::MainFrameUrlQuery(
    const GURL& url,
    const std::string& http_method)
    : url(url), http_method(http_method) {}

SafeBrowsingTabHelper::PolicyDecider::MainFrameUrlQuery::MainFrameUrlQuery(
    MainFrameUrlQuery&& query) = default;

SafeBrowsingTabHelper::PolicyDecider::MainFrameUrlQuery&
SafeBrowsingTabHelper::PolicyDecider::MainFrameUrlQuery::operator=(
    MainFrameUrlQuery&& other) = default;

SafeBrowsingTabHelper::PolicyDecider::MainFrameUrlQuery::~MainFrameUrlQuery() {
  if (!response_callback.is_null()) {
    std::move(response_callback)
        .Run(web::WebStatePolicyDecider::PolicyDecision::Cancel());
  }
}

bool SafeBrowsingTabHelper::PolicyDecider::MainFrameUrlQuery::IsCancelled()
    const {
  return !has_sync_check || (decision && decision->ShouldCancelNavigation());
}

bool SafeBrowsingTabHelper::PolicyDecider::MainFrameUrlQuery::
    HasIncompleteAsyncCheck() const {
  return has_async_check && !async_check_complete && query_id.has_value();
}

bool SafeBrowsingTabHelper::PolicyDecider::MainFrameUrlQuery::MatchesQuery(
    const SafeBrowsingQueryManager::Query& query) const {
  return query_id == query.query_id && url == query.url;
}

#pragma mark - SafeBrowsingTabHelper::QueryObserver

SafeBrowsingTabHelper::QueryObserver::QueryObserver(web::WebState* web_state,
                                                    PolicyDecider* decider)
    : web_state_(web_state), policy_decider_(decider) {
  DCHECK(policy_decider_);
  scoped_observation_.Observe(
      SafeBrowsingQueryManager::FromWebState(web_state));
}

SafeBrowsingTabHelper::QueryObserver::~QueryObserver() = default;

void SafeBrowsingTabHelper::QueryObserver::SafeBrowsingQueryFinished(
    SafeBrowsingQueryManager* manager,
    const SafeBrowsingQueryManager::Query& query,
    const SafeBrowsingQueryManager::Result& result,
    SafeBrowsingUrlCheckerImpl::PerformedCheck performed_check) {
  if (policy_decider_->IsQueryStale(query)) {
    return;
  }

  // Create a policy decision using the query result.
  web::WebStatePolicyDecider::PolicyDecision policy_decision =
      policy_decider_->CreatePolicyDecision(query, result, web_state_,
                                            /*is_stale=*/false);
  policy_decider_->HandlePolicyDecision(query, policy_decision,
                                        performed_check);
}

void SafeBrowsingTabHelper::QueryObserver::SafeBrowsingSyncQueryFinished(
    const SafeBrowsingQueryManager::QueryData& query_data) {
  bool is_stale = policy_decider_->IsQueryStale(query_data);
  // Unsafe verdicts are recorded even for stale queries so that a later
  // reload or repeated request to the flagged origin is still blocked.
  web::WebStatePolicyDecider::PolicyDecision policy_decision =
      policy_decider_->CreatePolicyDecision(
          *query_data.query, *query_data.result, web_state_, is_stale);
  if (is_stale) {
    policy_decider_->MaybeUpdatePreviousMainFrameQuery(query_data,
                                                       policy_decision);
    return;
  }

  policy_decider_->HandlePolicyDecision(query_data, policy_decision);
}

void SafeBrowsingTabHelper::QueryObserver::SafeBrowsingAsyncQueryFinished(
    const SafeBrowsingQueryManager::QueryData& query_data) {
  bool is_stale = policy_decider_->IsQueryStale(query_data);
  // Unsafe verdicts are recorded even for stale queries so that a later
  // reload or repeated request to the flagged origin is still blocked.
  web::WebStatePolicyDecider::PolicyDecision policy_decision =
      policy_decider_->CreatePolicyDecision(
          *query_data.query, *query_data.result, web_state_, is_stale);
  if (is_stale) {
    policy_decider_->MaybeUpdatePreviousMainFrameQuery(query_data,
                                                       policy_decision);
    return;
  }

  policy_decider_->HandlePolicyDecision(query_data, policy_decision);
}

void SafeBrowsingTabHelper::QueryObserver::SafeBrowsingQueryManagerDestroyed(
    SafeBrowsingQueryManager* manager) {
  DCHECK(scoped_observation_.IsObservingSource(manager));
  scoped_observation_.Reset();
}

#pragma mark - SafeBrowsingTabHelper::NavigationObserver

SafeBrowsingTabHelper::NavigationObserver::NavigationObserver(
    web::WebState* web_state,
    PolicyDecider* policy_decider)
    : policy_decider_(policy_decider) {
  DCHECK(policy_decider_);
  scoped_observation_.Observe(web_state);
}

SafeBrowsingTabHelper::NavigationObserver::~NavigationObserver() = default;

void SafeBrowsingTabHelper::NavigationObserver::DidStartNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  if (!navigation_context->IsSameDocument()) {
    policy_decider_->OnMainFrameNavigationStarted(
        navigation_context->GetNavigationId(), navigation_context->GetUrl());
  }
}

void SafeBrowsingTabHelper::NavigationObserver::DidRedirectNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  policy_decider_->OnMainFrameNavigationRedirected(
      navigation_context->GetNavigationId(), navigation_context->GetUrl());
  policy_decider_->UpdateForMainFrameServerRedirect();
}

void SafeBrowsingTabHelper::NavigationObserver::DidFinishNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  if (navigation_context->IsSameDocument()) {
    return;
  }

  int64_t navigation_id = navigation_context->GetNavigationId();
  if (navigation_context->HasCommitted()) {
    // Prune in-flight navigations before `UpdateForMainFrameDocumentChange()`
    // may start a reload, so that tracking is settled before re-entering the
    // navigation manager.
    policy_decider_->OnMainFrameNavigationCommitted(navigation_id);
    // A non-null error means the web layer committed an error page. A
    // post-commit error page reuses the initial navigation's context, whose
    // queries were already committed, while a provisional failure still has
    // its checked request in `pending_main_frame_query_`.
    policy_decider_->UpdateForMainFrameDocumentChange(*navigation_context);
  } else {
    // A superseded navigation's finish can arrive after a newer navigation's
    // `ShouldAllowRequest()`, so pending request state is left intact.
    policy_decider_->OnMainFrameNavigationFinishedWithoutCommit(navigation_id);
  }
}

void SafeBrowsingTabHelper::NavigationObserver::WebStateDestroyed(
    web::WebState* web_state) {
  DCHECK(scoped_observation_.IsObservingSource(web_state));
  scoped_observation_.Reset();
}
