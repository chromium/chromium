// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SAFE_BROWSING_CONTENT_BROWSER_URL_CHECKER_ASYNC_CHECK_TRACKER_H_
#define COMPONENTS_SAFE_BROWSING_CONTENT_BROWSER_URL_CHECKER_ASYNC_CHECK_TRACKER_H_

#include <memory>
#include <optional>

#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/time/time.h"
#include "components/safe_browsing/content/browser/url_checker/url_checker_holder.h"
#include "components/security_interstitials/core/unsafe_resource.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "url/origin.h"

namespace safe_browsing {

class BaseUIManager;

// AsyncCheckTracker is responsible for:
// * Manage the lifetime of any `UrlCheckerHolder` that is not able to
// complete before BrowserUrlLoaderThrottle::WillProcessResponse is called.
// * Trigger a warning based on the result from `UrlCheckerHolder` if the
// check is completed between BrowserUrlLoaderThrottle::WillProcessResponse and
// WebContentsObserver::DidFinishNavigation. If the check is completed before
// WillProcessResponse, SafeBrowsingNavigationThrottle will trigger the warning.
// If the check is completed after DidFinishNavigation,
// BaseUIManager::DisplayBlockingPage will trigger the warning.
// * Track and provide the status of navigation that is associated with
// UnsafeResource. Other classes can add themselves as an observer and get
// notified when certain events happen.
// This class should only be called on the UI thread.
class AsyncCheckTracker
    : public content::WebContentsUserData<AsyncCheckTracker>,
      public content::WebContentsObserver {
 public:
  // Interface for observing events on AsyncCheckTracker.
  class Observer : public base::CheckedObserver {
   public:
    // Called when a SB check is completed by AsyncCheckTracker. This is not
    // called if the check was not handled by AsyncCheckTracker (i.e. the check
    // is completed before the response body is processed, which is the majority
    // of cases).
    virtual void OnAsyncSafeBrowsingCheckCompleted() {}
    // Notify the observers to unsubscribe before AsyncCheckTracker is
    // destructed.
    virtual void OnAsyncSafeBrowsingCheckTrackerDestructed() {}
  };

  // Returns true if the main frame load is pending (i.e. the navigation has not
  // yet committed). Note that a main frame hit may not be pending, eg. 1)
  // client side detection happens after the load is committed, or 2) async Safe
  // Browsing check is enabled.
  // Caveat: This class only tracks committed navigation ids for a
  // certain period, so this function may not return the correct result if the
  // navigation associated with the `resource` is too old.
  static bool IsMainPageResourceLoadPending(
      const security_interstitials::UnsafeResource& resource);

  static bool IsMainPageLoadPending(
      const security_interstitials::UnsafeResourceLocator& rfh_locator,
      const std::optional<int64_t>& navigation_id,
      safe_browsing::SBThreatType threat_type,
      safe_browsing::ThreatSource threat_source);

  // Returns true if the primary main-frame navigation associated with
  // `resource` has committed and has since been superseded by a subsequent
  // non-error primary main-frame navigation.
  static bool IsMainPageResourceNavigationSuperseded(
      const security_interstitials::UnsafeResource& resource);

  static bool IsMainPageNavigationSuperseded(
      const security_interstitials::UnsafeResourceLocator& rfh_locator,
      const std::optional<int64_t>& navigation_id);

  // Returns the timestamp when the navigation associated with `resource` is
  // committed. Returns nullopt if the navigation has not committed.
  // Caveat: This class only tracks committed navigation ids for a
  // certain period, so this function may not return the correct result if the
  // navigation associated with the `resource` is too old.
  static std::optional<base::TimeTicks> GetBlockedPageCommittedTimestamp(
      const security_interstitials::UnsafeResource& resource);

  AsyncCheckTracker(const AsyncCheckTracker&) = delete;
  AsyncCheckTracker& operator=(const AsyncCheckTracker&) = delete;

  ~AsyncCheckTracker() override;

  // Takes ownership of `checker`.
  void TransferUrlChecker(std::unique_ptr<UrlCheckerHolder> checker);

  // Called by `UrlCheckerHolder` or `BrowserURLLoaderThrottle`, when the check
  // completes.
  void PendingCheckerCompleted(int64_t navigation_id,
                               UrlCheckerHolder::OnCompleteCheckResult result);

  // Returns whether navigation is pending.
  bool IsNavigationPending(int64_t navigation_id);

  // Returns true if `navigation_id` committed in the primary main frame and
  // has since been superseded by a subsequent non-error primary main-frame
  // navigation.
  bool IsNavigationSuperseded(int64_t navigation_id) const;

  // Returns the time when the navigation is committed. Returns nullopt if the
  // navigation has not yet committed.
  std::optional<base::TimeTicks> GetNavigationCommittedTimestamp(
      int64_t navigation_id);

  // content::WebContentsObserver methods:
  void DidFinishNavigation(content::NavigationHandle* handle) override;

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  size_t PendingCheckersSizeForTesting();

  void SetNavigationTimestampsSizeThresholdForTesting(size_t threshold);

  // Sets `callback` to be invoked the next time `TransferUrlChecker()` stores a
  // checker. `callback` may be null to clear a previously registered callback.
  void SetOnCheckerTransferredForTesting(base::OnceClosure callback);

  base::WeakPtr<AsyncCheckTracker> GetWeakPtr();

 private:
  friend class content::WebContentsUserData<AsyncCheckTracker>;
  friend class SBBrowserUrlLoaderThrottleTestBase;
  friend class AsyncCheckTrackerTest;
  friend class SafeBrowsingBlockingPageTestHelper;

  AsyncCheckTracker(content::WebContents* web_contents,
                    scoped_refptr<BaseUIManager> ui_manager);

  // Deletes the pending checker in `pending_checkers_` that is keyed by
  // `navigation_id`. Does nothing if `navigation_id` is not found.
  void MaybeDeleteChecker(int64_t navigation_id);

  // Deletes pending checkers belonging to committed primary main-frame
  // navigations (`retained_committed_checkers_`,
  // `last_committed_navigation_id_`, and optionally `extra_navigation_id`),
  // leaving checkers for uncommitted navigations intact.
  void DeleteCommittedPrimaryMainFrameCheckers(
      std::optional<int64_t> extra_navigation_id);

  // Deletes expired timestamps to avoid `committed_navigation_timestamps_`
  // getting too large.
  void DeleteExpiredNavigationTimestamps();

  // Displays an interstitial if there is unsafe resource associated with
  // `redirect_chain` and `navigation_id`.
  void MaybeDisplayBlockingPage(const std::vector<GURL>& redirect_chain,
                                int64_t navigation_id);

  // Displays an interstitial on `resource`.
  void DisplayBlockingPage(security_interstitials::UnsafeResource resource);

  // Sets callback to be used once all checkers are completed. Used only for
  // tests.
  void SetOnAllCheckersCompletedForTesting(base::OnceClosure callback);

  // May call |on_all_checkers_completed_callback_for_testing_| if there are no
  // |pending_checkers_| remaining.
  void MaybeCallOnAllCheckersCompletedCallback();

  struct CommittedNavigationInfo {
    base::TimeTicks timestamp;
    bool is_primary_main_frame = false;
  };

  // Used to display a warning.
  scoped_refptr<BaseUIManager> ui_manager_;

  // Maximum number of superseded committed primary main-frame checkers retained
  // across renderer-initiated, same-origin cross-document navigations. Keeping
  // the cap small bounds memory and UI-thread flat container work while
  // ensuring a same-origin navigation loop cannot evict the earliest flagged
  // landing page.
  static constexpr size_t kMaxRetainedCommittedCheckers = 16;

  // Pending Safe Browsing checkers for the currently committed page, retained
  // superseded same-origin pages, and any in-flight navigations, keyed by the
  // navigation_id.
  base::flat_map<int64_t, std::unique_ptr<UrlCheckerHolder>> pending_checkers_;

  // Navigation IDs currently in `pending_checkers_` from previously committed
  // (now superseded) primary main-frame navigations retained across
  // renderer-initiated, same-origin cross-document navigations. Disjoint from
  // `last_committed_navigation_id_`.
  base::flat_set<int64_t> retained_committed_checkers_;

  // Navigation IDs for which a post-commit interstitial should be shown after
  // `DidFinishNavigation()` commits. Can be empty when no deferred
  // interstitials are pending. Entries are removed once the interstitial is
  // triggered or the navigation finishes.
  base::flat_set<int64_t> show_interstitial_after_finish_navigation_per_id_;

  // Navigation ID of the most recently committed cross-document primary main
  // frame navigation. `std::nullopt` until the first such navigation commits.
  // Used to manage the previous page's pending checker when a new primary main
  // frame navigation commits without discarding checkers for other in-flight
  // navigations.
  std::optional<int64_t> last_committed_navigation_id_;

  // Navigation ID of the most recently committed non-error cross-document
  // primary main-frame navigation. Unlike `last_committed_navigation_id_`, this
  // is not overwritten when a post-commit error page commits so fallback
  // reports for the blocked page are not treated as superseded.
  std::optional<int64_t> last_committed_non_error_navigation_id_;

  // Origin of the most recently committed non-error primary main-frame
  // document, or an opaque origin otherwise.
  url::Origin last_committed_origin_;

  // Time and frame scope when a navigation is committed, keyed by the
  // navigation_id. Whether a navigation id is in the map can be used to
  // determine if a navigation has committed. The time when the navigation has
  // committed is used for logging metrics.
  base::flat_map<int64_t, CommittedNavigationInfo>
      committed_navigation_timestamps_;

  // The threshold that will trigger a cleanup on
  // `committed_navigation_timestamps_`. Overridden in tests.
  size_t navigation_timestamps_size_threshold_;

  // A list of observers that are interested in events from this class.
  base::ObserverList<Observer> observers_;

  // Callback that is called once all checkers are completed. Used only for
  // tests.
  base::OnceClosure on_all_checkers_completed_callback_for_testing_;

  // Callback invoked once the next time `TransferUrlChecker()` stores a
  // checker. Null in production and when unset in tests.
  base::OnceClosure on_checker_transferred_callback_for_testing_;

  base::WeakPtrFactory<AsyncCheckTracker> weak_factory_{this};

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

}  // namespace safe_browsing

#endif  // COMPONENTS_SAFE_BROWSING_CONTENT_BROWSER_URL_CHECKER_ASYNC_CHECK_TRACKER_H_
