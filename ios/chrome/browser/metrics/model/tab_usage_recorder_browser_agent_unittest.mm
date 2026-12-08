// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/metrics/model/tab_usage_recorder_browser_agent.h"

#import <UIKit/UIKit.h>

#import <memory>
#import <tuple>

#import "base/memory/raw_ptr.h"
#import "base/metrics/histogram_samples.h"
#import "base/run_loop.h"
#import "base/scoped_environment_variable_override.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/task_environment.h"
#import "base/timer/elapsed_timer.h"
#import "components/previous_session_info/previous_session_info.h"
#import "components/previous_session_info/previous_session_info_private.h"
#import "components/signin/public/identity_manager/tribool.h"
#import "ios/chrome/app/application_delegate/app_state.h"
#import "ios/chrome/app/application_delegate/fake_startup_information.h"
#import "ios/chrome/app/profile/profile_state.h"
#import "ios/chrome/browser/metrics/model/duo_layout_metrics.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_opener.h"
#import "ios/chrome/browser/shared/ui/util/vertical_bar_util.h"
#import "ios/chrome/browser/signin/model/signin_util.h"
#import "ios/chrome/browser/web_extension/model/extension_service_factory.h"
#import "ios/chrome/browser/web_extension/model/fake_extension_service.h"
#import "ios/testing/scoped_block_swizzler.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

// The number of alive tabs at a renderer termination used by unit test.
const int kAliveTabsCountAtRendererTermination = 2;

// The number of timestamps added to the renderer termination timestamp list
// that are not counted in the RecentlyAliveTabs metric.
const int kExpiredTimesAddedCount = 2;

// URL constants used by TabUsageRecorderBrowserAgentTest.
const char kURL[] = "http://www.chromium.org";
const char kNativeURL[] = "chrome://version";

// Name of the histogram recording the iPhone Duo layout on page loads.
const char kDuoLayoutOnPageLoadHistogram[] = "IOS.Duo.Layout.OnPageLoad";

// Option to InsertFakeWebState() to create the WebState for a tab that is in
// memory or not.
enum WebStateInMemoryOption { NOT_IN_MEMORY = 0, IN_MEMORY };

}  // namespace

class TabUsageRecorderBrowserAgentTest : public PlatformTest {
 protected:
  TabUsageRecorderBrowserAgentTest() {
    TestProfileIOS::Builder test_profile_builder;
    test_profile_builder.AddTestingFactory(
        ExtensionServiceFactory::GetInstance(),
        base::BindOnce(&std::make_unique<FakeExtensionService>));
    profile_ = std::move(test_profile_builder).Build();
    fake_startup_information_ = [[FakeStartupInformation alloc] init];
    fake_startup_information_.appLaunchTimer = base::ElapsedNoSleepTimer();
    app_state_ =
        [[AppState alloc] initWithStartupInformation:fake_startup_information_];
    profile_state_ = [[ProfileState alloc] initWithAppState:app_state_];
    profile_state_.profile = profile_.get();
    scene_state_ = [[SceneState alloc] init];
    scene_state_.profileState = profile_state_;
    browser_ = std::make_unique<TestBrowser>(profile_.get(), scene_state_);
    fake_extension_service_ = static_cast<FakeExtensionService*>(
        ExtensionServiceFactory::GetForProfile(profile_.get()));

    TabUsageRecorderBrowserAgent::CreateForBrowser(browser_.get());
    tab_usage_recorder_ =
        TabUsageRecorderBrowserAgent::FromBrowser(browser_.get());
    tab_usage_recorder_->ResetAll();
  }

  void SetUp() override {
    PlatformTest::SetUp();
    [PreviousSessionInfo sharedInstance].isFirstSessionAfterUpgrade = NO;
    SetFirstSessionAfterDeviceRestoreForTesting(signin::Tribool::kFalse);
  }

  void TearDown() override {
    tab_usage_recorder_->ResetAll();
    ResetDeviceRestoreDataForTesting();
    [PreviousSessionInfo sharedInstance].isFirstSessionAfterUpgrade = NO;
    PlatformTest::TearDown();
  }

  web::FakeWebState* InsertFakeWebState(const char* url,
                                        WebStateInMemoryOption in_memory) {
    auto fake_navigation_manager =
        std::make_unique<web::FakeNavigationManager>();
    web::NavigationItem* item =
        InsertItemToFakeNavigationManager(fake_navigation_manager.get(), url);
    fake_navigation_manager->SetLastCommittedItem(item);

    auto fake_web_state = std::make_unique<web::FakeWebState>();
    fake_web_state->SetNavigationManager(std::move(fake_navigation_manager));
    fake_web_state->SetIsEvicted(in_memory == NOT_IN_MEMORY);
    fake_web_state->SetVisibleURL(GURL(url));

    const int insertion_index =
        browser_->GetWebStateList()->InsertWebState(std::move(fake_web_state));

    return static_cast<web::FakeWebState*>(
        browser_->GetWebStateList()->GetWebStateAt(insertion_index));
  }

  web::NavigationItem* InsertItemToFakeNavigationManager(
      web::FakeNavigationManager* fake_navigation_manager,
      const char* url) {
    fake_navigation_manager->AddItem(GURL(), ui::PAGE_TRANSITION_LINK);
    web::NavigationItem* item = fake_navigation_manager->GetItemAtIndex(
        fake_navigation_manager->GetLastCommittedItemIndex());
    item->SetVirtualURL(GURL(url));
    return item;
  }

  // Returns a `ScopedBlockSwizzler` that swizzles `applicationState` with the
  // given `state`.
  std::unique_ptr<ScopedBlockSwizzler> SwizzleApplicationState(
      UIApplicationState state) {
    return std::make_unique<ScopedBlockSwizzler>([UIApplication class],
                                                 @selector(applicationState), ^{
                                                   return state;
                                                 });
  }

  void AddTimeToDequeInTabUsageRecorder(base::TimeTicks time) {
    tab_usage_recorder_->termination_timestamps_.push_back(time);
  }

  web::WebTaskEnvironment task_environment_{
      web::WebTaskEnvironment::TimeSource::MOCK_TIME};
  std::unique_ptr<TestProfileIOS> profile_;
  AppState* app_state_ = nil;
  ProfileState* profile_state_ = nil;
  SceneState* scene_state_ = nil;
  std::unique_ptr<TestBrowser> browser_;
  base::HistogramTester histogram_tester_;
  FakeStartupInformation* fake_startup_information_ = nil;
  raw_ptr<FakeExtensionService> fake_extension_service_ = nullptr;
  raw_ptr<TabUsageRecorderBrowserAgent> tab_usage_recorder_ = nullptr;
};

TEST_F(TabUsageRecorderBrowserAgentTest, SwitchBetweenInMemoryTabs) {
  web::FakeWebState* mock_tab_a = InsertFakeWebState(kURL, IN_MEMORY);
  web::FakeWebState* mock_tab_b = InsertFakeWebState(kURL, IN_MEMORY);

  tab_usage_recorder_->RecordTabSwitched(mock_tab_a, mock_tab_b);
  histogram_tester_.ExpectUniqueSample(
      tab_usage_recorder::kSelectedTabHistogramName,
      tab_usage_recorder::IN_MEMORY, 1);
}

TEST_F(TabUsageRecorderBrowserAgentTest, SwitchToEvictedTab) {
  web::FakeWebState* mock_tab_a = InsertFakeWebState(kURL, IN_MEMORY);
  web::FakeWebState* mock_tab_b = InsertFakeWebState(kURL, NOT_IN_MEMORY);

  tab_usage_recorder_->RecordTabSwitched(mock_tab_a, mock_tab_b);
  histogram_tester_.ExpectUniqueSample(
      tab_usage_recorder::kSelectedTabHistogramName,
      tab_usage_recorder::EVICTED, 1);
}

TEST_F(TabUsageRecorderBrowserAgentTest, SwitchFromEvictedTab) {
  web::FakeWebState* mock_tab_a = InsertFakeWebState(kURL, NOT_IN_MEMORY);
  web::FakeWebState* mock_tab_b = InsertFakeWebState(kURL, IN_MEMORY);

  tab_usage_recorder_->RecordTabSwitched(mock_tab_a, mock_tab_b);
  histogram_tester_.ExpectUniqueSample(
      tab_usage_recorder::kSelectedTabHistogramName,
      tab_usage_recorder::IN_MEMORY, 1);
}

TEST_F(TabUsageRecorderBrowserAgentTest, SwitchBetweenEvictedTabs) {
  web::FakeWebState* mock_tab_a = InsertFakeWebState(kURL, NOT_IN_MEMORY);
  web::FakeWebState* mock_tab_b = InsertFakeWebState(kURL, NOT_IN_MEMORY);

  tab_usage_recorder_->RecordTabSwitched(mock_tab_a, mock_tab_b);
  histogram_tester_.ExpectUniqueSample(
      tab_usage_recorder::kSelectedTabHistogramName,
      tab_usage_recorder::EVICTED, 1);
}

TEST_F(TabUsageRecorderBrowserAgentTest, CountPageLoadsBeforeEvictedTab) {
  web::FakeWebState* mock_tab_a = InsertFakeWebState(kURL, IN_MEMORY);
  web::FakeWebState* mock_tab_b = InsertFakeWebState(kURL, NOT_IN_MEMORY);

  // Call reload an arbitrary number of times.
  const int kNumReloads = 4;
  for (int i = 0; i < kNumReloads; i++) {
    tab_usage_recorder_->RecordPageLoadStart(mock_tab_a);
  }
  tab_usage_recorder_->RecordTabSwitched(mock_tab_a, mock_tab_b);
  histogram_tester_.ExpectUniqueSample(
      tab_usage_recorder::kPageLoadsBeforeEvictedTabSelected, kNumReloads, 1);
}

// Tests that chrome:// URLs are not counted in page load stats.
TEST_F(TabUsageRecorderBrowserAgentTest, CountNativePageLoadsBeforeEvictedTab) {
  web::FakeWebState* mock_tab_a = InsertFakeWebState(kNativeURL, IN_MEMORY);
  web::FakeWebState* mock_tab_b = InsertFakeWebState(kNativeURL, NOT_IN_MEMORY);

  // Call reload an arbitrary number of times.
  const int kNumReloads = 4;
  for (int i = 0; i < kNumReloads; i++) {
    tab_usage_recorder_->RecordPageLoadStart(mock_tab_a);
  }

  tab_usage_recorder_->RecordTabSwitched(mock_tab_a, mock_tab_b);
  histogram_tester_.ExpectTotalCount(
      tab_usage_recorder::kPageLoadsBeforeEvictedTabSelected, 0);
}

// Tests that page load stats is not updated for an evicted tab that has a
// pending chrome:// URL.
TEST_F(TabUsageRecorderBrowserAgentTest,
       CountPendingNativePageLoadBeforeEvictedTab) {
  web::FakeWebState* old_tab = InsertFakeWebState(kURL, IN_MEMORY);
  web::FakeWebState* new_evicted_tab = InsertFakeWebState(kURL, NOT_IN_MEMORY);

  tab_usage_recorder_->RecordPageLoadStart(old_tab);

  auto* fake_navigation_manager = static_cast<web::FakeNavigationManager*>(
      new_evicted_tab->GetNavigationManager());
  web::NavigationItem* item =
      InsertItemToFakeNavigationManager(fake_navigation_manager, kNativeURL);
  fake_navigation_manager->SetPendingItem(item);
  new_evicted_tab->SetVisibleURL(GURL(kNativeURL));

  tab_usage_recorder_->RecordTabSwitched(old_tab, new_evicted_tab);
  histogram_tester_.ExpectTotalCount(
      tab_usage_recorder::kPageLoadsBeforeEvictedTabSelected, 0);
}

TEST_F(TabUsageRecorderBrowserAgentTest, TestColdStartTabs) {
  web::FakeWebState* mock_tab_a = InsertFakeWebState(kURL, NOT_IN_MEMORY);
  web::FakeWebState* mock_tab_b = InsertFakeWebState(kURL, NOT_IN_MEMORY);
  web::FakeWebState* mock_tab_c = InsertFakeWebState(kURL, NOT_IN_MEMORY);
  // Set A and B as cold-start evicted tabs.  Leave C just evicted.
  std::vector<web::WebState*> cold_start_web_states = {
      mock_tab_a,
      mock_tab_b,
  };
  tab_usage_recorder_->InitialRestoredTabs(mock_tab_a, cold_start_web_states);

  // Switch from A (cold start evicted) to B (cold start evicted).
  tab_usage_recorder_->RecordTabSwitched(mock_tab_a, mock_tab_b);
  // Switch from B (cold start evicted) to C (evicted).
  tab_usage_recorder_->RecordTabSwitched(mock_tab_b, mock_tab_c);
  histogram_tester_.ExpectTotalCount(
      tab_usage_recorder::kSelectedTabHistogramName, 2);
  histogram_tester_.ExpectBucketCount(
      tab_usage_recorder::kSelectedTabHistogramName,
      tab_usage_recorder::EVICTED_DUE_TO_COLD_START, 1);
  histogram_tester_.ExpectBucketCount(
      tab_usage_recorder::kSelectedTabHistogramName,
      tab_usage_recorder::EVICTED, 1);
}

TEST_F(TabUsageRecorderBrowserAgentTest, TestSwitchedModeTabs) {
  web::FakeWebState* mock_tab_a = InsertFakeWebState(kURL, NOT_IN_MEMORY);
  web::FakeWebState* mock_tab_b = InsertFakeWebState(kURL, NOT_IN_MEMORY);
  web::FakeWebState* mock_tab_c = InsertFakeWebState(kURL, NOT_IN_MEMORY);
  tab_usage_recorder_->RecordPrimaryBrowserChange(false);

  // Switch from A (incognito evicted) to B (incognito evicted).
  tab_usage_recorder_->RecordTabSwitched(mock_tab_a, mock_tab_b);
  // Switch from B (incognito evicted) to C (evicted).
  tab_usage_recorder_->RecordTabSwitched(mock_tab_b, mock_tab_c);
  histogram_tester_.ExpectTotalCount(
      tab_usage_recorder::kSelectedTabHistogramName, 2);
  histogram_tester_.ExpectBucketCount(
      tab_usage_recorder::kSelectedTabHistogramName,
      tab_usage_recorder::EVICTED_DUE_TO_INCOGNITO, 0);
  histogram_tester_.ExpectBucketCount(
      tab_usage_recorder::kSelectedTabHistogramName,
      tab_usage_recorder::EVICTED, 2);
}

TEST_F(TabUsageRecorderBrowserAgentTest, TestTimeBetweenRestores) {
  web::FakeWebState* mock_tab_a = InsertFakeWebState(kURL, NOT_IN_MEMORY);
  web::FakeWebState* mock_tab_b = InsertFakeWebState(kURL, NOT_IN_MEMORY);
  tab_usage_recorder_->RecordTabSwitched(mock_tab_a, mock_tab_b);
  // Should record the time since launch until this page load begins.
  tab_usage_recorder_->RecordPageLoadStart(mock_tab_b);
  tab_usage_recorder_->RecordTabSwitched(mock_tab_b, mock_tab_a);
  // Should record the time since previous restore until this restore.
  tab_usage_recorder_->RecordPageLoadStart(mock_tab_a);
  histogram_tester_.ExpectTotalCount(tab_usage_recorder::kTimeBetweenRestores,
                                     2);
}

TEST_F(TabUsageRecorderBrowserAgentTest, TestTimeAfterLastRestore) {
  web::FakeWebState* mock_tab_a = InsertFakeWebState(kURL, NOT_IN_MEMORY);
  web::FakeWebState* mock_tab_b = InsertFakeWebState(kURL, NOT_IN_MEMORY);
  // Should record time since launch until background.
  tab_usage_recorder_->AppDidEnterBackground();
  tab_usage_recorder_->AppWillEnterForeground();
  tab_usage_recorder_->RecordTabSwitched(mock_tab_a, mock_tab_b);
  // Should record nothing.
  tab_usage_recorder_->RecordPageLoadStart(mock_tab_b);
  histogram_tester_.ExpectTotalCount(tab_usage_recorder::kTimeAfterLastRestore,
                                     1);
}

// Verifies that metrics are recorded correctly when a renderer terminates.
TEST_F(TabUsageRecorderBrowserAgentTest, RendererTerminated) {
  web::FakeWebState* mock_tab_a = InsertFakeWebState(kURL, NOT_IN_MEMORY);
  auto app_state_swizzler = SwizzleApplicationState(UIApplicationStateActive);

  // Add some extra WebStates that are not considered evicted so that
  // TabUsageRecorder count kAliveTabsCountAtRendererTermination tabs
  // as alive when mock_tab_a is evicted.
  for (int ii = 0; ii < kAliveTabsCountAtRendererTermination; ++ii) {
    std::ignore = InsertFakeWebState(kURL, IN_MEMORY);
  }

  base::TimeTicks now = base::TimeTicks::Now();

  // Add `kExpiredTimesAddedCount` expired timestamps and one recent timestamp
  // to the termination timestamp list.
  for (int seconds = kExpiredTimesAddedCount; seconds > 0; seconds--) {
    int expired_time_delta =
        tab_usage_recorder::kSecondsBeforeRendererTermination + seconds;
    AddTimeToDequeInTabUsageRecorder(now - base::Seconds(expired_time_delta));
  }
  base::TimeTicks recent_time =
      now -
      base::Seconds(tab_usage_recorder::kSecondsBeforeRendererTermination / 2);
  AddTimeToDequeInTabUsageRecorder(recent_time);

  mock_tab_a->OnRenderProcessGone();

  histogram_tester_.ExpectUniqueSample(
      tab_usage_recorder::kRendererTerminationAliveRenderers,
      kAliveTabsCountAtRendererTermination, 1);
  // Tests that the logged count of recently alive renderers is equal to the
  // live count at termination plus the recent termination and the
  // renderer terminated just now.
  histogram_tester_.ExpectUniqueSample(
      tab_usage_recorder::kRendererTerminationRecentlyAliveRenderers,
      kAliveTabsCountAtRendererTermination + 2, 1);

  // Regression test for crbug.com/935205
  // Terminate the same tab again. Verify that it isn't double-counted.
  mock_tab_a->OnRenderProcessGone();
  histogram_tester_.ExpectUniqueSample(
      tab_usage_recorder::kRendererTerminationAliveRenderers,
      kAliveTabsCountAtRendererTermination, 1);
  histogram_tester_.ExpectUniqueSample(
      tab_usage_recorder::kRendererTerminationRecentlyAliveRenderers,
      kAliveTabsCountAtRendererTermination + 2, 1);
}

// Verifies that metrics are recorded correctly when a renderer terminated tab
// is switched to and reloaded.
TEST_F(TabUsageRecorderBrowserAgentTest, SwitchToRendererTerminatedTab) {
  web::FakeWebState* mock_tab_a = InsertFakeWebState(kURL, IN_MEMORY);
  web::FakeWebState* mock_tab_b = InsertFakeWebState(kURL, NOT_IN_MEMORY);
  auto app_state_swizzler = SwizzleApplicationState(UIApplicationStateActive);

  mock_tab_b->OnRenderProcessGone();
  tab_usage_recorder_->RecordTabSwitched(mock_tab_a, mock_tab_b);

  histogram_tester_.ExpectUniqueSample(
      tab_usage_recorder::kSelectedTabHistogramName,
      tab_usage_recorder::EVICTED_DUE_TO_RENDERER_TERMINATION, 1);
}

// Verifies that Tab.StateAtRendererTermination metric is correctly reported
// when the application is in the foreground.
TEST_F(TabUsageRecorderBrowserAgentTest, StateAtRendererTerminationForeground) {
  web::FakeWebState* mock_tab_a = InsertFakeWebState(kURL, IN_MEMORY);
  web::FakeWebState* mock_tab_b = InsertFakeWebState(kURL, IN_MEMORY);
  auto app_state_swizzler = SwizzleApplicationState(UIApplicationStateActive);

  mock_tab_a->WasShown();
  mock_tab_a->OnRenderProcessGone();
  histogram_tester_.ExpectBucketCount(
      tab_usage_recorder::kRendererTerminationStateHistogram,
      tab_usage_recorder::FOREGROUND_TAB_FOREGROUND_APP, 1);

  mock_tab_b->OnRenderProcessGone();
  histogram_tester_.ExpectBucketCount(
      tab_usage_recorder::kRendererTerminationStateHistogram,
      tab_usage_recorder::BACKGROUND_TAB_FOREGROUND_APP, 1);
}

// Verifies that Tab.StateAtRendererTermination metric is correctly reported
// when the application is in the background.
TEST_F(TabUsageRecorderBrowserAgentTest, StateAtRendererTerminationBackground) {
  web::FakeWebState* mock_tab_a = InsertFakeWebState(kURL, IN_MEMORY);
  web::FakeWebState* mock_tab_b = InsertFakeWebState(kURL, IN_MEMORY);
  auto app_state_swizzler =
      SwizzleApplicationState(UIApplicationStateBackground);

  mock_tab_a->WasShown();
  mock_tab_a->OnRenderProcessGone();
  histogram_tester_.ExpectBucketCount(
      tab_usage_recorder::kRendererTerminationStateHistogram,
      tab_usage_recorder::FOREGROUND_TAB_BACKGROUND_APP, 1);

  mock_tab_b->OnRenderProcessGone();
  histogram_tester_.ExpectBucketCount(
      tab_usage_recorder::kRendererTerminationStateHistogram,
      tab_usage_recorder::BACKGROUND_TAB_BACKGROUND_APP, 1);
}

// Verifies that Tab.StateAtRendererTermination metric is correctly reported
// when the application is in the inactive state.
TEST_F(TabUsageRecorderBrowserAgentTest, StateAtRendererTerminationInactive) {
  web::FakeWebState* mock_tab_a = InsertFakeWebState(kURL, IN_MEMORY);
  web::FakeWebState* mock_tab_b = InsertFakeWebState(kURL, IN_MEMORY);
  auto app_state_swizzler = SwizzleApplicationState(UIApplicationStateInactive);

  mock_tab_a->WasShown();
  mock_tab_a->OnRenderProcessGone();
  histogram_tester_.ExpectBucketCount(
      tab_usage_recorder::kRendererTerminationStateHistogram,
      tab_usage_recorder::FOREGROUND_TAB_BACKGROUND_APP, 1);

  mock_tab_b->OnRenderProcessGone();
  histogram_tester_.ExpectBucketCount(
      tab_usage_recorder::kRendererTerminationStateHistogram,
      tab_usage_recorder::BACKGROUND_TAB_BACKGROUND_APP, 1);
}

// Tests that Startup.TimeFromMainToFirstNavigation and
// Startup.TimeFromMainToFirstPageLoaded metrics are recorded on first
// navigation and page load when no extension started loading at startup.
TEST_F(TabUsageRecorderBrowserAgentTest,
       TimeFromMainToFirstStartupMetricsWithoutWebExtensions) {
  web::FakeWebState* mock_tab = InsertFakeWebState(kURL, IN_MEMORY);
  fake_extension_service_->SetWebExtensionsWereLoadedAtStartup(false);

  web::FakeNavigationContext context;
  context.SetUrl(GURL(kURL));
  context.SetWebState(mock_tab);
  context.SetPageTransition(ui::PAGE_TRANSITION_LINK);
  mock_tab->OnNavigationStarted(&context);

  histogram_tester_.ExpectTotalCount("Startup.TimeFromMainToFirstNavigation",
                                     1);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstNavigation.WithWebExtensions", 0);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstNavigation.WithoutWebExtensions", 1);
  histogram_tester_.ExpectTotalCount("Startup.TimeFromMainToFirstPageLoaded",
                                     0);

  mock_tab->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);

  histogram_tester_.ExpectTotalCount("Startup.TimeFromMainToFirstPageLoaded",
                                     1);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstPageLoaded.WithWebExtensions", 0);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstPageLoaded.WithoutWebExtensions", 1);

  // Subsequent navigation and page load do not record again.
  mock_tab->OnNavigationStarted(&context);
  mock_tab->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
  histogram_tester_.ExpectTotalCount("Startup.TimeFromMainToFirstNavigation",
                                     1);
  histogram_tester_.ExpectTotalCount("Startup.TimeFromMainToFirstPageLoaded",
                                     1);
}

// Tests that Startup.TimeFromMainToFirstNavigation.WithWebExtensions and
// Startup.TimeFromMainToFirstPageLoaded.WithWebExtensions are recorded when an
// extension started loading at startup.
TEST_F(TabUsageRecorderBrowserAgentTest,
       TimeFromMainToFirstStartupMetricsWithWebExtensions) {
  web::FakeWebState* mock_tab = InsertFakeWebState(kURL, IN_MEMORY);
  fake_extension_service_->SetWebExtensionsWereLoadedAtStartup(true);

  web::FakeNavigationContext context;
  context.SetUrl(GURL(kURL));
  context.SetWebState(mock_tab);
  context.SetPageTransition(ui::PAGE_TRANSITION_LINK);
  mock_tab->OnNavigationStarted(&context);

  histogram_tester_.ExpectTotalCount("Startup.TimeFromMainToFirstNavigation",
                                     1);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstNavigation.WithWebExtensions", 1);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstNavigation.WithoutWebExtensions", 0);
  histogram_tester_.ExpectTotalCount("Startup.TimeFromMainToFirstPageLoaded",
                                     0);

  mock_tab->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);

  histogram_tester_.ExpectTotalCount("Startup.TimeFromMainToFirstPageLoaded",
                                     1);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstPageLoaded.WithWebExtensions", 1);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstPageLoaded.WithoutWebExtensions", 0);
}

// Tests that subsequent navigations and page loads are not recorded, even
// across multiple TabUsageRecorderBrowserAgent instances (simulating
// multi-profile).
TEST_F(TabUsageRecorderBrowserAgentTest,
       TimeFromMainToFirstStartupMetricsMultipleLoadsAndAgents) {
  web::FakeWebState* mock_tab = InsertFakeWebState(kURL, IN_MEMORY);
  web::FakeNavigationContext context;
  context.SetUrl(GURL(kURL));
  context.SetWebState(mock_tab);
  context.SetPageTransition(ui::PAGE_TRANSITION_LINK);

  mock_tab->OnNavigationStarted(&context);
  mock_tab->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);

  histogram_tester_.ExpectTotalCount("Startup.TimeFromMainToFirstNavigation",
                                     1);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstNavigation.WithWebExtensions", 0);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstNavigation.WithoutWebExtensions", 1);
  histogram_tester_.ExpectTotalCount("Startup.TimeFromMainToFirstPageLoaded",
                                     1);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstPageLoaded.WithWebExtensions", 0);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstPageLoaded.WithoutWebExtensions", 1);

  // Subsequent navigation and page load on the same tab are not recorded.
  mock_tab->OnNavigationStarted(&context);
  mock_tab->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
  histogram_tester_.ExpectTotalCount("Startup.TimeFromMainToFirstNavigation",
                                     1);
  histogram_tester_.ExpectTotalCount("Startup.TimeFromMainToFirstPageLoaded",
                                     1);

  // Create a second browser with its own TabUsageRecorderBrowserAgent (e.g.
  // simulating a second profile).
  auto second_profile = TestProfileIOS::Builder().Build();
  auto second_browser =
      std::make_unique<TestBrowser>(second_profile.get(), scene_state_);
  TabUsageRecorderBrowserAgent::CreateForBrowser(second_browser.get());

  auto second_fake_web_state = std::make_unique<web::FakeWebState>();
  auto second_navigation_manager =
      std::make_unique<web::FakeNavigationManager>();
  web::NavigationItem* second_item =
      InsertItemToFakeNavigationManager(second_navigation_manager.get(), kURL);
  second_navigation_manager->SetLastCommittedItem(second_item);
  second_fake_web_state->SetNavigationManager(
      std::move(second_navigation_manager));
  second_fake_web_state->SetIsEvicted(false);
  second_fake_web_state->SetVisibleURL(GURL(kURL));

  web::FakeWebState* second_mock_tab = second_fake_web_state.get();
  second_browser->GetWebStateList()->InsertWebState(
      std::move(second_fake_web_state));

  web::FakeNavigationContext second_context;
  second_context.SetUrl(GURL(kURL));
  second_context.SetWebState(second_mock_tab);
  second_context.SetPageTransition(ui::PAGE_TRANSITION_LINK);
  second_mock_tab->OnNavigationStarted(&second_context);
  second_mock_tab->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);

  // Metrics should still have been recorded only once.
  histogram_tester_.ExpectTotalCount("Startup.TimeFromMainToFirstNavigation",
                                     1);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstNavigation.WithWebExtensions", 0);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstNavigation.WithoutWebExtensions", 1);
  histogram_tester_.ExpectTotalCount("Startup.TimeFromMainToFirstPageLoaded",
                                     1);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstPageLoaded.WithWebExtensions", 0);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstPageLoaded.WithoutWebExtensions", 1);
}

// Tests that no metric is recorded if startup information is missing.
TEST_F(TabUsageRecorderBrowserAgentTest,
       TimeFromMainToFirstStartupMetricsNoStartupInfo) {
  auto browser = std::make_unique<TestBrowser>(profile_.get());
  TabUsageRecorderBrowserAgent::CreateForBrowser(browser.get());

  auto fake_web_state = std::make_unique<web::FakeWebState>();
  auto fake_navigation_manager = std::make_unique<web::FakeNavigationManager>();
  web::NavigationItem* item =
      InsertItemToFakeNavigationManager(fake_navigation_manager.get(), kURL);
  fake_navigation_manager->SetLastCommittedItem(item);
  fake_web_state->SetNavigationManager(std::move(fake_navigation_manager));
  fake_web_state->SetIsEvicted(false);
  fake_web_state->SetVisibleURL(GURL(kURL));

  web::FakeWebState* mock_tab = fake_web_state.get();
  browser->GetWebStateList()->InsertWebState(std::move(fake_web_state));

  web::FakeNavigationContext context;
  context.SetUrl(GURL(kURL));
  context.SetWebState(mock_tab);
  context.SetPageTransition(ui::PAGE_TRANSITION_LINK);
  mock_tab->OnNavigationStarted(&context);
  mock_tab->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);

  histogram_tester_.ExpectTotalCount("Startup.TimeFromMainToFirstNavigation",
                                     0);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstNavigation.WithWebExtensions", 0);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstNavigation.WithoutWebExtensions", 0);
  histogram_tester_.ExpectTotalCount("Startup.TimeFromMainToFirstPageLoaded",
                                     0);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstPageLoaded.WithWebExtensions", 0);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstPageLoaded.WithoutWebExtensions", 0);
}

// Tests that Startup.TimeFromMainToFirstNavigation and
// Startup.TimeFromMainToFirstPageLoaded metrics are not recorded during first
// run.
TEST_F(TabUsageRecorderBrowserAgentTest,
       TimeFromMainToFirstStartupMetricsFirstRun) {
  web::FakeWebState* mock_tab = InsertFakeWebState(kURL, IN_MEMORY);
  fake_startup_information_.isFirstRun = YES;

  web::FakeNavigationContext context;
  context.SetUrl(GURL(kURL));
  context.SetWebState(mock_tab);
  context.SetPageTransition(ui::PAGE_TRANSITION_LINK);
  mock_tab->OnNavigationStarted(&context);
  mock_tab->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);

  histogram_tester_.ExpectTotalCount("Startup.TimeFromMainToFirstNavigation",
                                     0);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstNavigation.WithWebExtensions", 0);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstNavigation.WithoutWebExtensions", 0);
  histogram_tester_.ExpectTotalCount("Startup.TimeFromMainToFirstPageLoaded",
                                     0);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstPageLoaded.WithWebExtensions", 0);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstPageLoaded.WithoutWebExtensions", 0);
}

// Tests that Startup.TimeFromMainToFirstNavigation and
// Startup.TimeFromMainToFirstPageLoaded metrics are not recorded when the app
// was launched in the background.
TEST_F(TabUsageRecorderBrowserAgentTest,
       TimeFromMainToFirstStartupMetricsLaunchedInBackground) {
  web::FakeWebState* mock_tab = InsertFakeWebState(kURL, IN_MEMORY);
  fake_startup_information_.launchReason = IOSLaunchReason::kBackgroundRefresh;

  web::FakeNavigationContext context;
  context.SetUrl(GURL(kURL));
  context.SetWebState(mock_tab);
  context.SetPageTransition(ui::PAGE_TRANSITION_LINK);
  mock_tab->OnNavigationStarted(&context);
  mock_tab->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);

  histogram_tester_.ExpectTotalCount("Startup.TimeFromMainToFirstNavigation",
                                     0);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstNavigation.WithWebExtensions", 0);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstNavigation.WithoutWebExtensions", 0);
  histogram_tester_.ExpectTotalCount("Startup.TimeFromMainToFirstPageLoaded",
                                     0);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstPageLoaded.WithWebExtensions", 0);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstPageLoaded.WithoutWebExtensions", 0);
}

// Tests that Startup.TimeFromMainToFirstNavigation and
// Startup.TimeFromMainToFirstPageLoaded metrics are not recorded when
// system suspension occurred during startup.
TEST_F(TabUsageRecorderBrowserAgentTest,
       TimeFromMainToFirstStartupMetricsDiscardedOnSuspension) {
  task_environment_.SuspendedAdvanceClock(base::Seconds(5));

  web::FakeWebState* mock_tab = InsertFakeWebState(kURL, IN_MEMORY);
  fake_extension_service_->SetWebExtensionsWereLoadedAtStartup(false);

  web::FakeNavigationContext context;
  context.SetUrl(GURL(kURL));
  context.SetWebState(mock_tab);
  context.SetPageTransition(ui::PAGE_TRANSITION_LINK);
  mock_tab->OnNavigationStarted(&context);
  mock_tab->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);

  histogram_tester_.ExpectTotalCount("Startup.TimeFromMainToFirstNavigation",
                                     0);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstNavigation.WithWebExtensions", 0);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstNavigation.WithoutWebExtensions", 0);
  histogram_tester_.ExpectTotalCount("Startup.TimeFromMainToFirstPageLoaded",
                                     0);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstPageLoaded.WithWebExtensions", 0);
  histogram_tester_.ExpectTotalCount(
      "Startup.TimeFromMainToFirstPageLoaded.WithoutWebExtensions", 0);
}

// Tests that Startup.FirstNavigationLatency is recorded on cold start.
TEST_F(TabUsageRecorderBrowserAgentTest, FirstNavigationLatencyColdStart) {
  fake_startup_information_.isColdStart = YES;
  fake_startup_information_.appLaunchTimer = base::ElapsedNoSleepTimer();
  task_environment_.AdvanceClock(base::Seconds(1));
  fake_startup_information_.firstSceneConnectionTime =
      task_environment_.NowLiveTicks() - base::Seconds(1);
  fake_startup_information_.preMainDuration = base::Milliseconds(200);

  web::FakeWebState* mock_tab = InsertFakeWebState(kURL, IN_MEMORY);
  web::FakeNavigationContext context;
  context.SetUrl(GURL(kURL));
  context.SetWebState(mock_tab);
  context.SetPageTransition(ui::PAGE_TRANSITION_FIRST);

  mock_tab->OnNavigationStarted(&context);

  const base::TimeDelta expected_latency =
      base::Seconds(1) + base::Milliseconds(200);
  histogram_tester_.ExpectUniqueTimeSample("Startup.FirstNavigationLatency",
                                           expected_latency, 1);
  histogram_tester_.ExpectUniqueTimeSample(
      "Startup.FirstNavigationLatency.NotPrewarmed", expected_latency, 1);
  histogram_tester_.ExpectUniqueTimeSample(
      "Startup.FirstNavigationLatency.NotPrewarmed.Regular", expected_latency,
      1);

  // Subsequent navigation does not record again.
  mock_tab->OnNavigationStarted(&context);
  histogram_tester_.ExpectTotalCount("Startup.FirstNavigationLatency", 1);
}

// Tests that Startup.FirstNavigationLatency is omitted during first run.
TEST_F(TabUsageRecorderBrowserAgentTest, FirstNavigationLatencyFirstRun) {
  fake_startup_information_.isColdStart = YES;
  fake_startup_information_.isFirstRun = YES;
  fake_startup_information_.appLaunchTimer = base::ElapsedNoSleepTimer();
  task_environment_.AdvanceClock(base::Seconds(1));
  fake_startup_information_.firstSceneConnectionTime =
      task_environment_.NowLiveTicks() - base::Seconds(1);

  web::FakeWebState* mock_tab = InsertFakeWebState(kURL, IN_MEMORY);
  web::FakeNavigationContext context;
  context.SetUrl(GURL(kURL));
  context.SetWebState(mock_tab);
  context.SetPageTransition(ui::PAGE_TRANSITION_FIRST);

  mock_tab->OnNavigationStarted(&context);

  histogram_tester_.ExpectTotalCount("Startup.TimeFromMainToFirstNavigation",
                                     0);
  histogram_tester_.ExpectTotalCount("Startup.FirstNavigationLatency", 0);
  histogram_tester_.ExpectTotalCount(
      "Startup.FirstNavigationLatency.NotPrewarmed", 0);
}

// Tests that Startup.FirstNavigationLatency is discarded when system suspension
// occurs during startup.
TEST_F(TabUsageRecorderBrowserAgentTest,
       FirstNavigationLatencyDiscardedOnSuspension) {
  fake_startup_information_.isColdStart = YES;
  fake_startup_information_.appLaunchTimer = base::ElapsedNoSleepTimer();
  task_environment_.SuspendedAdvanceClock(base::Seconds(5));

  web::FakeWebState* mock_tab = InsertFakeWebState(kURL, IN_MEMORY);
  web::FakeNavigationContext context;
  context.SetUrl(GURL(kURL));
  context.SetWebState(mock_tab);
  context.SetPageTransition(ui::PAGE_TRANSITION_FIRST);

  mock_tab->OnNavigationStarted(&context);

  histogram_tester_.ExpectTotalCount("Startup.FirstNavigationLatency", 0);
  histogram_tester_.ExpectTotalCount(
      "Startup.FirstNavigationLatency.NotPrewarmed", 0);
}

// Tests that Startup.FirstNavigationLatency is not recorded if not a cold
// start.
TEST_F(TabUsageRecorderBrowserAgentTest, FirstNavigationLatencyNotColdStart) {
  fake_startup_information_.isColdStart = NO;
  fake_startup_information_.appLaunchTimer = base::ElapsedNoSleepTimer();
  task_environment_.AdvanceClock(base::Seconds(1));

  web::FakeWebState* mock_tab = InsertFakeWebState(kURL, IN_MEMORY);
  web::FakeNavigationContext context;
  context.SetUrl(GURL(kURL));
  context.SetWebState(mock_tab);
  context.SetPageTransition(ui::PAGE_TRANSITION_FIRST);

  mock_tab->OnNavigationStarted(&context);

  histogram_tester_.ExpectTotalCount("Startup.FirstNavigationLatency", 0);
}

// Tests that Startup.FirstNavigationLatency is recorded with .ActivePrewarm
// when application was prewarmed.
TEST_F(TabUsageRecorderBrowserAgentTest, FirstNavigationLatencyActivePrewarm) {
  base::ScopedEnvironmentVariableOverride scoped_pre_warmed("ActivePrewarm",
                                                            "1");
  fake_startup_information_.isColdStart = YES;
  fake_startup_information_.appLaunchTimer = base::ElapsedNoSleepTimer();
  task_environment_.AdvanceClock(base::Seconds(1));
  fake_startup_information_.firstSceneConnectionTime =
      task_environment_.NowLiveTicks() - base::Seconds(1);

  web::FakeWebState* mock_tab = InsertFakeWebState(kURL, IN_MEMORY);
  web::FakeNavigationContext context;
  context.SetUrl(GURL(kURL));
  context.SetWebState(mock_tab);
  context.SetPageTransition(ui::PAGE_TRANSITION_FIRST);

  mock_tab->OnNavigationStarted(&context);

  histogram_tester_.ExpectTotalCount("Startup.FirstNavigationLatency", 1);
  histogram_tester_.ExpectTotalCount(
      "Startup.FirstNavigationLatency.ActivePrewarm", 1);
  histogram_tester_.ExpectTotalCount(
      "Startup.FirstNavigationLatency.ActivePrewarm.Regular", 1);
}

// Tests that Startup.FirstNavigationLatency is recorded with
// .LaunchedInBackground when launched into the background.
TEST_F(TabUsageRecorderBrowserAgentTest,
       FirstNavigationLatencyLaunchedInBackground) {
  fake_startup_information_.isColdStart = YES;
  fake_startup_information_.launchReason = IOSLaunchReason::kBackgroundRefresh;
  fake_startup_information_.appLaunchTimer = base::ElapsedNoSleepTimer();
  task_environment_.AdvanceClock(base::Seconds(1));
  fake_startup_information_.firstSceneConnectionTime =
      task_environment_.NowLiveTicks() - base::Seconds(1);

  web::FakeWebState* mock_tab = InsertFakeWebState(kURL, IN_MEMORY);
  web::FakeNavigationContext context;
  context.SetUrl(GURL(kURL));
  context.SetWebState(mock_tab);
  context.SetPageTransition(ui::PAGE_TRANSITION_FIRST);

  mock_tab->OnNavigationStarted(&context);

  histogram_tester_.ExpectTotalCount("Startup.FirstNavigationLatency", 1);
  histogram_tester_.ExpectTotalCount(
      "Startup.FirstNavigationLatency.LaunchedInBackground", 1);
  histogram_tester_.ExpectTotalCount(
      "Startup.FirstNavigationLatency.LaunchedInBackground.Regular", 1);
}

// Tests that on iPhone Duo, the window's layout is recorded each time a page
// successfully finishes loading in a visible tab, and only then.
TEST_F(TabUsageRecorderBrowserAgentTest, RecordsDuoLayoutOnVisiblePageLoads) {
  ScopedDuoVerticalBarSupportedForTesting duo_vertical_bar_supported;
  // Without a window scene, the window is neither windowed nor landscape.
  UIWindow* window =
      [[UIWindow alloc] initWithFrame:CGRectMake(0, 0, 400, 800)];
  window.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassCompact;
  [window updateTraitsIfNeeded];
  scene_state_.window = window;
  web::FakeWebState* web_state = InsertFakeWebState(kURL, IN_MEMORY);

  // Not visible.
  web_state->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
  histogram_tester_.ExpectTotalCount(kDuoLayoutOnPageLoadHistogram, 0);

  web_state->WasShown();
  web_state->OnPageLoaded(web::PageLoadCompletionStatus::FAILURE);
  histogram_tester_.ExpectTotalCount(kDuoLayoutOnPageLoadHistogram, 0);

  web_state->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
  histogram_tester_.ExpectUniqueSample(kDuoLayoutOnPageLoadHistogram,
                                       DuoLayout::kFoldedPortrait, 1);
}

// Tests that the layout isn't recorded on other devices than iPhone Duo.
TEST_F(TabUsageRecorderBrowserAgentTest, SkipsDuoLayoutOnOtherDevices) {
  if (IsDuoVerticalBarSupported()) {
    GTEST_SKIP() << "Requires a non-Duo simulator.";
  }
  UIWindow* window =
      [[UIWindow alloc] initWithFrame:CGRectMake(0, 0, 400, 800)];
  scene_state_.window = window;
  web::FakeWebState* web_state = InsertFakeWebState(kURL, IN_MEMORY);
  web_state->WasShown();
  web_state->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
  histogram_tester_.ExpectTotalCount(kDuoLayoutOnPageLoadHistogram, 0);
}
