// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/safe_browsing/content/browser/url_checker/async_check_tracker.h"

#include <memory>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "components/safe_browsing/content/browser/interstitials/base_ui_manager.h"
#include "components/safe_browsing/content/browser/url_checker/url_checker_holder.h"
#include "components/safe_browsing/core/browser/db/sb_protocol_manager_util.h"
#include "components/safe_browsing/core/browser/url_checker/safe_browsing_url_checker_impl.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/security_interstitials/core/unsafe_resource.h"
#include "components/security_interstitials/core/unsafe_resource_locator.h"
#include "content/public/test/mock_navigation_handle.h"
#include "content/public/test/test_renderer_host.h"

using security_interstitials::UnsafeResourceLocator;

namespace safe_browsing {

namespace {

using security_interstitials::UnsafeResource;

class MockUIManager : public BaseUIManager {
 public:
  MockUIManager() : BaseUIManager() {}

  MockUIManager(const MockUIManager&) = delete;
  MockUIManager& operator=(const MockUIManager&) = delete;

  void DisplayBlockingPage(const UnsafeResource& resource) override {
    display_blocking_page_called_times_++;
    displayed_resource_ = resource;
  }

  int DisplayBlockingPageCalledTimes() {
    return display_blocking_page_called_times_;
  }

  UnsafeResource GetDisplayedResource() { return displayed_resource_; }

 protected:
  ~MockUIManager() override = default;

 private:
  int display_blocking_page_called_times_ = 0;
  UnsafeResource displayed_resource_;
};

constexpr int kLocalNavigationTimestampsSizeThreshold = 5;

}  // namespace

class AsyncCheckTrackerTest : public content::RenderViewHostTestHarness {
 protected:
  AsyncCheckTrackerTest()
      : RenderViewHostTestHarness(
            content::BrowserTaskEnvironment::REAL_IO_THREAD,
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();

    url_ = GURL("https://example.com/");
    EXPECT_CALL(mock_web_contents_getter_, Run())
        .WillRepeatedly(testing::Return(nullptr));
    ui_manager_ = base::MakeRefCounted<MockUIManager>();
    tracker_ = AsyncCheckTracker::GetOrCreateForWebContents(web_contents(),
                                                            ui_manager_.get());
  }

  void TearDown() override {
    tracker_ = nullptr;
    content::RenderViewHostTestHarness::TearDown();
  }

  void CallDidFinishNavigation(content::MockNavigationHandle& handle,
                               bool has_committed) {
    handle.set_has_committed(has_committed);
    tracker_->DidFinishNavigation(&handle);
    task_environment()->RunUntilIdle();
  }

  void CallPendingCheckerCompleted(int64_t navigation_id,
                                   const GURL& url,
                                   bool proceed,
                                   bool has_post_commit_interstitial_skipped,
                                   bool all_checks_completed) {
    if (!proceed) {
      // This mocks how BaseUIManager caches unsafe resource if
      // load_post_commit_error_page is false.
      UnsafeResource resource;
      resource.url = url;
      resource.threat_type = SBThreatType::SB_THREAT_TYPE_URL_PHISHING;
      resource.navigation_id = navigation_id;
      ui_manager_->AddUnsafeResource(url, resource);
    }
    UrlCheckerHolder::OnCompleteCheckResult result(
        proceed, /*showed_interstitial=*/true,
        has_post_commit_interstitial_skipped,
        SafeBrowsingUrlCheckerImpl::PerformedCheck::kUrlRealTimeCheck,
        all_checks_completed);
    tracker_->PendingCheckerCompleted(navigation_id, result);
    task_environment()->RunUntilIdle();
  }

  void CallTransferUrlChecker(int64_t navigation_id, const GURL& url) {
    auto checker = std::make_unique<UrlCheckerHolder>(
        /*delegate_getter=*/base::NullCallback(), content::FrameTreeNodeId(),
        navigation_id, mock_web_contents_getter_.Get(),
        /*complete_callback=*/base::NullCallback(),
        /*url_real_time_lookup_enabled=*/false,
        /*can_check_db=*/true,
        /*can_check_high_confidence_allowlist=*/true,
        /*url_lookup_service_metric_suffix=*/"",
        /*url_lookup_service=*/nullptr,
        /*hash_realtime_service=*/nullptr,
        /*hash_realtime_selection=*/
        hash_realtime_utils::HashRealTimeSelection::kNone,
        /*is_async_check=*/true,
        /*tab_id=*/SessionID::InvalidValue(),
        /*referring_app_info=*/std::nullopt,
        /*v5_get_hash_protocol_manager=*/nullptr,
        /*prioritize_navigation_callbacks=*/false,
        /*profile_mode_suffix=*/"Regular");
    checker->AddUrlInRedirectChainForTesting(url);
    tracker_->TransferUrlChecker(std::move(checker));
  }

  size_t ShowInterstitialAfterFinishNavigationIdsSize() const {
    return tracker_->show_interstitial_after_finish_navigation_per_id_.size();
  }

  static constexpr size_t MaxRetainedCommittedCheckers() {
    return AsyncCheckTracker::kMaxRetainedCommittedCheckers;
  }

  GURL url_;
  base::MockCallback<base::RepeatingCallback<content::WebContents*()>>
      mock_web_contents_getter_;
  scoped_refptr<MockUIManager> ui_manager_;
  raw_ptr<AsyncCheckTracker> tracker_;
};

TEST_F(AsyncCheckTrackerTest,
       DisplayBlockingPageNotCalled_PendingCheckNotFound) {
  content::MockNavigationHandle handle(url_, main_rfh());
  // This can happen when the complete callback is scheduled before the checker
  // is scheduled to be deleted on the UI thread. Mock this scenario by not
  // calling CallTransferUrlChecker.
  CallPendingCheckerCompleted(handle.GetNavigationId(), url_, /*proceed=*/false,
                              /*has_post_commit_interstitial_skipped=*/true,
                              /*all_checks_completed=*/true);
  CallDidFinishNavigation(handle, /*has_committed=*/true);
  EXPECT_EQ(ui_manager_->DisplayBlockingPageCalledTimes(), 0);
}

TEST_F(AsyncCheckTrackerTest,
       DisplayBlockingPageNotCalled_PendingCheckNotCompleted) {
  content::MockNavigationHandle handle(url_, main_rfh());
  CallTransferUrlChecker(handle.GetNavigationId(), url_);
  CallDidFinishNavigation(handle, /*has_committed=*/true);
  EXPECT_EQ(ui_manager_->DisplayBlockingPageCalledTimes(), 0);
}

TEST_F(AsyncCheckTrackerTest,
       DisplayBlockingPageNotCalled_PendingCheckProceed) {
  base::HistogramTester histograms;
  content::MockNavigationHandle handle(url_, main_rfh());
  CallTransferUrlChecker(handle.GetNavigationId(), url_);
  CallPendingCheckerCompleted(handle.GetNavigationId(), url_, /*proceed=*/true,
                              /*has_post_commit_interstitial_skipped=*/false,
                              /*all_checks_completed=*/true);
  CallDidFinishNavigation(handle, /*has_committed=*/true);
  EXPECT_EQ(ui_manager_->DisplayBlockingPageCalledTimes(), 0);

  histograms.ExpectTotalCount(
      "SafeBrowsing.AsyncCheck.HasPostCommitInterstitialSkipped",
      /*expected_count=*/0);
}

TEST_F(AsyncCheckTrackerTest,
       DisplayBlockingPageNotCalled_PostCommitInterstitialNotSkipped) {
  base::HistogramTester histograms;
  content::MockNavigationHandle handle(url_, main_rfh());
  CallTransferUrlChecker(handle.GetNavigationId(), url_);
  CallPendingCheckerCompleted(handle.GetNavigationId(), url_, /*proceed=*/false,
                              /*has_post_commit_interstitial_skipped=*/false,
                              /*all_checks_completed=*/true);
  CallDidFinishNavigation(handle, /*has_committed=*/true);
  EXPECT_EQ(ui_manager_->DisplayBlockingPageCalledTimes(), 0);

  histograms.ExpectUniqueSample(
      "SafeBrowsing.AsyncCheck.HasPostCommitInterstitialSkipped",
      /*sample=*/false,
      /*expected_bucket_count=*/1);
}

TEST_F(AsyncCheckTrackerTest,
       DisplayBlockingPageNotCalled_NavigationNotCommitted) {
  content::MockNavigationHandle handle(url_, main_rfh());
  CallTransferUrlChecker(handle.GetNavigationId(), url_);
  CallPendingCheckerCompleted(handle.GetNavigationId(), url_, /*proceed=*/false,
                              /*has_post_commit_interstitial_skipped=*/true,
                              /*all_checks_completed=*/true);
  EXPECT_EQ(ShowInterstitialAfterFinishNavigationIdsSize(), 1u);

  CallDidFinishNavigation(handle, /*has_committed=*/false);
  EXPECT_EQ(ShowInterstitialAfterFinishNavigationIdsSize(), 0u);
  EXPECT_EQ(ui_manager_->DisplayBlockingPageCalledTimes(), 0);
}

TEST_F(AsyncCheckTrackerTest, DisplayBlockingPageCalled) {
  base::HistogramTester histograms;
  content::MockNavigationHandle handle(url_, main_rfh());
  CallTransferUrlChecker(handle.GetNavigationId(), url_);
  CallPendingCheckerCompleted(handle.GetNavigationId(), url_, /*proceed=*/false,
                              /*has_post_commit_interstitial_skipped=*/true,
                              /*all_checks_completed=*/true);
  CallDidFinishNavigation(handle, /*has_committed=*/true);
  EXPECT_EQ(ui_manager_->DisplayBlockingPageCalledTimes(), 1);
  UnsafeResource resource = ui_manager_->GetDisplayedResource();
  EXPECT_EQ(resource.threat_type, SBThreatType::SB_THREAT_TYPE_URL_PHISHING);
  EXPECT_EQ(resource.url, url_);
  EXPECT_EQ(resource.rfh_locator.render_process_id,
            main_rfh()->GetGlobalId().child_id.value());
  EXPECT_EQ(resource.rfh_locator.render_frame_token,
            main_rfh()->GetFrameToken().value());

  histograms.ExpectUniqueSample(
      "SafeBrowsing.AsyncCheck.HasPostCommitInterstitialSkipped",
      /*sample=*/true,
      /*expected_bucket_count=*/1);
}

TEST_F(AsyncCheckTrackerTest,
       DisplayBlockingPageCalled_DidFinishNavigationCalledFirst) {
  content::MockNavigationHandle handle(url_, main_rfh());
  CallTransferUrlChecker(handle.GetNavigationId(), url_);
  CallDidFinishNavigation(handle, /*has_committed=*/true);
  // Usually has_post_commit_interstitial_skipped is false if
  // DidFinishNavigation is already called. It can be true if
  // DidFinishNavigation happens to be called between when
  // PendingCheckerCompleted is scheduled and when it is run.
  CallPendingCheckerCompleted(handle.GetNavigationId(), url_, /*proceed=*/false,
                              /*has_post_commit_interstitial_skipped=*/true,
                              /*all_checks_completed=*/true);
  EXPECT_EQ(ui_manager_->DisplayBlockingPageCalledTimes(), 1);
  UnsafeResource resource = ui_manager_->GetDisplayedResource();
  EXPECT_EQ(resource.threat_type, SBThreatType::SB_THREAT_TYPE_URL_PHISHING);
  EXPECT_EQ(resource.url, url_);
  EXPECT_EQ(resource.rfh_locator.render_process_id,
            main_rfh()->GetGlobalId().child_id.value());
  EXPECT_EQ(resource.rfh_locator.render_frame_token,
            main_rfh()->GetFrameToken().value());
}

TEST_F(AsyncCheckTrackerTest,
       DisplayBlockingPageCalled_QueuedNavigationCompletedBeforeEarlierCommit) {
  const GURL url_1("https://example1.com/");
  const GURL url_2("https://example2.com/");
  content::MockNavigationHandle handle_1(url_1, main_rfh());
  content::MockNavigationHandle handle_2(url_2, main_rfh());
  CallTransferUrlChecker(handle_1.GetNavigationId(), url_1);
  CallTransferUrlChecker(handle_2.GetNavigationId(), url_2);

  // The newer navigation completes its check while queued behind `handle_1`.
  CallPendingCheckerCompleted(handle_2.GetNavigationId(), url_2,
                              /*proceed=*/false,
                              /*has_post_commit_interstitial_skipped=*/true,
                              /*all_checks_completed=*/true);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 1u);
  EXPECT_EQ(ShowInterstitialAfterFinishNavigationIdsSize(), 1u);

  // Committing `handle_1` retains its pending checker and `handle_2`'s
  // deferred interstitial without showing a blocking page.
  CallDidFinishNavigation(handle_1, /*has_committed=*/true);
  EXPECT_EQ(ui_manager_->DisplayBlockingPageCalledTimes(), 0);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 1u);
  EXPECT_EQ(ShowInterstitialAfterFinishNavigationIdsSize(), 1u);

  // Committing `handle_2` deletes `handle_1`'s still-pending checker and
  // displays `handle_2`'s deferred blocking page.
  CallDidFinishNavigation(handle_2, /*has_committed=*/true);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 0u);
  EXPECT_EQ(ShowInterstitialAfterFinishNavigationIdsSize(), 0u);
  EXPECT_EQ(ui_manager_->DisplayBlockingPageCalledTimes(), 1);
  EXPECT_EQ(ui_manager_->GetDisplayedResource().navigation_id,
            handle_2.GetNavigationId());
  EXPECT_EQ(ui_manager_->GetDisplayedResource().url, url_2);
}

TEST_F(AsyncCheckTrackerTest, IsMainPageLoadPending) {
  base::HistogramTester histograms;
  content::MockNavigationHandle handle(web_contents());
  auto rfh_locator = UnsafeResourceLocator::CreateForFrameTreeNodeId(
      main_rfh()->GetFrameTreeNodeId().value());

  AsyncCheckTracker* tracker =
      AsyncCheckTracker::FromWebContents(web_contents());
  EXPECT_TRUE(AsyncCheckTracker::IsMainPageLoadPending(
      rfh_locator, handle.GetNavigationId(),
      SBThreatType::SB_THREAT_TYPE_URL_PHISHING,
      safe_browsing::ThreatSource::UNKNOWN));

  tracker->DidFinishNavigation(&handle);
  // The navigation is not committed.
  EXPECT_TRUE(AsyncCheckTracker::IsMainPageLoadPending(
      rfh_locator, handle.GetNavigationId(),
      SBThreatType::SB_THREAT_TYPE_URL_PHISHING,
      safe_browsing::ThreatSource::UNKNOWN));
  histograms.ExpectUniqueSample(
      "SafeBrowsing.AsyncCheck.CommittedNavigationIdsSize",
      /*sample=*/0,
      /*expected_count=*/1);

  handle.set_has_committed(true);
  tracker->DidFinishNavigation(&handle);
  EXPECT_FALSE(AsyncCheckTracker::IsMainPageLoadPending(
      rfh_locator, handle.GetNavigationId(),
      SBThreatType::SB_THREAT_TYPE_URL_PHISHING,
      safe_browsing::ThreatSource::UNKNOWN));
  histograms.ExpectBucketCount(
      "SafeBrowsing.AsyncCheck.CommittedNavigationIdsSize",
      /*sample=*/1,
      /*expected_count=*/1);
}

TEST_F(AsyncCheckTrackerTest, IsMainPageLoadPending_NoNavigationId) {
  content::MockNavigationHandle handle(web_contents());
  auto rfh_locator = UnsafeResourceLocator::CreateForFrameTreeNodeId(
      main_rfh()->GetFrameTreeNodeId().value());
  EXPECT_TRUE(AsyncCheckTracker::IsMainPageLoadPending(
      rfh_locator, /*navigation_id=*/std::nullopt,
      SBThreatType::SB_THREAT_TYPE_URL_PHISHING,
      safe_browsing::ThreatSource::UNKNOWN));

  // If there is no navigation id associated with the resource, whether the
  // main page load is pending is determined by
  // UnsafeResource::IsMainPageLoadPendingWithSyncCheck.
  EXPECT_FALSE(AsyncCheckTracker::IsMainPageLoadPending(
      rfh_locator,
      /*navigation_id=*/std::nullopt,
      SBThreatType::SB_THREAT_TYPE_URL_CLIENT_SIDE_PHISHING,
      safe_browsing::ThreatSource::UNKNOWN));
}

TEST_F(AsyncCheckTrackerTest, IsMainPageLoadPending_GlicThreatSource) {
  content::MockNavigationHandle handle(web_contents());
  auto rfh_locator = UnsafeResourceLocator::CreateForFrameTreeNodeId(
      main_rfh()->GetFrameTreeNodeId().value());
  EXPECT_TRUE(AsyncCheckTracker::IsMainPageLoadPending(
      rfh_locator, /*navigation_id=*/std::nullopt,
      SBThreatType::SB_THREAT_TYPE_URL_PHISHING,
      safe_browsing::ThreatSource::UNKNOWN));

  // If the threat source is Glic, then the page has already loaded because
  // this API is only triggered after main frame navigation is committed.
  EXPECT_FALSE(AsyncCheckTracker::IsMainPageLoadPending(
      rfh_locator,
      /*navigation_id=*/std::nullopt, SBThreatType::SB_THREAT_TYPE_URL_PHISHING,
      safe_browsing::ThreatSource::GLIC_COUNTER_ABUSE));
}

TEST_F(AsyncCheckTrackerTest, IsMainPageLoadPending_BillingThreatType) {
  auto rfh_locator = UnsafeResourceLocator::CreateForFrameTreeNodeId(
      main_rfh()->GetFrameTreeNodeId().value());
  // Billing verdicts from blocklist checks are performed during navigation, so
  // the main page load is pending.
  EXPECT_TRUE(AsyncCheckTracker::IsMainPageLoadPending(
      rfh_locator, /*navigation_id=*/std::nullopt,
      SBThreatType::SB_THREAT_TYPE_BILLING,
      safe_browsing::ThreatSource::UNKNOWN));
  EXPECT_TRUE(AsyncCheckTracker::IsMainPageLoadPending(
      rfh_locator, /*navigation_id=*/std::nullopt,
      SBThreatType::SB_THREAT_TYPE_BILLING,
      safe_browsing::ThreatSource::LOCAL_PVER4));
  EXPECT_TRUE(AsyncCheckTracker::IsMainPageLoadPending(
      rfh_locator, /*navigation_id=*/std::nullopt,
      SBThreatType::SB_THREAT_TYPE_BILLING,
      safe_browsing::ThreatSource::URL_REAL_TIME_CHECK));

  // Billing verdicts from client-side detection (CLAMS) happen after the page
  // has finished loading, so the main page load is not pending.
  EXPECT_FALSE(AsyncCheckTracker::IsMainPageLoadPending(
      rfh_locator, /*navigation_id=*/std::nullopt,
      SBThreatType::SB_THREAT_TYPE_BILLING,
      safe_browsing::ThreatSource::CLIENT_SIDE_DETECTION));
}

TEST_F(AsyncCheckTrackerTest,
       IsMainPageLoadPending_DeleteExpiredNavigationTimestamps) {
  tracker_->SetNavigationTimestampsSizeThresholdForTesting(
      kLocalNavigationTimestampsSizeThreshold);
  auto rfh_locator = UnsafeResourceLocator::CreateForFrameTreeNodeId(
      main_rfh()->GetFrameTreeNodeId().value());

  std::vector<int64_t> old_navigation_ids;
  for (int i = 0; i < kLocalNavigationTimestampsSizeThreshold; i++) {
    content::MockNavigationHandle handle(url_, main_rfh());
    old_navigation_ids.push_back(handle.GetNavigationId());
    CallDidFinishNavigation(handle, /*has_committed=*/true);
  }
  for (int64_t id : old_navigation_ids) {
    EXPECT_FALSE(AsyncCheckTracker::IsMainPageLoadPending(
        rfh_locator, id, SBThreatType::SB_THREAT_TYPE_URL_PHISHING,
        safe_browsing::ThreatSource::UNKNOWN));
  }

  task_environment()->FastForwardBy(base::Seconds(180));
  content::MockNavigationHandle recent_handle1(url_, main_rfh());
  CallDidFinishNavigation(recent_handle1, /*has_committed=*/true);
  for (int64_t id : old_navigation_ids) {
    EXPECT_FALSE(AsyncCheckTracker::IsMainPageLoadPending(
        rfh_locator, id, SBThreatType::SB_THREAT_TYPE_URL_PHISHING,
        safe_browsing::ThreatSource::UNKNOWN));
  }

  task_environment()->FastForwardBy(base::Seconds(1));
  content::MockNavigationHandle recent_handle2(url_, main_rfh());
  CallDidFinishNavigation(recent_handle2, /*has_committed=*/true);
  // The old navigation timestamps have been cleaned up, so the function returns
  // true.
  for (int64_t id : old_navigation_ids) {
    EXPECT_TRUE(AsyncCheckTracker::IsMainPageLoadPending(
        rfh_locator, id, SBThreatType::SB_THREAT_TYPE_URL_PHISHING,
        safe_browsing::ThreatSource::UNKNOWN));
  }

  // The recent timestamps should not be cleaned up.
  EXPECT_FALSE(AsyncCheckTracker::IsMainPageLoadPending(
      rfh_locator, recent_handle1.GetNavigationId(),
      SBThreatType::SB_THREAT_TYPE_URL_PHISHING,
      safe_browsing::ThreatSource::UNKNOWN));
  EXPECT_FALSE(AsyncCheckTracker::IsMainPageLoadPending(
      rfh_locator, recent_handle2.GetNavigationId(),
      SBThreatType::SB_THREAT_TYPE_URL_PHISHING,
      safe_browsing::ThreatSource::UNKNOWN));
}

TEST_F(
    AsyncCheckTrackerTest,
    IsMainPageLoadPending_DeleteExpiredNavigationTimestamps_NotReachingThreshold) {
  tracker_->SetNavigationTimestampsSizeThresholdForTesting(
      kLocalNavigationTimestampsSizeThreshold);
  auto rfh_locator = UnsafeResourceLocator::CreateForFrameTreeNodeId(
      main_rfh()->GetFrameTreeNodeId().value());

  content::MockNavigationHandle handle(url_, main_rfh());
  CallDidFinishNavigation(handle, /*has_committed=*/true);
  EXPECT_FALSE(AsyncCheckTracker::IsMainPageLoadPending(
      rfh_locator, handle.GetNavigationId(),
      SBThreatType::SB_THREAT_TYPE_URL_PHISHING,
      safe_browsing::ThreatSource::UNKNOWN));

  task_environment()->FastForwardBy(base::Seconds(181));
  content::MockNavigationHandle recent_handle(url_, main_rfh());
  CallDidFinishNavigation(recent_handle, /*has_committed=*/true);
  // The timestamp has expired but not cleaned up, because the size of the
  // timestamps has not reached the threshold.
  EXPECT_FALSE(AsyncCheckTracker::IsMainPageLoadPending(
      rfh_locator, handle.GetNavigationId(),
      SBThreatType::SB_THREAT_TYPE_URL_PHISHING,
      safe_browsing::ThreatSource::UNKNOWN));

  for (int i = 0; i < kLocalNavigationTimestampsSizeThreshold - 1; i++) {
    content::MockNavigationHandle new_handle(url_, main_rfh());
    CallDidFinishNavigation(new_handle, /*has_committed=*/true);
  }
  // The size of the timestamps has reached the threshold, so the old timestamp
  // is cleaned up.
  EXPECT_TRUE(AsyncCheckTracker::IsMainPageLoadPending(
      rfh_locator, handle.GetNavigationId(),
      SBThreatType::SB_THREAT_TYPE_URL_PHISHING,
      safe_browsing::ThreatSource::UNKNOWN));
}

TEST_F(AsyncCheckTrackerTest, GetBlockedPageCommittedTimestamp) {
  content::MockNavigationHandle handle(web_contents());
  UnsafeResource resource;
  resource.threat_type = SBThreatType::SB_THREAT_TYPE_URL_PHISHING;
  resource.rfh_locator = UnsafeResourceLocator::CreateForFrameTreeNodeId(
      main_rfh()->GetFrameTreeNodeId().value());
  resource.navigation_id = handle.GetNavigationId();

  AsyncCheckTracker* tracker =
      AsyncCheckTracker::FromWebContents(web_contents());
  EXPECT_FALSE(AsyncCheckTracker::GetBlockedPageCommittedTimestamp(resource)
                   .has_value());

  tracker->DidFinishNavigation(&handle);
  // The navigation is not committed.
  EXPECT_FALSE(AsyncCheckTracker::GetBlockedPageCommittedTimestamp(resource)
                   .has_value());

  handle.set_has_committed(true);
  tracker->DidFinishNavigation(&handle);
  EXPECT_TRUE(AsyncCheckTracker::GetBlockedPageCommittedTimestamp(resource)
                  .has_value());
}

TEST_F(AsyncCheckTrackerTest,
       PendingCheckersManagement_TransferWithSameNavigationId) {
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 0u);
  CallTransferUrlChecker(/*navigation_id=*/1, url_);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 1u);
  CallTransferUrlChecker(/*navigation_id=*/2, url_);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 2u);
  // Transfer a checker with the same navigation id. This scenario can be
  // triggered by HTTP client hints.
  CallTransferUrlChecker(/*navigation_id=*/2, url_);
  // The previous checker should be deleted. The deletion should happen on the
  // UI thread.
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 2u);
}

TEST_F(
    AsyncCheckTrackerTest,
    PendingCheckersManagement_DeleteUncommittedCheckersOnDidFinishNavigation) {
  base::HistogramTester histograms;
  content::MockNavigationHandle handle_1(url_, main_rfh());
  content::MockNavigationHandle handle_2(url_, main_rfh());
  content::MockNavigationHandle handle_3(url_, main_rfh());
  CallTransferUrlChecker(handle_1.GetNavigationId(), url_);
  histograms.ExpectUniqueSample("SafeBrowsing.AsyncCheck.PendingCheckersSize",
                                /*sample=*/1,
                                /*expected_count=*/1);
  CallTransferUrlChecker(handle_2.GetNavigationId(), url_);
  histograms.ExpectBucketCount("SafeBrowsing.AsyncCheck.PendingCheckersSize",
                               /*sample=*/2,
                               /*expected_count=*/1);
  CallTransferUrlChecker(handle_3.GetNavigationId(), url_);
  histograms.ExpectBucketCount("SafeBrowsing.AsyncCheck.PendingCheckersSize",
                               /*sample=*/3,
                               /*expected_count=*/1);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 3u);

  // Uncommitted navigations delete their own checkers immediately.
  CallDidFinishNavigation(handle_1, /*has_committed=*/false);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 2u);
  CallDidFinishNavigation(handle_2, /*has_committed=*/false);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 1u);

  // Committing `handle_3` retains its checker until it completes.
  CallDidFinishNavigation(handle_3, /*has_committed=*/true);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 1u);

  CallPendingCheckerCompleted(handle_3.GetNavigationId(), url_,
                              /*proceed=*/false,
                              /*has_post_commit_interstitial_skipped=*/true,
                              /*all_checks_completed=*/true);
  // The remaining checker is deleted because proceed is false.
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 0u);
}

TEST_F(AsyncCheckTrackerTest,
       PendingCheckersManagement_RetainQueuedNavigationAfterEarlierCommit) {
  content::MockNavigationHandle handle_1(url_, main_rfh());
  content::MockNavigationHandle handle_2(url_, main_rfh());
  content::MockNavigationHandle handle_3(url_, main_rfh());
  // Use browser-initiated commits so earlier committed same-origin checkers
  // are deleted rather than retained while verifying queued uncommitted
  // navigations survive earlier commits.
  handle_1.set_is_renderer_initiated(false);
  handle_2.set_is_renderer_initiated(false);
  handle_3.set_is_renderer_initiated(false);
  CallTransferUrlChecker(handle_1.GetNavigationId(), url_);
  CallTransferUrlChecker(handle_2.GetNavigationId(), url_);
  CallTransferUrlChecker(handle_3.GetNavigationId(), url_);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 3u);

  // `handle_1` commits while `handle_2` and `handle_3` are still pending.
  CallDidFinishNavigation(handle_1, /*has_committed=*/true);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 3u);

  // `handle_2` commits, replacing `handle_1` (whose checker gets deleted),
  // while retaining `handle_2` and the still-queued `handle_3`.
  CallDidFinishNavigation(handle_2, /*has_committed=*/true);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 2u);

  // `handle_3` commits, deleting `handle_2`'s checker and keeping `handle_3`.
  CallDidFinishNavigation(handle_3, /*has_committed=*/true);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 1u);

  // Late verdict for `handle_2` is ignored because its checker was deleted.
  CallPendingCheckerCompleted(handle_2.GetNavigationId(), url_,
                              /*proceed=*/false,
                              /*has_post_commit_interstitial_skipped=*/true,
                              /*all_checks_completed=*/true);
  EXPECT_EQ(ui_manager_->DisplayBlockingPageCalledTimes(), 0);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 1u);

  // Verdict for `handle_3` arrives after commit and shows the blocking page.
  CallPendingCheckerCompleted(handle_3.GetNavigationId(), url_,
                              /*proceed=*/false,
                              /*has_post_commit_interstitial_skipped=*/true,
                              /*all_checks_completed=*/true);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 0u);
  EXPECT_EQ(ui_manager_->DisplayBlockingPageCalledTimes(), 1);
  EXPECT_EQ(ui_manager_->GetDisplayedResource().navigation_id,
            handle_3.GetNavigationId());
}

TEST_F(AsyncCheckTrackerTest,
       DidFinishNavigation_NonPrimaryAndSameDocumentDoNotDisruptPrimaryState) {
  const GURL url_1("https://example1.com/");
  const GURL url_2("https://example2.com/");
  const GURL non_primary_url("https://non-primary.example/");
  content::MockNavigationHandle primary_1(url_1, main_rfh());
  content::MockNavigationHandle primary_2(url_2, main_rfh());
  content::MockNavigationHandle non_primary_handle(non_primary_url, main_rfh());
  non_primary_handle.set_is_in_primary_main_frame(false);
  content::MockNavigationHandle same_doc_handle(url_1, main_rfh());
  same_doc_handle.set_is_same_document(true);

  CallTransferUrlChecker(primary_1.GetNavigationId(), url_1);
  CallTransferUrlChecker(primary_2.GetNavigationId(), url_2);
  CallTransferUrlChecker(non_primary_handle.GetNavigationId(), non_primary_url);

  // `primary_1` commits with a pending checker; `primary_2` completes with a
  // deferred interstitial while still pending.
  CallDidFinishNavigation(primary_1, /*has_committed=*/true);
  CallPendingCheckerCompleted(primary_2.GetNavigationId(), url_2,
                              /*proceed=*/false,
                              /*has_post_commit_interstitial_skipped=*/true,
                              /*all_checks_completed=*/true);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 2u);
  EXPECT_EQ(ShowInterstitialAfterFinishNavigationIdsSize(), 1u);

  // Finishing a non-primary-main-frame navigation deletes only its own checker
  // and leaves `primary_1`'s checker and `primary_2`'s deferred interstitial
  // intact.
  CallDidFinishNavigation(non_primary_handle, /*has_committed=*/true);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 1u);
  EXPECT_EQ(ShowInterstitialAfterFinishNavigationIdsSize(), 1u);
  EXPECT_EQ(ui_manager_->DisplayBlockingPageCalledTimes(), 0);

  // A same-document navigation leaves primary state untouched.
  CallDidFinishNavigation(same_doc_handle, /*has_committed=*/true);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 1u);
  EXPECT_EQ(ShowInterstitialAfterFinishNavigationIdsSize(), 1u);
  EXPECT_EQ(ui_manager_->DisplayBlockingPageCalledTimes(), 0);

  // When `primary_2` commits, `primary_1`'s checker is deleted and
  // `primary_2`'s blocking page is displayed.
  CallDidFinishNavigation(primary_2, /*has_committed=*/true);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 0u);
  EXPECT_EQ(ShowInterstitialAfterFinishNavigationIdsSize(), 0u);
  EXPECT_EQ(ui_manager_->DisplayBlockingPageCalledTimes(), 1);
  EXPECT_EQ(ui_manager_->GetDisplayedResource().navigation_id,
            primary_2.GetNavigationId());
  EXPECT_EQ(ui_manager_->GetDisplayedResource().url, url_2);
}

TEST_F(AsyncCheckTrackerTest,
       PendingCheckersManagement_CheckerNotDeletedIfAllChecksCompletedFalse) {
  CallTransferUrlChecker(/*navigation_id=*/1, url_);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 1u);

  CallPendingCheckerCompleted(/*navigation_id=*/1, url_, /*proceed=*/true,
                              /*has_post_commit_interstitial_skipped=*/false,
                              /*all_checks_completed=*/false);
  // If all_checks_completed is false, the checker should be kept alive to
  // receive upcoming result from the checker. This scenario can happen if there
  // are server redirects.
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 1u);

  CallPendingCheckerCompleted(/*navigation_id=*/1, url_, /*proceed=*/true,
                              /*has_post_commit_interstitial_skipped=*/false,
                              /*all_checks_completed=*/true);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 0u);
}

TEST_F(AsyncCheckTrackerTest,
       PendingCheckersManagement_DestructWithPendingCheckers) {
  CallTransferUrlChecker(/*navigation_id=*/1, url_);
  CallTransferUrlChecker(/*navigation_id=*/2, url_);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 2u);

  tracker_ = nullptr;
  DeleteContents();
  // Tracker is deleted together with the WebContents. pending checkers that the
  // tracker currently owns should also be deleted on the UI thread.
}

TEST_F(
    AsyncCheckTrackerTest,
    PendingCheckersManagement_RetainCommittedCheckerOnSameOriginRendererNav) {
  const GURL phishing_url("https://example.com/phishing");
  const GURL innocent_url("https://example.com/innocent");
  content::MockNavigationHandle handle_1(phishing_url, main_rfh());
  handle_1.set_is_renderer_initiated(false);
  content::MockNavigationHandle handle_2(innocent_url, main_rfh());
  handle_2.set_is_renderer_initiated(true);

  CallTransferUrlChecker(handle_1.GetNavigationId(), phishing_url);
  CallDidFinishNavigation(handle_1, /*has_committed=*/true);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 1u);

  CallTransferUrlChecker(handle_2.GetNavigationId(), innocent_url);
  CallDidFinishNavigation(handle_2, /*has_committed=*/true);
  // Both committed same-origin checkers should be retained.
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 2u);

  // Late unsafe verdict for `handle_1` still triggers a blocking page and
  // clears other committed checkers.
  CallPendingCheckerCompleted(handle_1.GetNavigationId(), phishing_url,
                              /*proceed=*/false,
                              /*has_post_commit_interstitial_skipped=*/true,
                              /*all_checks_completed=*/true);
  EXPECT_EQ(ui_manager_->DisplayBlockingPageCalledTimes(), 1);
  EXPECT_EQ(ui_manager_->GetDisplayedResource().url, phishing_url);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 0u);
}

TEST_F(
    AsyncCheckTrackerTest,
    PendingCheckersManagement_RetainCommittedCheckerAcrossMultipleSameOriginHops) {
  const GURL phishing_url("https://example.com/phishing");
  const GURL hop1_url("https://example.com/hop1");
  const GURL hop2_url("https://example.com/hop2");
  content::MockNavigationHandle handle_1(phishing_url, main_rfh());
  handle_1.set_is_renderer_initiated(false);
  content::MockNavigationHandle handle_2(hop1_url, main_rfh());
  handle_2.set_is_renderer_initiated(true);
  content::MockNavigationHandle handle_3(hop2_url, main_rfh());
  handle_3.set_is_renderer_initiated(true);

  CallTransferUrlChecker(handle_1.GetNavigationId(), phishing_url);
  CallDidFinishNavigation(handle_1, /*has_committed=*/true);
  CallDidFinishNavigation(handle_2, /*has_committed=*/true);
  CallDidFinishNavigation(handle_3, /*has_committed=*/true);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 1u);

  CallPendingCheckerCompleted(handle_1.GetNavigationId(), phishing_url,
                              /*proceed=*/false,
                              /*has_post_commit_interstitial_skipped=*/true,
                              /*all_checks_completed=*/true);
  EXPECT_EQ(ui_manager_->DisplayBlockingPageCalledTimes(), 1);
  EXPECT_EQ(ui_manager_->GetDisplayedResource().url, phishing_url);
}

TEST_F(
    AsyncCheckTrackerTest,
    PendingCheckersManagement_DeleteCommittedCheckerOnCrossOriginRendererNav) {
  const GURL phishing_url("https://example.com/phishing");
  const GURL other_origin_url("https://other.example/innocent");
  content::MockNavigationHandle handle_1(phishing_url, main_rfh());
  handle_1.set_is_renderer_initiated(false);
  content::MockNavigationHandle handle_2(other_origin_url, main_rfh());
  handle_2.set_is_renderer_initiated(true);

  CallTransferUrlChecker(handle_1.GetNavigationId(), phishing_url);
  CallDidFinishNavigation(handle_1, /*has_committed=*/true);

  CallTransferUrlChecker(handle_2.GetNavigationId(), other_origin_url);
  CallDidFinishNavigation(handle_2, /*has_committed=*/true);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 1u);

  CallPendingCheckerCompleted(handle_1.GetNavigationId(), phishing_url,
                              /*proceed=*/false,
                              /*has_post_commit_interstitial_skipped=*/true,
                              /*all_checks_completed=*/true);
  EXPECT_EQ(ui_manager_->DisplayBlockingPageCalledTimes(), 0);
}

TEST_F(
    AsyncCheckTrackerTest,
    PendingCheckersManagement_DeleteCommittedCheckerOnBrowserInitiatedSameOriginNav) {
  const GURL phishing_url("https://example.com/phishing");
  const GURL innocent_url("https://example.com/innocent");
  content::MockNavigationHandle handle_1(phishing_url, main_rfh());
  handle_1.set_is_renderer_initiated(false);
  content::MockNavigationHandle handle_2(innocent_url, main_rfh());
  handle_2.set_is_renderer_initiated(false);

  CallTransferUrlChecker(handle_1.GetNavigationId(), phishing_url);
  CallDidFinishNavigation(handle_1, /*has_committed=*/true);

  CallTransferUrlChecker(handle_2.GetNavigationId(), innocent_url);
  CallDidFinishNavigation(handle_2, /*has_committed=*/true);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 1u);

  CallPendingCheckerCompleted(handle_1.GetNavigationId(), phishing_url,
                              /*proceed=*/false,
                              /*has_post_commit_interstitial_skipped=*/true,
                              /*all_checks_completed=*/true);
  EXPECT_EQ(ui_manager_->DisplayBlockingPageCalledTimes(), 0);
}

TEST_F(
    AsyncCheckTrackerTest,
    PendingCheckersManagement_DeleteCommittedCheckerOnErrorPageOrOpaqueOrigin) {
  const GURL phishing_url("https://example.com/phishing");
  const GURL error_url("https://example.com/error");
  content::MockNavigationHandle handle_1(phishing_url, main_rfh());
  handle_1.set_is_renderer_initiated(false);
  content::MockNavigationHandle handle_error(error_url, main_rfh());
  handle_error.set_is_renderer_initiated(true);
  handle_error.set_is_error_page(true);

  CallTransferUrlChecker(handle_1.GetNavigationId(), phishing_url);
  CallDidFinishNavigation(handle_1, /*has_committed=*/true);
  CallDidFinishNavigation(handle_error, /*has_committed=*/true);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 0u);

  // Opaque origins must also not retain prior checkers.
  const GURL opaque_url("about:blank");
  content::MockNavigationHandle handle_2(phishing_url, main_rfh());
  handle_2.set_is_renderer_initiated(false);
  content::MockNavigationHandle handle_opaque(opaque_url, main_rfh());
  handle_opaque.set_is_renderer_initiated(true);

  CallTransferUrlChecker(handle_2.GetNavigationId(), phishing_url);
  CallDidFinishNavigation(handle_2, /*has_committed=*/true);
  CallDidFinishNavigation(handle_opaque, /*has_committed=*/true);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 0u);
}

TEST_F(AsyncCheckTrackerTest,
       PendingCheckersManagement_DeleteCommittedCheckerWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kSafeBrowsingRetainSameOriginAsyncCheck);

  const GURL phishing_url("https://example.com/phishing");
  const GURL innocent_url("https://example.com/innocent");
  content::MockNavigationHandle handle_1(phishing_url, main_rfh());
  handle_1.set_is_renderer_initiated(false);
  content::MockNavigationHandle handle_2(innocent_url, main_rfh());
  handle_2.set_is_renderer_initiated(true);

  CallTransferUrlChecker(handle_1.GetNavigationId(), phishing_url);
  CallDidFinishNavigation(handle_1, /*has_committed=*/true);

  CallTransferUrlChecker(handle_2.GetNavigationId(), innocent_url);
  CallDidFinishNavigation(handle_2, /*has_committed=*/true);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 1u);

  CallPendingCheckerCompleted(handle_1.GetNavigationId(), phishing_url,
                              /*proceed=*/false,
                              /*has_post_commit_interstitial_skipped=*/true,
                              /*all_checks_completed=*/true);
  EXPECT_EQ(ui_manager_->DisplayBlockingPageCalledTimes(), 0);
}

TEST_F(AsyncCheckTrackerTest,
       PendingCheckersManagement_CommittedFailurePreservesUncommittedChecker) {
  const GURL phishing_url("https://example.com/phishing");
  const GURL second_url("https://example.com/second");
  const GURL uncommitted_url("https://other.test/next");
  content::MockNavigationHandle handle_1(phishing_url, main_rfh());
  handle_1.set_is_renderer_initiated(false);
  content::MockNavigationHandle handle_2(second_url, main_rfh());
  handle_2.set_is_renderer_initiated(true);
  content::MockNavigationHandle handle_3(uncommitted_url, main_rfh());
  handle_3.set_is_renderer_initiated(false);

  CallTransferUrlChecker(handle_1.GetNavigationId(), phishing_url);
  CallDidFinishNavigation(handle_1, /*has_committed=*/true);

  CallTransferUrlChecker(handle_2.GetNavigationId(), second_url);
  CallDidFinishNavigation(handle_2, /*has_committed=*/true);

  // A newer navigation reaches WillProcessResponse and transfers its checker
  // before committing.
  CallTransferUrlChecker(handle_3.GetNavigationId(), uncommitted_url);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 3u);

  // Failing the retained committed checker clears committed checkers
  // (`handle_1` and `handle_2`) while preserving the uncommitted checker
  // (`handle_3`).
  CallPendingCheckerCompleted(handle_1.GetNavigationId(), phishing_url,
                              /*proceed=*/false,
                              /*has_post_commit_interstitial_skipped=*/false,
                              /*all_checks_completed=*/true);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 1u);

  // `handle_2` was cleared and no longer triggers a blocking page.
  CallPendingCheckerCompleted(handle_2.GetNavigationId(), second_url,
                              /*proceed=*/false,
                              /*has_post_commit_interstitial_skipped=*/true,
                              /*all_checks_completed=*/true);
  EXPECT_EQ(ui_manager_->DisplayBlockingPageCalledTimes(), 0);

  // If `handle_3` wins the commit race against the post-commit interstitial,
  // its async checker is still present and can show its own interstitial.
  CallDidFinishNavigation(handle_3, /*has_committed=*/true);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 1u);
  CallPendingCheckerCompleted(handle_3.GetNavigationId(), uncommitted_url,
                              /*proceed=*/false,
                              /*has_post_commit_interstitial_skipped=*/true,
                              /*all_checks_completed=*/true);
  EXPECT_EQ(ui_manager_->DisplayBlockingPageCalledTimes(), 1);
  EXPECT_EQ(ui_manager_->GetDisplayedResource().url, uncommitted_url);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 0u);
}

TEST_F(AsyncCheckTrackerTest,
       PendingCheckersManagement_CapRetainedCommittedCheckers) {
  const size_t cap = MaxRetainedCommittedCheckers();
  std::vector<std::unique_ptr<content::MockNavigationHandle>> handles;
  std::vector<GURL> urls;
  handles.reserve(cap + 2);
  urls.reserve(cap + 2);

  for (size_t i = 0; i < cap + 2; ++i) {
    GURL nav_url("https://example.com/hop_" + base::NumberToString(i));
    auto handle =
        std::make_unique<content::MockNavigationHandle>(nav_url, main_rfh());
    handle->set_is_renderer_initiated(i > 0);
    CallTransferUrlChecker(handle->GetNavigationId(), nav_url);
    CallDidFinishNavigation(*handle, /*has_committed=*/true);
    urls.push_back(nav_url);
    handles.push_back(std::move(handle));
  }

  // The earliest `cap` committed checkers plus the currently committed
  // navigation (`cap + 1`) remain; the overflow intermediate checker at index
  // `cap` was dropped once superseded.
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), cap + 1);

  // Overflow intermediate checker is gone.
  CallPendingCheckerCompleted(handles[cap]->GetNavigationId(), urls[cap],
                              /*proceed=*/false,
                              /*has_post_commit_interstitial_skipped=*/true,
                              /*all_checks_completed=*/true);
  EXPECT_EQ(ui_manager_->DisplayBlockingPageCalledTimes(), 0);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), cap + 1);

  // Earliest landing page checker (`handles[0]`) is still retained and shows a
  // blocking page (clearing remaining checkers).
  CallPendingCheckerCompleted(handles[0]->GetNavigationId(), urls[0],
                              /*proceed=*/false,
                              /*has_post_commit_interstitial_skipped=*/true,
                              /*all_checks_completed=*/true);
  EXPECT_EQ(ui_manager_->DisplayBlockingPageCalledTimes(), 1);
  EXPECT_EQ(ui_manager_->GetDisplayedResource().url, urls[0]);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 0u);
}

TEST_F(AsyncCheckTrackerTest, IsNavigationSuperseded) {
  const GURL first_url("https://example.com/first");
  const GURL second_url("https://example.com/second");
  const GURL subframe_url("https://example.com/subframe");
  content::MockNavigationHandle handle_1(first_url, main_rfh());
  content::MockNavigationHandle handle_2(second_url, main_rfh());
  content::MockNavigationHandle handle_subframe(subframe_url, main_rfh());
  handle_subframe.set_is_in_primary_main_frame(false);
  content::MockNavigationHandle handle_error(second_url, main_rfh());
  handle_error.set_is_error_page(true);

  // Uncommitted navigations are not superseded.
  EXPECT_FALSE(tracker_->IsNavigationSuperseded(handle_1.GetNavigationId()));

  // The currently committed primary main-frame navigation is not superseded.
  CallDidFinishNavigation(handle_1, /*has_committed=*/true);
  EXPECT_FALSE(tracker_->IsNavigationSuperseded(handle_1.GetNavigationId()));

  // A committed subframe navigation is not treated as superseded.
  CallDidFinishNavigation(handle_subframe, /*has_committed=*/true);
  EXPECT_FALSE(
      tracker_->IsNavigationSuperseded(handle_subframe.GetNavigationId()));

  // Once a subsequent non-error primary main-frame navigation commits, the
  // earlier primary main-frame navigation becomes superseded.
  CallDidFinishNavigation(handle_2, /*has_committed=*/true);
  EXPECT_TRUE(tracker_->IsNavigationSuperseded(handle_1.GetNavigationId()));
  EXPECT_FALSE(tracker_->IsNavigationSuperseded(handle_2.GetNavigationId()));

  // A post-commit error page does not mark the blocked page (`handle_2`) as
  // superseded, while `handle_1` remains superseded.
  CallDidFinishNavigation(handle_error, /*has_committed=*/true);
  EXPECT_TRUE(tracker_->IsNavigationSuperseded(handle_1.GetNavigationId()));
  EXPECT_FALSE(tracker_->IsNavigationSuperseded(handle_2.GetNavigationId()));
}

class AsyncCheckTrackerTestObserver : public AsyncCheckTracker::Observer {
 public:
  void OnAsyncSafeBrowsingCheckCompleted() override {
    async_check_completed_times_++;
  }
  void OnAsyncSafeBrowsingCheckTrackerDestructed() override {
    tracker_destructed_times_++;
  }
  int AsyncCheckCompletedTimes() { return async_check_completed_times_; }
  int TrackerDestructedTimes() { return tracker_destructed_times_; }

 private:
  int async_check_completed_times_ = 0;
  int tracker_destructed_times_ = 0;
};

class AsyncCheckTrackerObserverTest : public AsyncCheckTrackerTest {
 protected:
  AsyncCheckTrackerTestObserver observer_;
};

TEST_F(AsyncCheckTrackerObserverTest, OnAsyncSafeBrowsingCheckCompleted) {
  tracker_->AddObserver(&observer_);

  CallTransferUrlChecker(/*navigation_id=*/1, url_);
  CallPendingCheckerCompleted(/*navigation_id=*/1, url_, /*proceed=*/true,
                              /*has_post_commit_interstitial_skipped=*/false,
                              /*all_checks_completed=*/false);
  // Observer not notified, because all_checks_completed is false.
  EXPECT_EQ(observer_.AsyncCheckCompletedTimes(), 0);

  CallPendingCheckerCompleted(/*navigation_id=*/1, url_, /*proceed=*/true,
                              /*has_post_commit_interstitial_skipped=*/false,
                              /*all_checks_completed=*/true);
  EXPECT_EQ(observer_.AsyncCheckCompletedTimes(), 1);
  CallTransferUrlChecker(/*navigation_id=*/2, url_);
  CallPendingCheckerCompleted(/*navigation_id=*/2, url_, /*proceed=*/true,
                              /*has_post_commit_interstitial_skipped=*/false,
                              /*all_checks_completed=*/true);
  EXPECT_EQ(observer_.AsyncCheckCompletedTimes(), 2);

  tracker_->RemoveObserver(&observer_);

  CallTransferUrlChecker(/*navigation_id=*/3, url_);
  CallPendingCheckerCompleted(/*navigation_id=*/3, url_, /*proceed=*/true,
                              /*has_post_commit_interstitial_skipped=*/false,
                              /*all_checks_completed=*/true);
  // Observer not notified, because it has removed itself.
  EXPECT_EQ(observer_.AsyncCheckCompletedTimes(), 2);
}

TEST_F(AsyncCheckTrackerObserverTest, AsyncCheckTrackerDeletedWhileObserving) {
  std::unique_ptr<content::WebContents> web_contents = CreateTestWebContents();
  auto* tracker = AsyncCheckTracker::GetOrCreateForWebContents(
      web_contents.get(), ui_manager_.get());
  tracker->AddObserver(&observer_);
  EXPECT_TRUE(observer_.IsInObserverList());

  web_contents.reset();
  // Ensure that the observer is auto removed after the tracker is deleted.
  EXPECT_FALSE(observer_.IsInObserverList());
  EXPECT_EQ(observer_.TrackerDestructedTimes(), 1);
}

TEST_F(AsyncCheckTrackerObserverTest,
       SupersededRetainedCheckerDoesNotNotifyObservers) {
  tracker_->AddObserver(&observer_);

  const GURL first_url("https://example.com/first");
  const GURL second_url("https://example.com/second");
  content::MockNavigationHandle handle_1(first_url, main_rfh());
  handle_1.set_is_renderer_initiated(false);
  content::MockNavigationHandle handle_2(second_url, main_rfh());
  handle_2.set_is_renderer_initiated(true);

  CallTransferUrlChecker(handle_1.GetNavigationId(), first_url);
  CallDidFinishNavigation(handle_1, /*has_committed=*/true);

  CallTransferUrlChecker(handle_2.GetNavigationId(), second_url);
  CallDidFinishNavigation(handle_2, /*has_committed=*/true);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 2u);

  // Completing the superseded retained checker must not fire observers that
  // assume the notification belongs to the currently committed page.
  CallPendingCheckerCompleted(handle_1.GetNavigationId(), first_url,
                              /*proceed=*/true,
                              /*has_post_commit_interstitial_skipped=*/false,
                              /*all_checks_completed=*/true);
  EXPECT_EQ(observer_.AsyncCheckCompletedTimes(), 0);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 1u);

  // Completing the currently committed navigation's checker still notifies
  // observers.
  CallPendingCheckerCompleted(handle_2.GetNavigationId(), second_url,
                              /*proceed=*/true,
                              /*has_post_commit_interstitial_skipped=*/false,
                              /*all_checks_completed=*/true);
  EXPECT_EQ(observer_.AsyncCheckCompletedTimes(), 1);
  EXPECT_EQ(tracker_->PendingCheckersSizeForTesting(), 0u);
}

}  // namespace safe_browsing
