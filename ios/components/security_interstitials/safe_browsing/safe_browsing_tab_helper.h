// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_COMPONENTS_SECURITY_INTERSTITIALS_SAFE_BROWSING_SAFE_BROWSING_TAB_HELPER_H_
#define IOS_COMPONENTS_SECURITY_INTERSTITIALS_SAFE_BROWSING_SAFE_BROWSING_TAB_HELPER_H_

#include <stddef.h>
#include <stdint.h>

#include <list>
#include <map>
#include <optional>
#include <utility>
#include <vector>

#include "base/containers/unique_ptr_adapters.h"
#import "base/functional/function_ref.h"
#import "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/safe_browsing/core/browser/db/database_manager.h"
#include "components/safe_browsing/core/browser/db/sb_protocol_manager_util.h"
#include "components/safe_browsing/core/browser/url_checker/safe_browsing_url_checker_impl.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_query_manager.h"
#import "ios/web/public/navigation/web_state_policy_decider.h"
#include "ios/web/public/web_state_observer.h"
#import "ios/web/public/web_state_user_data.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace safe_browsing {
class ClientSideDetectionHostBase;
}

namespace web {
class NavigationContext;
}

class SafeBrowsingClient;
@protocol SafeBrowsingTabHelperDelegate;

// Used to identify which redirect chain logic branch should be used. For
// example, `kPendingMainFrame` will use logic related to
// `pending_main_frame_redirect_chain_`.
enum class RedirectChain {
  kPendingMainFrame = 0,
  kToBeCommitted = 1,
  kCommitted = 2,
};

// Filters used to look for specific types of queries while iterating through a
// redirect chain. These filters can be used to affect if a partially completed
// policy decision is made. For example, `kSyncQueries` can be used to see if
// all sync queries were completed and return an overall policy decision for
// sync checks.
enum class RedirectChainFilter {
  kAllQueries = 0,
  kSyncQueries = 1,
};

// A tab helper that uses Safe Browsing to check whether URLs that are being
// navigated to are unsafe.
class SafeBrowsingTabHelper
    : public web::WebStateUserData<SafeBrowsingTabHelper> {
 public:
  ~SafeBrowsingTabHelper() override;

  SafeBrowsingTabHelper(const SafeBrowsingTabHelper&) = delete;
  SafeBrowsingTabHelper& operator=(const SafeBrowsingTabHelper&) = delete;

  // Sets delegate for safe browsing tab helper.
  void SetDelegate(id<SafeBrowsingTabHelperDelegate> delegate);
  // Removes delegate. Sets delegate to nil.
  void RemoveDelegate();
  // Tells delegate to open safe browsing settings.
  void OpenSafeBrowsingSettings();
  // Tells delegate to show enhanced safe browsing promo.
  void ShowEnhancedSafeBrowsingInfobar();

  // Reports a security interstitial shown event to the enterprise reporting
  // service.
  static void ReportSecurityInterstitialShown(
      web::WebState* web_state,
      const security_interstitials::UnsafeResource& resource);

  // Returns a canonicalized version of `url` as used by `SafeBrowsingService`
  // (stripping fragments, trailing hostname dots, and consecutive slashes).
  // Returns `url` unchanged if it is invalid.
  static GURL GetCanonicalizedUrl(const GURL& url);

  // Returns the redirect chain for the committed navigation, or an empty
  // vector if there is none.
  std::vector<GURL> GetRedirectChain() const;

  // Returns whether any non-cancelled main-frame Safe Browsing URL check is
  // still in flight for the current, pending, or retained superseded
  // same-origin navigation.
  bool HasPendingMainFrameChecks() const;

  // Returns whether `url` belongs to a non-cancelled current or pending
  // main-frame navigation (including redirects).
  bool IsUrlInCurrentOrPendingNavigation(const GURL& url) const;

  // Returns the client side detection host, or nullptr if disabled.
  safe_browsing::ClientSideDetectionHostBase* client_side_detection_host() {
    return csd_host_.get();
  }

 private:
  friend class SafeBrowsingTabHelperTest;
  friend class web::WebStateUserData<SafeBrowsingTabHelper>;

  // The maximum number of in-flight main-frame navigations tracked to attribute
  // responses to their navigations. Navigations that never finish (e.g. opened
  // Universal Links or superseded provisional failures) are pruned on the next
  // commit, so this only bounds pathological sequences of uncommitted
  // navigations.
  static constexpr size_t kMaxInFlightNavigations = 16;

  SafeBrowsingTabHelper(web::WebState* web_state, SafeBrowsingClient* client);

  // A WebStatePolicyDecider that queries the SafeBrowsing database on each
  // request, always allows the request, but uses the result of the
  // SafeBrowsing check to determine whether to allow the corresponding
  // response.
  class PolicyDecider : public web::WebStatePolicyDecider {
   public:
    PolicyDecider(web::WebState* web_state, SafeBrowsingClient* client);
    ~PolicyDecider() override;

    // Returns whether `query` is still relevant.  May return false if
    // navigations occurred before the URL check has finished.
    bool IsQueryStale(const SafeBrowsingQueryManager::Query& query);

    // Returns whether a query contained in `query_data` is still relevant. May
    // return false if navigations occurred before the URL check has finished.
    bool IsQueryStale(const SafeBrowsingQueryManager::QueryData& query_data);

    // Commits the pending or to-be-committed redirect chain as
    // `committed_redirect_chain_` and records `navigation_context`'s ID as its
    // owner in `committed_navigation_id_` when the committed URL can be checked
    // by Safe Browsing and is not a Safe Browsing error page or cancelled
    // request commit (clearing both otherwise). Adopts
    // `to_be_committed_redirect_chain_` when `navigation_context`'s ID owns it
    // (or when its owner is unknown, `pending_main_frame_query_` is not a
    // pre-response error page, and the chain's final URL matches the canonical
    // committed URL when valid), preserving any newer pending query; otherwise
    // commits `pending_main_frame_query_` if present and matching the canonical
    // committed URL (when valid), discarding all uncommitted state. Incomplete
    // asynchronous queries from an uncancelled outgoing committed chain are
    // retained in `superseded_committed_async_queries_` across
    // renderer-initiated, non-opaque, same-origin cross-document navigations;
    // otherwise retained queries are cleared.
    void SetCommittedRedirectChain(
        const web::NavigationContext& navigation_context);

    // Records check completion on `previous_main_frame_query_` if a candidate
    // redirect source finishes its check before `DidRedirectNavigation()` moves
    // it into `pending_main_frame_redirect_chain_`.
    void MaybeUpdatePreviousMainFrameQuery(
        const SafeBrowsingQueryManager::QueryData& query_data,
        const web::WebStatePolicyDecider::PolicyDecision& policy_decision);

    // Returns the redirect chain for the committed navigation.
    std::vector<GURL> GetRedirectChain() const;

    // Returns whether any non-cancelled main-frame Safe Browsing URL check is
    // still in flight for the current, pending, or retained superseded
    // same-origin navigation.
    bool HasPendingMainFrameChecks() const;

    // Returns whether `url` belongs to a non-cancelled current or pending
    // main-frame navigation (including redirects).
    bool IsUrlInCurrentOrPendingNavigation(const GURL& url) const;

    // Reloads the page with `url`. Used when a reload is necessary for
    // triggering an error page.
    void ReloadPage(const GURL& url);

    // Returns a policy decision based on query `result`. When `is_stale` is
    // true and an unsafe resource is already stored in the container, pending
    // unsafe navigation decisions are still recorded in the allow list, but the
    // container's resource is not overwritten so a live interstitial is not
    // corrupted.
    web::WebStatePolicyDecider::PolicyDecision CreatePolicyDecision(
        const SafeBrowsingQueryManager::Query& query,
        const SafeBrowsingQueryManager::Result& result,
        web::WebState* web_state,
        bool is_stale);

    // Stores `policy_decision` for `query`.  `query` must not be stale.
    // `performed_check` is the type of check that was performed when deciding
    // the query.
    void HandlePolicyDecision(
        const SafeBrowsingQueryManager::Query& query,
        const web::WebStatePolicyDecider::PolicyDecision& policy_decision,
        safe_browsing::SafeBrowsingUrlCheckerImpl::PerformedCheck
            performed_check);

    // Uses `query_data` to store the `policy_decision` for a non-stale query
    // taking into account if the check is a sync or async check.
    void HandlePolicyDecision(
        const SafeBrowsingQueryManager::QueryData& query_data,
        const web::WebStatePolicyDecider::PolicyDecision& policy_decision);

    // Notifies the policy decider that a new main frame document has committed
    // for `navigation_context`. A non-Safe-Browsing error page whose navigation
    // ID matches `committed_navigation_id_` is a post-commit failure of the
    // already committed navigation. In that case, all Safe Browsing state
    // (committed, superseded async, pending, and reload-on-commit) is left
    // untouched so that late verdicts for the committed document are still
    // honored.
    void UpdateForMainFrameDocumentChange(
        const web::NavigationContext& navigation_context);

    // Notifies the policy decider that the most recent main frame query is
    // a server redirect of the previous main frame query.
    void UpdateForMainFrameServerRedirect();

    // Records that a main-frame navigation with `navigation_id` has started at
    // `url`.
    void OnMainFrameNavigationStarted(int64_t navigation_id, const GURL& url);

    // Updates the latest URL for an in-flight main-frame navigation with
    // `navigation_id` after a server redirect to `url`.
    void OnMainFrameNavigationRedirected(int64_t navigation_id,
                                         const GURL& url);

    // Records that `navigation_id` has committed, pruning it and any
    // earlier-started in-flight navigations (or those with ID <=
    // `navigation_id` if untracked) that can no longer commit.
    void OnMainFrameNavigationCommitted(int64_t navigation_id);

    // Records that `navigation_id` finished without committing, discarding
    // `to_be_committed_redirect_chain_` if `navigation_id` owns it, or if its
    // owner is unknown and `navigation_id` was not tracked as an in-flight
    // navigation.
    void OnMainFrameNavigationFinishedWithoutCommit(int64_t navigation_id);

    SafeBrowsingClient* client() const { return client_; }

   private:
    // Discards the to-be-committed main frame state
    // (`to_be_committed_redirect_chain_` and `to_be_committed_navigation_id_`)
    // without clearing pending queries for subsequent in-flight navigations.
    // Moves `to_be_committed_redirect_chain_` onto the stack before clearing
    // member state so all member updates finish before any `MainFrameUrlQuery`
    // destructor invokes a pending `response_callback`. Destroying that local
    // may synchronously destroy `web_state()` (and therefore `this`), so
    // callers must not access members afterward without checking a `WeakPtr` to
    // `web_state()`.
    void DiscardToBeCommittedState();

    // Discards `pending_main_frame_query_` and
    // `pending_main_frame_redirect_chain_` without clearing
    // `previous_main_frame_query_` or to-be-committed state. Moves discarded
    // queries onto the stack before resetting/clearing member state so all
    // member updates finish before any `MainFrameUrlQuery` destructor invokes a
    // pending `response_callback`. Destroying those locals may synchronously
    // destroy `web_state()` (and therefore `this`), so callers must not access
    // members afterward without checking a `WeakPtr` to `web_state()`.
    void DiscardPendingMainFrameState();

    // Clears all uncommitted main frame state (`pending_main_frame_query_`,
    // `previous_main_frame_query_`, `pending_main_frame_redirect_chain_`,
    // `to_be_committed_redirect_chain_`, and `to_be_committed_navigation_id_`),
    // moving containers onto the stack so member state is reset before any
    // `MainFrameUrlQuery` destructor invokes a pending `response_callback`.
    // Destroying those locals may synchronously destroy `web_state()` (and
    // therefore `this`), so callers must not access members afterward without
    // checking a `WeakPtr` to `web_state()`.
    void ClearUncommittedMainFrameState();

    // Represents a single Safe Browsing query URL, along with the corresponding
    // decision once it's received, the callback to invoke once the decision
    // is known, and tracks if the async or sync check for the respective query
    // is complete.
    struct MainFrameUrlQuery {
      explicit MainFrameUrlQuery(const GURL& url,
                                 const std::string& http_method);
      MainFrameUrlQuery(MainFrameUrlQuery&& query);
      MainFrameUrlQuery& operator=(MainFrameUrlQuery&& other);
      ~MainFrameUrlQuery();

      // Returns whether this request was cancelled immediately in
      // `ShouldAllowRequest()` without starting a Safe Browsing check, or has
      // received a cancelling policy decision.
      bool IsCancelled() const;

      // Returns whether this entry has a started asynchronous Safe Browsing
      // check that has not yet completed.
      bool HasIncompleteAsyncCheck() const;

      // Returns whether this entry matches `query` by exact query ID and URL.
      // Entries without an assigned `query_id` never match.
      bool MatchesQuery(const SafeBrowsingQueryManager::Query& query) const;

      GURL url;
      std::string http_method;
      std::optional<size_t> query_id;
      std::optional<web::WebStatePolicyDecider::PolicyDecision> decision;
      web::WebStatePolicyDecider::PolicyDecisionCallback response_callback;
      bool has_sync_check = false;
      bool has_async_check = false;
      bool sync_check_complete = false;
      bool async_check_complete = false;
      // Set when an async check decides this URL is unsafe after its response
      // callback has already run or before a response callback is stored, so
      // that the interstitial is shown by reloading once the navigation
      // commits.
      bool reload_on_commit = false;

      // The navigation ID of the in-flight navigation that owns this query, if
      // known when `ShouldAllowResponse()` runs.
      std::optional<int64_t> navigation_id;

      // The time at which a navigation was delayed waiting for the result of
      // this query.
      base::TimeTicks delay_start_time;
    };

    // web::WebStatePolicyDecider implementation
    void ShouldAllowRequest(
        NSURLRequest* request,
        web::WebStatePolicyDecider::RequestInfo request_info,
        web::WebStatePolicyDecider::PolicyDecisionCallback callback) override;
    void ShouldAllowResponse(
        NSURLResponse* response,
        web::WebStatePolicyDecider::ResponseInfo response_info,
        web::WebStatePolicyDecider::PolicyDecisionCallback callback) override;

    // Returns whether any query in a non-cancelled active main-frame
    // navigation chain (pending, candidate redirect source, to-be-committed, or
    // committed) satisfies `predicate`.
    bool AnyActiveMainFrameQueryMatches(
        base::FunctionRef<bool(const MainFrameUrlQuery&)> predicate) const;

    // Returns the oldest query for `url` that has not yet received a decision.
    // If there are no queries for `url` or if all such queries have already
    // been decided, returns null.
    MainFrameUrlQuery* GetOldestPendingMainFrameQuery(const GURL& url);

    // Returns the oldest pending main frame query for `query_data` that has not
    // yet received a decision taking into account `query_data` to distinguish
    // sync and async queries. If there are no queries for `query_data` or if
    // all relevant queries have already been decided, returns null.
    MainFrameUrlQuery* GetOldestPendingMainFrameQuery(
        const SafeBrowsingQueryManager::QueryData& query_data);

    // Returns the oldest pending query for the
    // `to_be_committed_redirect_chain_` that has not yet received a decision
    // taking into account `query_data` to distinguish sync and async queries.
    // If there are no queries for `query_data` or if all relevant queries have
    // already been decided, returns null.
    MainFrameUrlQuery* GetOldestPendingToBeCommittedQuery(
        const SafeBrowsingQueryManager::QueryData& query_data);

    // Returns the oldest pending query for the `committed_redirect_chain_` that
    // has not yet received a decision taking into account `query_data` to
    // distinguish sync and async queries. If there are no queries for
    // `query_data` or if all relevant queries have already been decided,
    // returns null.
    MainFrameUrlQuery* GetOldestPendingCommittedQuery(
        const SafeBrowsingQueryManager::QueryData& query_data);

    // Returns an iterator to the matching incomplete asynchronous query in
    // `superseded_committed_async_queries_`, or `end()` if none matches.
    std::map<size_t, GURL>::iterator GetPendingSupersededCommittedQuery(
        const SafeBrowsingQueryManager::QueryData& query_data);

    // Iterates through the `redirect_chain` and uses `query_data` to return an
    // unanswered sync or async query.
    MainFrameUrlQuery* GetUnansweredQueryForRedirectChain(
        RedirectChain redirect_chain,
        const SafeBrowsingQueryManager::QueryData& query_data);

    // Returns the uncommitted query matching `query` across the to-be-committed
    // and pending main-frame query state, regardless of whether its async check
    // has already been marked complete, or null if it has been cleared.
    MainFrameUrlQuery* FindUncommittedQuery(
        const SafeBrowsingQueryManager::Query& query);

    // Returns whether the navigation described by `request_info` to
    // `request_url` is a reload or back/forward load issued while Safe
    // Browsing still has an undecided unsafe navigation for `request_url`'s
    // origin. Such a load is the web layer re-loading the flagged document,
    // whose URL may have been rewritten by a same-document history operation
    // and therefore cannot be matched against the unsafe resource directly.
    bool IsReloadWithPendingUnsafeDecision(
        const web::WebStatePolicyDecider::RequestInfo& request_info,
        const GURL& request_url) const;

    // Callback invoked when a main frame query for `url` has finished with
    // `decision` after performing a check of type `performed_check`.
    void OnMainFrameUrlQueryDecided(
        const GURL& url,
        web::WebStatePolicyDecider::PolicyDecision decision,
        safe_browsing::SafeBrowsingUrlCheckerImpl::PerformedCheck
            performed_check);

    // Callback invoked when a main frame query using `query_data` has finished
    // with `decision` after performing a sync check.
    void OnMainFrameUrlSyncQueryDecided(
        const SafeBrowsingQueryManager::QueryData& query_data,
        web::WebStatePolicyDecider::PolicyDecision decision);

    // Decisions made from async checks aren't required to allow a navigation to
    // proceed. Therefore, this function doesn't necessarily run the response
    // callback provided from `PolicyDecider::ShouldAllowResponse()`. The main
    // purpose of `OnMainFrameUrlAsyncQueryDecided()` is to update the policy
    // `decision` and to potentially block a navigation if an unsafe decision is
    // received from an async check.
    void OnMainFrameUrlAsyncQueryDecided(
        const SafeBrowsingQueryManager::QueryData& query_data,
        web::WebStatePolicyDecider::PolicyDecision decision);

    // Notifies the client and reloads `url` when an asynchronous verdict for a
    // committed or retained superseded query requires cancellation.
    void HandleCommittedAsyncQueryDecision(
        const GURL& url,
        web::WebStatePolicyDecider::PolicyDecision decision);

    // Updates a MainFrameUrlQuery's components and the related policy
    // `decision`.
    void UpdateQuery(MainFrameUrlQuery* query,
                     QueryType query_type,
                     web::WebStatePolicyDecider::PolicyDecision decision);

    // Returns the policy decision determined by the results of queries for URLs
    // in the main-frame redirect chain and the `pending_main_frame_query`. If
    // at least one such query has received a decision to cancel the navigation,
    // the overall decision is to cancel, even if some queries have not yet
    // received a response. If all queries have received a decision to allow the
    // navigation, the overall decision is to allow the navigation. Otherwise,
    // the overall decision depends on query results that have not yet been
    // received, so std::nullopt is returned.
    std::optional<web::WebStatePolicyDecider::PolicyDecision>
    MainFrameRedirectChainDecision();

    // Returns the policy decision determined by the results of queries for URLs
    // in a `redirect_chain`, and a redirect chain filter. Regardless of the
    // `filter`, if at least one such query has received a decision to cancel
    // the navigation, the overall decision is to cancel, even if some queries
    // have not yet received a response. After applying the `filter`, if the
    // relevant queries have a decision to allow the navigation, then the
    // decision is to allow the navigation. Otherwise, the overall decision
    // depends on query results that have not yet been received, so std::nullopt
    // is returned.
    std::optional<web::WebStatePolicyDecider::PolicyDecision>
    RedirectChainDecisionWithFilter(RedirectChain redirect_chain,
                                    RedirectChainFilter filter);

    // The sync_check_complete and async_check_complete from `query` are used to
    // detect if a query belongs to a certain RedirectChainFilter. Returns
    // std::nullopt if `query` is not apart of the `filter`. If the query
    // belongs, `decision` is returned.
    std::optional<web::WebStatePolicyDecider::PolicyDecision>
    QueryDecisionFromFilter(
        const MainFrameUrlQuery& query,
        std::optional<web::WebStatePolicyDecider::PolicyDecision> decision,
        RedirectChainFilter filter);

    // Moves `pending_main_frame_redirect_chain_` and
    // `pending_main_frame_query_` to `to_be_committed_redirect_chain_`, moving
    // replaced queries onto the stack so all member updates finish before any
    // `MainFrameUrlQuery` destructor invokes a pending `response_callback`.
    // Destroying those replaced queries may synchronously destroy `web_state()`
    // (and therefore `this`), so callers must check a `WeakPtr` to
    // `web_state()` before accessing members afterward.
    void UpdateToBeCommittedRedirectChain();

    // Retains incomplete asynchronous queries from an uncancelled
    // `committed_redirect_chain_` in `superseded_committed_async_queries_` when
    // committing a renderer-initiated, non-opaque, same-origin document;
    // otherwise clears `superseded_committed_async_queries_`. Must be called
    // before `committed_redirect_chain_` and `committed_origin_` are updated.
    void MaybeRetainSupersededAsyncQueries(bool is_error_page,
                                           bool is_cancelled_request_commit,
                                           bool is_renderer_initiated,
                                           const url::Origin& new_origin);

    // Clears all tracked main-frame query state before triggering an
    // interstitial reload, moving callback-bearing queries onto the stack so
    // member state is cleared before any pending response callback runs.
    void ClearTrackedQueriesForReload();

    // Returns the most recently started in-flight navigation ID whose URL
    // matches `response_url` or matches an earlier hop in
    // `pending_main_frame_redirect_chain_` (for unnotified server redirects),
    // or `std::nullopt` if no such navigation is in flight.
    std::optional<int64_t> FindInFlightNavigationId(
        const GURL& response_url) const;

    // Returns whether `navigation_id` owns `to_be_committed_redirect_chain_`.
    // When the owner is unknown (e.g. if `DidStartNavigation()` was not
    // observed), requires both that the commit is not a pre-response error page
    // and that the chain's final URL matches `canonical_committed_url` (when
    // valid), so an unattributed commit such as a BFCache restore to a
    // different URL does not adopt a stale chain.
    bool OwnsToBeCommittedRedirectChain(int64_t navigation_id,
                                        const GURL& canonical_committed_url,
                                        bool is_error_page) const;

    // The associated web state.
    raw_ptr<web::WebState> web_state_;
    // The safe browsing client.
    raw_ptr<SafeBrowsingClient> client_ = nullptr;
    // The pending query for the main frame navigation, if any.
    std::optional<MainFrameUrlQuery> pending_main_frame_query_;
    // The previous query for main frame, navigation, if any. This is tracked
    // as a potential redirect source for the current
    // `pending_main_frame_query_`.
    std::optional<MainFrameUrlQuery> previous_main_frame_query_;
    // A list of queries corresponding to the redirect chain leading to the
    // current `pending_main_frame_query_`. This does not include
    // `pending_main_frame_query_` itself.
    std::list<MainFrameUrlQuery> pending_main_frame_redirect_chain_;
    // A list of queries corresponding to the redirect chain saved at
    // `ShouldAllowResponse()` and before `DidFinishNavigation()`.
    std::list<MainFrameUrlQuery> to_be_committed_redirect_chain_;
    // The navigation ID of the navigation that owns
    // `to_be_committed_redirect_chain_`, if known.
    std::optional<int64_t> to_be_committed_navigation_id_;
    // In-flight main-frame `(navigation_id, canonical_url)` pairs in start
    // order, bounded to `kMaxInFlightNavigations`.
    std::vector<std::pair<int64_t, GURL>> in_flight_navigations_;
    // A list of queries corresponding to the redirect chain saved after
    // DidFinishNavigation() is called.
    std::list<MainFrameUrlQuery> committed_redirect_chain_;
    // Incomplete asynchronous queries (keyed by `query_id` -> canonical URL)
    // retained from superseded committed documents across renderer-initiated,
    // same-origin cross-document navigations.
    std::map<size_t, GURL> superseded_committed_async_queries_;
    // The navigation ID of the navigation that populated
    // `committed_redirect_chain_`, if any.
    std::optional<int64_t> committed_navigation_id_;
    // The origin of the most recently committed non-error, uncancelled
    // main-frame document, or an opaque origin otherwise.
    url::Origin committed_origin_;
  };

  // Helper object that observes results of URL check queries.
  class QueryObserver : public SafeBrowsingQueryManager::Observer {
   public:
    QueryObserver(web::WebState* web_state, PolicyDecider* decider);
    ~QueryObserver() override;

   private:
    // SafeBrowsingQueryManager::Observer:
    void SafeBrowsingQueryFinished(
        SafeBrowsingQueryManager* manager,
        const SafeBrowsingQueryManager::Query& query,
        const SafeBrowsingQueryManager::Result& result,
        safe_browsing::SafeBrowsingUrlCheckerImpl::PerformedCheck
            performed_check) override;
    void SafeBrowsingSyncQueryFinished(
        const SafeBrowsingQueryManager::QueryData& query_data) override;
    void SafeBrowsingAsyncQueryFinished(
        const SafeBrowsingQueryManager::QueryData& query_data) override;
    void SafeBrowsingQueryManagerDestroyed(
        SafeBrowsingQueryManager* manager) override;

    raw_ptr<web::WebState> web_state_ = nullptr;
    raw_ptr<PolicyDecider> policy_decider_ = nullptr;
    base::ScopedObservation<SafeBrowsingQueryManager,
                            SafeBrowsingQueryManager::Observer>
        scoped_observation_{this};
  };

  // Helper object that tells the policy decider when main frame navigations
  // start, redirect, and finish, so that the decider can associate queries that
  // are part of a redirection chain, attribute responses to the navigations
  // that own them, and reset state once a navigation is finished.
  class NavigationObserver : public web::WebStateObserver {
   public:
    NavigationObserver(web::WebState* web_state, PolicyDecider* policy_decider);
    ~NavigationObserver() override;

   private:
    // web::WebStateObserver:
    void DidStartNavigation(
        web::WebState* web_state,
        web::NavigationContext* navigation_context) override;
    void DidRedirectNavigation(
        web::WebState* web_state,
        web::NavigationContext* navigation_context) override;
    void DidFinishNavigation(
        web::WebState* web_state,
        web::NavigationContext* navigation_context) override;
    void WebStateDestroyed(web::WebState* web_state) override;

    raw_ptr<PolicyDecider> policy_decider_ = nullptr;
    base::ScopedObservation<web::WebState, web::WebStateObserver>
        scoped_observation_{this};
  };

  // Updates the ClientSideDetectionHost based on current Safe Browsing
  // settings.
  void UpdateClientSideDetectionHost();

  raw_ptr<web::WebState> web_state_ = nullptr;
  raw_ptr<SafeBrowsingClient> client_ = nullptr;
  PrefChangeRegistrar pref_change_registrar_;
  std::unique_ptr<safe_browsing::ClientSideDetectionHostBase> csd_host_;

  PolicyDecider policy_decider_;
  QueryObserver query_observer_;
  NavigationObserver navigation_observer_;
  __weak id<SafeBrowsingTabHelperDelegate> delegate_ = nil;
};

#endif  // IOS_COMPONENTS_SECURITY_INTERSTITIALS_SAFE_BROWSING_SAFE_BROWSING_TAB_HELPER_H_
