// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/safe_browsing/content/browser/url_checker/async_check_tracker.h"

#include <utility>

#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/metrics/histogram_functions.h"
#include "build/build_config.h"
#include "components/safe_browsing/content/browser/interstitials/base_ui_manager.h"
#include "components/safe_browsing/content/browser/interstitials/content_unsafe_resource_util.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/security_interstitials/core/unsafe_resource_locator.h"
#include "content/public/browser/browser_thread.h"

namespace safe_browsing {

namespace {

using security_interstitials::UnsafeResource;
using security_interstitials::UnsafeResourceLocator;

// The threshold that will trigger a cleanup on
// `committed_navigation_timestamps_`.
constexpr int kNavigationTimestampsSizeThreshold = 10000;

// Navigation timestamps that are older than this interval are considered
// expired and may be cleaned up. This interval must be much larger than the
// life time of UrlCheckerHolder so that IsMainPageLoadPending returns the
// correct result when the check completes.
constexpr base::TimeDelta kNavigationTimestampExpiration = base::Seconds(180);

}  // namespace

WEB_CONTENTS_USER_DATA_KEY_IMPL(AsyncCheckTracker);

// static
bool AsyncCheckTracker::IsMainPageResourceLoadPending(
    const security_interstitials::UnsafeResource& resource) {
  return IsMainPageLoadPending(resource.rfh_locator, resource.navigation_id,
                               resource.threat_type, resource.threat_source);
}

// static
bool AsyncCheckTracker::IsMainPageLoadPending(
    const security_interstitials::UnsafeResourceLocator& rfh_locator,
    const std::optional<int64_t>& navigation_id,
    safe_browsing::SBThreatType threat_type,
    safe_browsing::ThreatSource threat_source) {
  content::WebContents* web_contents =
      unsafe_resource_util::GetWebContentsForLocator(rfh_locator);
  if (web_contents && AsyncCheckTracker::FromWebContents(web_contents) &&
      navigation_id.has_value()) {
    // If async check is enabled, whether the main page load is pending cannot
    // be solely determined by the fields in resource. The page load may or may
    // not be pending, depending on when the async check completes.
    return AsyncCheckTracker::FromWebContents(web_contents)
        ->IsNavigationPending(navigation_id.value());
  }
  return UnsafeResource::IsMainPageLoadPendingWithSyncCheck(threat_type,
                                                            threat_source);
}

// static
bool AsyncCheckTracker::IsMainPageResourceNavigationSuperseded(
    const security_interstitials::UnsafeResource& resource) {
  return IsMainPageNavigationSuperseded(resource.rfh_locator,
                                        resource.navigation_id);
}

// static
bool AsyncCheckTracker::IsMainPageNavigationSuperseded(
    const security_interstitials::UnsafeResourceLocator& rfh_locator,
    const std::optional<int64_t>& navigation_id) {
  content::WebContents* web_contents =
      unsafe_resource_util::GetWebContentsForLocator(rfh_locator);
  if (web_contents && AsyncCheckTracker::FromWebContents(web_contents) &&
      navigation_id.has_value()) {
    return AsyncCheckTracker::FromWebContents(web_contents)
        ->IsNavigationSuperseded(navigation_id.value());
  }
  return false;
}

// static
std::optional<base::TimeTicks>
AsyncCheckTracker::GetBlockedPageCommittedTimestamp(
    const security_interstitials::UnsafeResource& resource) {
  content::WebContents* web_contents =
      unsafe_resource_util::GetWebContentsForResource(resource);
  if (web_contents && AsyncCheckTracker::FromWebContents(web_contents) &&
      resource.navigation_id.has_value()) {
    return AsyncCheckTracker::FromWebContents(web_contents)
        ->GetNavigationCommittedTimestamp(resource.navigation_id.value());
  }
  return std::nullopt;
}

AsyncCheckTracker::AsyncCheckTracker(content::WebContents* web_contents,
                                     scoped_refptr<BaseUIManager> ui_manager)
    : content::WebContentsUserData<AsyncCheckTracker>(*web_contents),
      content::WebContentsObserver(web_contents),
      ui_manager_(std::move(ui_manager)),
      navigation_timestamps_size_threshold_(
          kNavigationTimestampsSizeThreshold) {}

AsyncCheckTracker::~AsyncCheckTracker() {
  retained_committed_checkers_.clear();
  if (!pending_checkers_.empty()) {
    pending_checkers_.clear();
    MaybeCallOnAllCheckersCompletedCallback();
  }
  for (auto& observer : observers_) {
    observer.OnAsyncSafeBrowsingCheckTrackerDestructed();
  }
}

void AsyncCheckTracker::TransferUrlChecker(
    std::unique_ptr<UrlCheckerHolder> checker) {
  std::optional<int64_t> navigation_id = checker->navigation_id();
  CHECK(navigation_id.has_value());
  int64_t id = navigation_id.value();
  DVLOG(1) << __func__ << " : navigation id: " << id;
  // If there is an old checker with the same navigation_id, we should delete
  // the old one since the navigation only holds one url_loader and it has
  // decided to delete the old one.
  MaybeDeleteChecker(id);
  pending_checkers_[id] = std::move(checker);
  pending_checkers_[id]->SwapCompleteCallback(base::BindRepeating(
      &AsyncCheckTracker::PendingCheckerCompleted, GetWeakPtr(), id));
  base::UmaHistogramCounts10000("SafeBrowsing.AsyncCheck.PendingCheckersSize",
                                pending_checkers_.size());
  if (on_checker_transferred_callback_for_testing_) {
    std::move(on_checker_transferred_callback_for_testing_).Run();
  }
}

void AsyncCheckTracker::PendingCheckerCompleted(
    int64_t navigation_id,
    UrlCheckerHolder::OnCompleteCheckResult result) {
  DVLOG(1) << __func__ << " : navigation id: " << navigation_id
           << " proceed: " << result.proceed
           << " has_post_commit_interstitial_skipped: "
           << result.has_post_commit_interstitial_skipped;
  if (!pending_checkers_.contains(navigation_id)) {
    return;
  }
  const bool is_superseded_committed_checker =
      retained_committed_checkers_.contains(navigation_id);
  const bool is_committed_primary_main_frame_check_failed =
      !result.proceed &&
      (is_superseded_committed_checker ||
       (last_committed_navigation_id_.has_value() &&
        navigation_id == last_committed_navigation_id_.value()));
  if (!result.proceed) {
    base::UmaHistogramBoolean(
        "SafeBrowsing.AsyncCheck.HasPostCommitInterstitialSkipped",
        result.has_post_commit_interstitial_skipped);
  }
  if (result.has_post_commit_interstitial_skipped) {
    CHECK(!result.proceed);
    if (IsNavigationPending(navigation_id)) {
      show_interstitial_after_finish_navigation_per_id_.insert(navigation_id);
    } else {
      // If the navigation has already finished, show a warning immediately.
      MaybeDisplayBlockingPage(
          pending_checkers_[navigation_id]->GetRedirectChain(), navigation_id);
    }
  }
  if (is_committed_primary_main_frame_check_failed) {
    // A committed primary main-frame check failed and is triggering a
    // post-commit interstitial. Clear committed primary main-frame checkers so
    // concurrent retained checks do not race into DisplayBlockingPage(), while
    // preserving uncommitted checkers for newer in-flight navigations that
    // might win the commit race.
    DeleteCommittedPrimaryMainFrameCheckers(navigation_id);
  } else if (!result.proceed || result.all_checks_completed) {
    // No need to keep the checker around if proceed is false. We
    // cannot delete the checker if all_checks_completed is false and
    // proceed is true, because PendingCheckerCompleted may be called multiple
    // times during server redirects.
    MaybeDeleteChecker(navigation_id);
  }
  if (result.all_checks_completed && !is_superseded_committed_checker) {
    for (auto& observer : observers_) {
      observer.OnAsyncSafeBrowsingCheckCompleted();
    }
  }
}

bool AsyncCheckTracker::IsNavigationPending(int64_t navigation_id) {
  return !committed_navigation_timestamps_.contains(navigation_id);
}

bool AsyncCheckTracker::IsNavigationSuperseded(int64_t navigation_id) const {
  auto it = committed_navigation_timestamps_.find(navigation_id);
  if (it == committed_navigation_timestamps_.end() ||
      !it->second.is_primary_main_frame) {
    return false;
  }
  return last_committed_non_error_navigation_id_.has_value() &&
         last_committed_non_error_navigation_id_.value() != navigation_id;
}

std::optional<base::TimeTicks>
AsyncCheckTracker::GetNavigationCommittedTimestamp(int64_t navigation_id) {
  auto it = committed_navigation_timestamps_.find(navigation_id);
  if (it == committed_navigation_timestamps_.end()) {
    return std::nullopt;
  }
  return it->second.timestamp;
}

void AsyncCheckTracker::DidFinishNavigation(content::NavigationHandle* handle) {
  int64_t navigation_id = handle->GetNavigationId();
  if (handle->HasCommitted() && !handle->IsSameDocument()) {
    // Do not filter out non primary main frame navigation because
    // `IsNavigationPending` may be called for these navigation. For example,
    // an async check is performed on the current WebContents (so
    // AsyncCheckTracker is created) and then a prerendered navigation starts
    // on the same WebContents.
    committed_navigation_timestamps_[navigation_id] = {
        base::TimeTicks::Now(), handle->IsInPrimaryMainFrame()};
    if (committed_navigation_timestamps_.size() >
        navigation_timestamps_size_threshold_) {
      content::GetUIThreadTaskRunner({})->PostTask(
          FROM_HERE,
          base::BindOnce(&AsyncCheckTracker::DeleteExpiredNavigationTimestamps,
                         GetWeakPtr()));
    }
  }
  base::UmaHistogramCounts10000(
      "SafeBrowsing.AsyncCheck.CommittedNavigationIdsSize",
      committed_navigation_timestamps_.size());
  DVLOG(1) << __func__ << " : navigation id: " << navigation_id
           << " url: " << handle->GetURL()
           << " show_interstitial_after_finish_navigation: "
           << show_interstitial_after_finish_navigation_per_id_.contains(
                  navigation_id);

  if (!handle->IsInPrimaryMainFrame() || handle->IsSameDocument() ||
      !handle->HasCommitted()) {
    // Clean up any state for this navigation without disturbing other active or
    // in-flight primary main frame navigations.
    MaybeDeleteChecker(navigation_id);
    show_interstitial_after_finish_navigation_per_id_.erase(navigation_id);
    return;
  }

  const url::Origin new_origin = handle->IsErrorPage()
                                     ? url::Origin()
                                     : url::Origin::Create(handle->GetURL());
  const bool should_retain_committed =
      base::FeatureList::IsEnabled(kSafeBrowsingRetainSameOriginAsyncCheck) &&
      handle->IsRendererInitiated() && !new_origin.opaque() &&
      !last_committed_origin_.opaque() &&
      last_committed_origin_.IsSameOriginWith(new_origin);

  // A new primary main frame page has committed. Either retain the previous
  // page's pending checker (up to `kMaxRetainedCommittedCheckers`, preserving
  // the earliest hops so a same-origin navigation loop cannot evict an initial
  // flagged landing page) when the new commit is a renderer-initiated,
  // same-origin navigation, or delete all committed primary main-frame
  // checkers. Checkers for this navigation and any other in-flight uncommitted
  // navigations remain untouched.
  if (last_committed_navigation_id_.has_value()) {
    CHECK_NE(last_committed_navigation_id_.value(), navigation_id);
  }
  if (should_retain_committed) {
    if (last_committed_navigation_id_.has_value()) {
      int64_t previous_navigation_id = last_committed_navigation_id_.value();
      if (pending_checkers_.contains(previous_navigation_id) &&
          retained_committed_checkers_.size() < kMaxRetainedCommittedCheckers) {
        retained_committed_checkers_.insert(previous_navigation_id);
      } else {
        MaybeDeleteChecker(previous_navigation_id);
      }
    }
  } else {
    DeleteCommittedPrimaryMainFrameCheckers(
        /*extra_navigation_id=*/std::nullopt);
  }
  last_committed_navigation_id_ = navigation_id;
  if (!handle->IsErrorPage()) {
    last_committed_non_error_navigation_id_ = navigation_id;
  }
  last_committed_origin_ = new_origin;

  if (!show_interstitial_after_finish_navigation_per_id_.contains(
          navigation_id)) {
    return;
  }
  // Erase immediately. If the resource is not found, we do not retry because
  // it may have been removed for other reasons.
  show_interstitial_after_finish_navigation_per_id_.erase(navigation_id);

  MaybeDisplayBlockingPage(handle->GetRedirectChain(), navigation_id);
}

void AsyncCheckTracker::MaybeDisplayBlockingPage(
    const std::vector<GURL>& redirect_chain,
    int64_t navigation_id) {
  // Fields in `resource` is filled in by the call to
  // GetSeverestThreatForNavigation.
  UnsafeResource resource;
  ThreatSeverity severity = ui_manager_->GetSeverestThreatForRedirectChain(
      redirect_chain, navigation_id, resource);
  if (severity == std::numeric_limits<ThreatSeverity>::max() ||
      resource.threat_type == SBThreatType::SB_THREAT_TYPE_SAFE) {
    return;
  }
  auto* primary_main_frame = web_contents()->GetPrimaryMainFrame();
  resource.rfh_locator = UnsafeResourceLocator::CreateForRenderFrameToken(
      primary_main_frame->GetGlobalId().child_id.value(),
      primary_main_frame->GetFrameToken().value());
  // The callback has already been run when BaseUIManager attempts to
  // trigger post commit error page, so there is no need to run again.
  resource.callback = base::DoNothing();
  // Post a task instead of calling DisplayBlockingPage directly, because
  // SecurityInterstitialTabHelper also listens to DidFinishNavigation. We
  // need to ensure that the tab helper has updated its state before calling
  // DisplayBlockingPage.
  content::GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE, base::BindOnce(&AsyncCheckTracker::DisplayBlockingPage,
                                GetWeakPtr(), std::move(resource)));
}

void AsyncCheckTracker::DisplayBlockingPage(UnsafeResource resource) {
  // Calling DisplayBlockingPage instead of StartDisplayingBlockingPage,
  // because when we decide that post commit error page should be
  // displayed, we already go through the checks in
  // StartDisplayingBlockingPage.
  ui_manager_->DisplayBlockingPage(resource);
}

void AsyncCheckTracker::MaybeDeleteChecker(int64_t navigation_id) {
  retained_committed_checkers_.erase(navigation_id);
  if (!pending_checkers_.contains(navigation_id)) {
    return;
  }
  pending_checkers_[navigation_id].reset();
  pending_checkers_.erase(navigation_id);
  MaybeCallOnAllCheckersCompletedCallback();
}

void AsyncCheckTracker::DeleteCommittedPrimaryMainFrameCheckers(
    std::optional<int64_t> extra_navigation_id) {
  base::flat_set<int64_t> retained_ids =
      std::exchange(retained_committed_checkers_, {});
  for (int64_t retained_id : retained_ids) {
    MaybeDeleteChecker(retained_id);
  }
  if (last_committed_navigation_id_.has_value()) {
    MaybeDeleteChecker(last_committed_navigation_id_.value());
  }
  if (extra_navigation_id.has_value()) {
    MaybeDeleteChecker(extra_navigation_id.value());
  }
}

void AsyncCheckTracker::DeleteExpiredNavigationTimestamps() {
  base::EraseIf(
      committed_navigation_timestamps_, [&](const auto& id_info_pair) {
        return base::TimeTicks::Now() - id_info_pair.second.timestamp >
               kNavigationTimestampExpiration;
      });
}

void AsyncCheckTracker::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void AsyncCheckTracker::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

size_t AsyncCheckTracker::PendingCheckersSizeForTesting() {
  return pending_checkers_.size();
}

void AsyncCheckTracker::SetNavigationTimestampsSizeThresholdForTesting(
    size_t threshold) {
  navigation_timestamps_size_threshold_ = threshold;
}

void AsyncCheckTracker::SetOnCheckerTransferredForTesting(
    base::OnceClosure callback) {
  on_checker_transferred_callback_for_testing_ = std::move(callback);
}

void AsyncCheckTracker::SetOnAllCheckersCompletedForTesting(
    base::OnceClosure callback) {
  on_all_checkers_completed_callback_for_testing_ = std::move(callback);
}

void AsyncCheckTracker::MaybeCallOnAllCheckersCompletedCallback() {
  if (pending_checkers_.empty() &&
      on_all_checkers_completed_callback_for_testing_) {
    std::move(on_all_checkers_completed_callback_for_testing_).Run();
  }
}

base::WeakPtr<AsyncCheckTracker> AsyncCheckTracker::GetWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

}  // namespace safe_browsing
