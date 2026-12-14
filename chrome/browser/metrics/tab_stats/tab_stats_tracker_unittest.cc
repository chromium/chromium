// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/metrics/tab_stats/tab_stats_tracker.h"

#include <map>
#include <memory>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/metrics/histogram_samples.h"
#include "base/strings/strcat.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/power_monitor_test.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/test_vertical_tab_strip_state_controller_delegate.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/metrics/daily_event.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/sessions/core/session_id.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "components/tab_groups/tab_group_id.h"
#include "content/public/browser/media_player_id.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/ui/android/tab_model/tab_model_list.h"
#include "chrome/browser/ui/android/tab_model/tab_model_observer.h"
#include "chrome/browser/ui/android/tab_model/tab_model_test_helper.h"
#include "ui/android/window_android.h"
#else
#include "chrome/browser/resource_coordinator/test_lifecycle_unit.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/side_panel/mock_side_panel_ui.h"  // nogncheck crbug.com/40147906
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_prefs.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/tabs/vertical_tab_strip_state_controller_impl.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/test/user_education/mock_browser_user_education_interface.h"
#include "ui/actions/actions.h"
#include "ui/base/mojom/window_show_state.mojom.h"
#include "ui/base/test/mock_base_window.h"
#endif

namespace metrics {

namespace {

#if !BUILDFLAG(IS_ANDROID)
void DestroyBrowserActionsSafely(
    std::unique_ptr<BrowserActions> browser_actions) {
  if (!browser_actions) {
    return;
  }

  auto dummy_action_item = actions::ActionItem::Builder().Build();
  actions::ActionItem* dummy_ptr =
      actions::ActionManager::Get().AddAction(std::move(dummy_action_item));

  raw_ptr<actions::ActionItem>* root_ptr =
      reinterpret_cast<raw_ptr<actions::ActionItem>*>(browser_actions.get());
  *root_ptr = dummy_ptr;

  browser_actions.reset();
}

#endif  // !BUILDFLAG(IS_ANDROID)

using TabsStats = TabStatsDataStore::TabsStats;
using TabStripInterface = TabStatsTracker::TabStripInterface;

std::string GetHistogramNameWithBatteryStateSuffix(const char* histogram_name) {
  const char* suffix = base::PowerMonitor::GetInstance()->IsOnBatteryPower()
                           ? ".OnBattery"
                           : ".PluggedIn";

  return base::StrCat({histogram_name, suffix});
}

// Like Bucket from histogram_tester.h, but includes the max value so it's
// easier to test whether samples fall inside the bucket.
struct HistogramBucket {
  int32_t min = 0;  // Inclusive
  int64_t max = 0;  // Exclusive
  int32_t count = 0;
};

std::ostream& operator<<(std::ostream& os, const HistogramBucket& bucket) {
  return os << "Bucket[" << bucket.min << "," << bucket.max
            << "):" << bucket.count;
}

// A GMock matcher that matches a HistogramBucket if `sample` is between `min`
// and `max`, and `count` matches exactly.
auto SampleCountInBucketMatcher(int sample, int count) {
  using ::testing::Field;
  using ::testing::Gt;
  using ::testing::Le;
  return ::testing::AllOf(Field("min", &HistogramBucket::min, Le(sample)),
                          Field("max", &HistogramBucket::max, Gt(sample)),
                          Field("count", &HistogramBucket::count, count));
}

class TestTabStatsObserver : public TabStatsObserver {
 public:
  explicit TestTabStatsObserver(TabStatsTracker& stats_tracker)
      : stats_tracker_(stats_tracker) {
    stats_tracker_->AddObserverAndSetInitialState(this);
  }
  ~TestTabStatsObserver() override { stats_tracker_->RemoveObserver(this); }

  // Functions used to update the counts.
  void OnPrimaryMainFrameNavigationCommitted(
      content::WebContents* web_contents) override {
    ++main_frame_committed_navigations_count_;
  }
  void OnVideoStartedPlaying(content::WebContents* web_contents) override {
    ASSERT_FALSE(video_playing_in_tab_);
    video_playing_in_tab_ = true;
  }
  void OnVideoStoppedPlaying(content::WebContents* web_contents) override {
    ASSERT_TRUE(video_playing_in_tab_);
    video_playing_in_tab_ = false;
  }

  size_t main_frame_committed_navigations_count() {
    return main_frame_committed_navigations_count_;
  }

  bool is_video_playing_in_tab() const { return video_playing_in_tab_; }

 private:
  const base::raw_ref<TabStatsTracker> stats_tracker_;
  size_t main_frame_committed_navigations_count_ = 0;
  bool video_playing_in_tab_ = false;
};

// Modifies the TabStripModel (on Desktop) or TabModel (on Android).

#if BUILDFLAG(IS_ANDROID)

class TabStripModifier {
 public:
  TabStripModifier(const TabStripInterface* tab_strip,
                   OwningTestTabModel* test_tab_model)
      : tab_strip_(tab_strip), test_tab_model_(test_tab_model) {}

  ~TabStripModifier() = default;

  TabStripModifier(const TabStripModifier&) = delete;
  TabStripModifier& operator=(const TabStripModifier&) = delete;

  const TabStripInterface& tab_strip() const { return *tab_strip_; }

  void InsertWebContentsAt(size_t index,
                           std::unique_ptr<content::WebContents> web_contents) {
    test_tab_model_->AddTabFromWebContents(std::move(web_contents), index,
                                           /*select=*/true);
  }

  void CloseWebContentsAt(size_t index) { test_tab_model_->CloseTabAt(index); }

 private:
  raw_ptr<const TabStripInterface> tab_strip_;
  raw_ptr<OwningTestTabModel> test_tab_model_;
};

#else  // !BUILDFLAG(IS_ANDROID)

class TabStripModifier {
 public:
  TabStripModifier(const TabStripInterface* tab_strip,
                   TabStripModel* tab_strip_model)
      : tab_strip_(tab_strip), tab_strip_model_(tab_strip_model) {}

  const TabStripInterface& tab_strip() const { return *tab_strip_; }

  void InsertWebContentsAt(size_t index,
                           std::unique_ptr<content::WebContents> web_contents) {
    tab_strip_model_->InsertWebContentsAt(index, std::move(web_contents),
                                          AddTabTypes::ADD_ACTIVE);
  }

  void CloseWebContentsAt(size_t index) {
    tab_strip_model_->CloseWebContentsAt(index,
                                         TabCloseTypes::CLOSE_USER_GESTURE);
  }

#if !BUILDFLAG(IS_ANDROID)
  void AddToNewSplit(int index) {
    tab_strip_model_->AddToNewSplit(
        {index}, {}, split_tabs::SplitTabCreatedSource::kTabContextMenu);
  }
#endif

 private:
  raw_ptr<const TabStripInterface> tab_strip_;
  raw_ptr<TabStripModel> tab_strip_model_;
};

#endif  // !BUILDFLAG(IS_ANDROID)

class TestTabStatsTracker : public TabStatsTracker {
 public:
  using TabStatsTracker::OnHeartbeatEvent;
  using TabStatsTracker::OnInitialOrInsertedTab;
  using UmaStatsReportingDelegate = TabStatsTracker::UmaStatsReportingDelegate;

  explicit TestTabStatsTracker(PrefService* pref_service);

  TestTabStatsTracker(const TestTabStatsTracker&) = delete;
  TestTabStatsTracker& operator=(const TestTabStatsTracker&) = delete;

  ~TestTabStatsTracker() override = default;

  // Helper functions to update the number of tabs/windows.

  size_t AddTabs(size_t tab_count,
                 ChromeRenderViewHostTestHarness* test_harness,
                 TabStripModifier* tab_strip_modifier) {
    EXPECT_TRUE(test_harness);
    for (size_t i = 0; i < tab_count; ++i) {
      std::unique_ptr<content::WebContents> tab =
          test_harness->CreateTestWebContents();
      tab_strip_modifier->InsertWebContentsAt(
          tab_strip_modifier->tab_strip().GetTabCount(), std::move(tab));
    }
    EXPECT_EQ(tab_stats_data_store()->tab_stats().total_tab_count,
              tab_strip_modifier->tab_strip().GetTabCount());
    return tab_stats_data_store()->tab_stats().total_tab_count;
  }

  size_t RemoveTabs(size_t tab_count, TabStripModifier* tab_strip_modifier) {
    EXPECT_LE(tab_count, tab_stats_data_store()->tab_stats().total_tab_count);
    EXPECT_LE(tab_count, tab_strip_modifier->tab_strip().GetTabCount());
    for (size_t i = 0; i < tab_count; ++i) {
      tab_strip_modifier->CloseWebContentsAt(
          tab_strip_modifier->tab_strip().GetTabCount() - 1);
    }
    return tab_stats_data_store()->tab_stats().total_tab_count;
  }

#if !BUILDFLAG(IS_ANDROID)
  void CreateSplitTab(size_t split_count,
                      ChromeRenderViewHostTestHarness* test_harness,
                      TabStripModifier* tab_strip_modifier) {
    EXPECT_TRUE(test_harness);
    for (size_t i = 0; i < split_count; ++i) {
      int index = tab_strip_modifier->tab_strip().GetTabCount();
      std::unique_ptr<content::WebContents> tab1 =
          test_harness->CreateTestWebContents();
      tab_strip_modifier->InsertWebContentsAt(index, std::move(tab1));
      std::unique_ptr<content::WebContents> tab2 =
          test_harness->CreateTestWebContents();
      tab_strip_modifier->InsertWebContentsAt(index + 1, std::move(tab2));
      tab_strip_modifier->AddToNewSplit(index);
    }
  }
#endif

  size_t AddWindows(size_t window_count) {
    for (size_t i = 0; i < window_count; ++i)
      tab_stats_data_store()->OnWindowAdded();
    return tab_stats_data_store()->tab_stats().window_count;
  }

  size_t RemoveWindows(size_t window_count) {
    EXPECT_LE(window_count, tab_stats_data_store()->tab_stats().window_count);
    for (size_t i = 0; i < window_count; ++i)
      tab_stats_data_store()->OnWindowRemoved();
    return tab_stats_data_store()->tab_stats().window_count;
  }

#if !BUILDFLAG(IS_ANDROID)
  // TODO(crbug.com/412634171): Enable this when discarding is supported on
  // Android.
  void DiscardedStateChange(ChromeRenderViewHostTestHarness* test_harness,
                            ::mojom::LifecycleUnitDiscardReason reason,
                            bool is_discarded) {
    resource_coordinator::TestLifecycleUnit lifecycle_unit;
    lifecycle_unit.SetDiscardReason(reason);
    lifecycle_unit.SetState(is_discarded
                                ? ::mojom::LifecycleUnitState::DISCARDED
                                : ::mojom::LifecycleUnitState::ACTIVE);
    const auto previous_state = is_discarded
                                    ? ::mojom::LifecycleUnitState::ACTIVE
                                    : ::mojom::LifecycleUnitState::DISCARDED;
    OnLifecycleUnitStateChanged(&lifecycle_unit, previous_state);
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  void CheckDailyEventInterval() { daily_event_for_testing()->CheckInterval(); }

  void TriggerDailyEvent() {
    // Reset the daily event to allow triggering the DailyEvent::OnInterval
    // manually several times in the same test.
    reset_daily_event_for_testing(
        new DailyEvent(pref_service_, prefs::kTabStatsDailySample,
                       /* histogram_name=*/std::string()));
    daily_event_for_testing()->AddObserverClosure(base::BindRepeating(
        &TestTabStatsTracker::OnDailyEvent, base::Unretained(this)));

    // Update the daily event registry to the previous day and trigger it.
    base::Time last_time = base::Time::Now() - base::Hours(25);
    pref_service_->SetInt64(prefs::kTabStatsDailySample,
                            last_time.since_origin().InMicroseconds());
    CheckDailyEventInterval();

    // The daily event registry should have been updated.
    EXPECT_NE(last_time.since_origin().InMicroseconds(),
              pref_service_->GetInt64(prefs::kTabStatsDailySample));
  }

  TabStatsDataStore* data_store() { return tab_stats_data_store(); }

 private:
  raw_ptr<PrefService> pref_service_;
};

class TestUmaStatsReportingDelegate
    : public TestTabStatsTracker::UmaStatsReportingDelegate {
 public:
  TestUmaStatsReportingDelegate() = default;

  TestUmaStatsReportingDelegate(const TestUmaStatsReportingDelegate&) = delete;
  TestUmaStatsReportingDelegate& operator=(
      const TestUmaStatsReportingDelegate&) = delete;

 protected:
  // Skip the check that ensures that there's at least one visible window as
  // there's no window in the context of these tests.
  bool IsChromeBackgroundedWithoutWindows() override { return false; }
};

class TabStatsTrackerTest : public ChromeRenderViewHostTestHarness {
 public:
  using UmaStatsReportingDelegate =
      TestTabStatsTracker::UmaStatsReportingDelegate;

  TabStatsTrackerTest() {
    TabStatsTracker::RegisterPrefs(pref_service_.registry());
#if !BUILDFLAG(IS_ANDROID)
    pref_service_.registry()->RegisterBooleanPref(prefs::kVerticalTabsEnabled,
                                                  false);
    pref_service_.registry()->RegisterBooleanPref(
        prefs::kVerticalTabsExpandOnHoverEnabled, false);
    pref_service_.registry()->RegisterBooleanPref(
        prefs::kVerticalTabsEnabledFirstTime, false);
    pref_service_.registry()->RegisterBooleanPref(
        prefs::kVerticalTabsCollapsedState, false);
    pref_service_.registry()->RegisterIntegerPref(
        prefs::kVerticalTabsUncollapsedWidth, 0);
#endif

    // The tab stats tracker has to be created after the power monitor as it's
    // using it.
    tab_stats_tracker_ = std::make_unique<TestTabStatsTracker>(&pref_service_);
  }

  TabStatsTrackerTest(const TabStatsTrackerTest&) = delete;
  TabStatsTrackerTest& operator=(const TabStatsTrackerTest&) = delete;

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
#if BUILDFLAG(IS_ANDROID)
    test_tab_model_ = std::make_unique<OwningTestTabModel>(profile());
    test_tab_model_->SetIsActiveModel(true);
    test_tab_model_->AddEmptyTab(0);
    tab_strip_interface_ =
        std::make_unique<TabStripInterface>(test_tab_model_.get());
    tab_strip_modifier_ = std::make_unique<TabStripModifier>(
        tab_strip_interface_.get(), test_tab_model_.get());
#else
    test_tab_strip_model_delegate_ =
        std::make_unique<TestTabStripModelDelegate>();
    tab_strip_model_ = std::make_unique<TabStripModel>(
        test_tab_strip_model_delegate_.get(), profile());

    ON_CALL(static_cast<const MockBrowserWindowInterface&>(
                mock_browser_window_interface_),
            GetUnownedUserDataHost())
        .WillByDefault(::testing::ReturnRef(unowned_user_data_host_));
    ON_CALL(mock_browser_window_interface_, GetProfile())
        .WillByDefault(::testing::Return(profile()));
    ON_CALL(static_cast<const MockBrowserWindowInterface&>(
                mock_browser_window_interface_),
            GetProfile())
        .WillByDefault(::testing::Return(profile()));
    ON_CALL(mock_browser_window_interface_, GetTabStripModel())
        .WillByDefault(::testing::Return(tab_strip_model_.get()));
    ON_CALL(static_cast<const MockBrowserWindowInterface&>(
                mock_browser_window_interface_),
            GetTabStripModel())
        .WillByDefault(::testing::Return(tab_strip_model_.get()));
    ON_CALL(mock_browser_window_interface_, GetFeatures())
        .WillByDefault(::testing::ReturnRef(browser_window_features_));
    ON_CALL(static_cast<const MockBrowserWindowInterface&>(
                mock_browser_window_interface_),
            GetFeatures())
        .WillByDefault(::testing::ReturnRef(browser_window_features_));
    ON_CALL(mock_browser_window_interface_, GetWindow())
        .WillByDefault(::testing::Return(&mock_base_window_));
    ON_CALL(static_cast<const MockBrowserWindowInterface&>(
                mock_browser_window_interface_),
            GetWindow())
        .WillByDefault(::testing::Return(&mock_base_window_));
    ON_CALL(mock_browser_window_interface_, GetType())
        .WillByDefault(
            ::testing::Return(BrowserWindowInterface::Type::TYPE_NORMAL));

    browser_actions_ =
        std::make_unique<BrowserActions>(&mock_browser_window_interface_);

    test_tab_strip_model_delegate_->SetBrowserWindowInterface(
        &mock_browser_window_interface_);

    mock_browser_user_education_interface_ =
        std::make_unique<testing::NiceMock<MockBrowserUserEducationInterface>>(
            &mock_browser_window_interface_);

    vertical_tab_strip_state_controller_ =
        std::make_unique<tabs::VerticalTabStripStateControllerImpl>(
            mock_browser_window_interface_, &pref_service_, nullptr, nullptr,
            SessionID::InvalidValue(), std::nullopt, std::nullopt);

    static_cast<BrowserCollectionObserver*>(
        GlobalBrowserCollection::GetInstance()->GetPlatformDelegate())
        ->OnBrowserCreated(&mock_browser_window_interface_);

    tab_strip_interface_ =
        std::make_unique<TabStripInterface>(&mock_browser_window_interface_);
    tab_strip_modifier_ = std::make_unique<TabStripModifier>(
        tab_strip_interface_.get(), tab_strip_model_.get());
#endif
  }

  void TearDown() override {
#if BUILDFLAG(IS_ANDROID)
    ResetMainAndroidTabModel();
#else
    static_cast<BrowserCollectionObserver*>(
        GlobalBrowserCollection::GetInstance()->GetPlatformDelegate())
        ->OnBrowserClosed(&mock_browser_window_interface_);
    tab_stats_tracker_->RemoveTabs(tab_strip_interface_->GetTabCount(),
                                   tab_strip_modifier_.get());

    tab_strip_modifier_.reset();
    tab_strip_interface_.reset();
    vertical_tab_strip_state_controller_.reset();
    mock_browser_user_education_interface_.reset();
    DestroyBrowserActionsSafely(std::move(browser_actions_));
    test_tab_strip_model_delegate_->SetBrowserWindowInterface(nullptr);
    tab_strip_model_.reset();
    test_tab_strip_model_delegate_.reset();
#endif

    tab_stats_tracker_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

#if BUILDFLAG(IS_ANDROID)
  void ResetMainAndroidTabModel() {
    if (test_tab_model_) {
      test_tab_model_->ForceCloseAllTabs();
    }
    tab_strip_modifier_.reset();
    tab_strip_interface_.reset();
    test_tab_model_.reset();
  }
#endif

  std::vector<HistogramBucket> GetHistogramBuckets(
      std::string_view histogram_name) {
    auto samples =
        histogram_tester_.GetHistogramSamplesSinceCreation(histogram_name);
    auto iterator = samples->Iterator();
    std::vector<HistogramBucket> buckets;
    while (!iterator->Done()) {
      HistogramBucket bucket;
      iterator->Get(&bucket.min, &bucket.max, &bucket.count);
      buckets.push_back(bucket);
      iterator->Next();
    }
    return buckets;
  }

  // Expects that `histogram_name` has a bucket containing `sample`, with count
  // `expected_count`. There may be samples in other buckets.
  void ExpectBucketedSample(
      std::string_view histogram_name,
      int sample,
      int expected_count,
      const base::Location& location = base::Location::Current()) {
    SCOPED_TRACE(location.ToString());
    EXPECT_THAT(GetHistogramBuckets(histogram_name),
                ::testing::Contains(
                    SampleCountInBucketMatcher(sample, expected_count)));
  }

  // Expects that `histogram_name` has exactly one bucket containing `sample`,
  // with count `expected_count`.
  void ExpectUniqueBucketedSample(
      std::string_view histogram_name,
      int sample,
      int expected_count,
      const base::Location& location = base::Location::Current()) {
    SCOPED_TRACE(location.ToString());
    EXPECT_THAT(GetHistogramBuckets(histogram_name),
                ::testing::ElementsAre(
                    SampleCountInBucketMatcher(sample, expected_count)));
  }

  // Expects that `histogram_name` contains an exact list of buckets. Each entry
  // in `expected_sample_counts` is a sample mapped to the expected count in the
  // bucket containing that sample.
  void ExpectExactBucketedSamples(
      std::string_view histogram_name,
      const std::map<int, int>& expected_sample_counts,
      const base::Location& location = base::Location::Current()) {
    SCOPED_TRACE(location.ToString());
    std::vector<::testing::Matcher<HistogramBucket>> matchers;
    for (const auto& [sample, count] : expected_sample_counts) {
      matchers.push_back(SampleCountInBucketMatcher(sample, count));
    }
    EXPECT_THAT(GetHistogramBuckets(histogram_name),
                ::testing::UnorderedElementsAreArray(matchers));
  }

  // The tabs stat tracker instance, it should be created in the SetUp
  std::unique_ptr<TestTabStatsTracker> tab_stats_tracker_;

  // Used to simulate power events.
  base::test::ScopedPowerMonitorTestSource power_monitor_source_;

  // Used to make sure that the metrics are reported properly.
  base::HistogramTester histogram_tester_;

  TestingPrefServiceSimple pref_service_;


#if BUILDFLAG(IS_ANDROID)
  std::unique_ptr<OwningTestTabModel> test_tab_model_;
#else
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_window_interface_;
  testing::NiceMock<ui::MockBaseWindow> mock_base_window_;
  std::unique_ptr<testing::NiceMock<MockBrowserUserEducationInterface>>
      mock_browser_user_education_interface_;
  ui::UnownedUserDataHost unowned_user_data_host_;
  BrowserWindowFeatures browser_window_features_;
  MockSidePanelUI side_panel_ui_{unowned_user_data_host_};
  std::unique_ptr<TestTabStripModelDelegate> test_tab_strip_model_delegate_;
  std::unique_ptr<TabStripModel> tab_strip_model_;
  std::unique_ptr<BrowserActions> browser_actions_;
  std::unique_ptr<tabs::VerticalTabStripStateController>
      vertical_tab_strip_state_controller_;
#endif

  // Wrappers for the TabStripModel on desktop or TabModel on Android.
  std::unique_ptr<TabStripInterface> tab_strip_interface_;
  std::unique_ptr<TabStripModifier> tab_strip_modifier_;
};

TestTabStatsTracker::TestTabStatsTracker(PrefService* pref_service)
    : TabStatsTracker(pref_service), pref_service_(pref_service) {
  // Stop the timer to ensure that the stats don't get reported (and reset)
  // while running the tests.
  EXPECT_TRUE(daily_event_timer_for_testing()->IsRunning());
  daily_event_timer_for_testing()->Stop();

  reset_reporting_delegate_for_testing(new TestUmaStatsReportingDelegate());

  // Stop the heartbeat timer to ensure that it doesn't interfere with the
  // tests.
  heartbeat_timer_for_testing()->Stop();
}

}  // namespace

TEST_F(TabStatsTrackerTest, MainFrameCommittedNavigationTriggersUpdate) {
  constexpr const char kFirstUrl[] = "https://parent.com/";

  TestTabStatsObserver tab_stats_observer(*tab_stats_tracker_);
  // Number of navigations starts of at zero.
  ASSERT_EQ(tab_stats_observer.main_frame_committed_navigations_count(), 0u);

  // Insert a new tab.
  std::unique_ptr<content::WebContents> web_contents = CreateTestWebContents();
  tab_stats_tracker_->OnInitialOrInsertedTab(web_contents.get());

  // Commit a main frame navigation on the observed tab.
  auto* parent = content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents.get(), GURL(kFirstUrl));
  ASSERT_TRUE(parent);

  // Navigation registered.
  ASSERT_EQ(tab_stats_observer.main_frame_committed_navigations_count(), 1u);
}

TEST_F(TabStatsTrackerTest, OnResume) {
  // Makes sure that there's no sample initially.
  histogram_tester_.ExpectTotalCount(
      UmaStatsReportingDelegate::kNumberOfTabsOnResumeHistogramName, 0);

  // Creates some tabs.
  size_t expected_tab_count =
      tab_stats_tracker_->AddTabs(12, this, tab_strip_modifier_.get());

  EXPECT_EQ(power_monitor_source_.GetBatteryPowerStatus(),
            base::PowerStateObserver::BatteryPowerStatus::kUnknown);

  // Generates a resume event that should end up calling the
  // |ReportTabCountOnResume| method of the reporting delegate.
  power_monitor_source_.GenerateSuspendEvent();
  power_monitor_source_.GenerateResumeEvent();

  // There should be only one sample for the |kNumberOfTabsOnResume| histogram.
  ExpectUniqueBucketedSample(
      UmaStatsReportingDelegate::kNumberOfTabsOnResumeHistogramName,
      expected_tab_count, 1);
  ExpectUniqueBucketedSample(
      GetHistogramNameWithBatteryStateSuffix(
          UmaStatsReportingDelegate::kNumberOfTabsOnResumeHistogramName),
      expected_tab_count, 1);

  // Removes some tabs and update the expectations.
  size_t expected_tab_count2 =
      tab_stats_tracker_->RemoveTabs(5, tab_strip_modifier_.get());

  power_monitor_source_.GeneratePowerStateEvent(
      base::PowerStateObserver::BatteryPowerStatus::kBatteryPower);
  EXPECT_EQ(power_monitor_source_.GetBatteryPowerStatus(),
            base::PowerStateObserver::BatteryPowerStatus::kBatteryPower);
  // Generates another resume event.
  power_monitor_source_.GenerateSuspendEvent();
  power_monitor_source_.GenerateResumeEvent();

  // There should be 2 samples for this metric now.
  ExpectExactBucketedSamples(
      UmaStatsReportingDelegate::kNumberOfTabsOnResumeHistogramName,
      {{expected_tab_count, 1}, {expected_tab_count2, 1}});
  // This metric should only contain the newer sample.
  ExpectUniqueBucketedSample(
      GetHistogramNameWithBatteryStateSuffix(
          UmaStatsReportingDelegate::kNumberOfTabsOnResumeHistogramName),
      expected_tab_count2, 1);
}

TEST_F(TabStatsTrackerTest, StatsGetReportedDaily) {
  // This test ensures that the stats get reported accurately when the daily
  // event triggers.

  // Adds some tabs and windows, then remove some so the maximums are not equal
  // to the current state.
  size_t expected_tab_count =
      tab_stats_tracker_->AddTabs(12, this, tab_strip_modifier_.get());
  size_t expected_window_count = tab_stats_tracker_->AddWindows(5);
  size_t expected_max_tab_per_window = expected_tab_count;
  tab_stats_tracker_->data_store()->UpdateMaxTabsPerWindowIfNeeded(
      expected_max_tab_per_window);
  expected_tab_count =
      tab_stats_tracker_->RemoveTabs(5, tab_strip_modifier_.get());
  expected_window_count = tab_stats_tracker_->RemoveWindows(2);
  expected_max_tab_per_window = expected_tab_count;

  TabsStats stats = tab_stats_tracker_->data_store()->tab_stats();

  EXPECT_EQ(power_monitor_source_.GetBatteryPowerStatus(),
            base::PowerStateObserver::BatteryPowerStatus::kUnknown);
  // Trigger the daily event.
  tab_stats_tracker_->TriggerDailyEvent();

  // Ensures that the histograms have been properly updated.
  ExpectUniqueBucketedSample(
      UmaStatsReportingDelegate::kMaxTabsInADayHistogramName,
      stats.total_tab_count_max, 1);
  ExpectUniqueBucketedSample(
      GetHistogramNameWithBatteryStateSuffix(
          UmaStatsReportingDelegate::kMaxTabsInADayHistogramName),
      stats.total_tab_count_max, 1);
  ExpectUniqueBucketedSample(
      UmaStatsReportingDelegate::kMaxTabsPerWindowInADayHistogramName,
      stats.max_tab_per_window, 1);
  ExpectUniqueBucketedSample(
      GetHistogramNameWithBatteryStateSuffix(
          UmaStatsReportingDelegate::kMaxTabsPerWindowInADayHistogramName),
      stats.max_tab_per_window, 1);
  ExpectUniqueBucketedSample(
      UmaStatsReportingDelegate::kMaxWindowsInADayHistogramName,
      stats.window_count_max, 1);
  ExpectUniqueBucketedSample(
      UmaStatsReportingDelegate::kMaxWindowsInADayHistogramName,
      stats.window_count_max, 1);

  // Manually call the function to update the maximum number of tabs in a single
  // window. This is normally done automatically in the reporting function by
  // scanning the list of existing windows, but doesn't work here as this isn't
  // a window test.
  tab_stats_tracker_->data_store()->UpdateMaxTabsPerWindowIfNeeded(
      expected_max_tab_per_window);

  // Make sure that the maximum values have been updated to the current state.
  stats = tab_stats_tracker_->data_store()->tab_stats();
  EXPECT_EQ(expected_tab_count, stats.total_tab_count_max);
  EXPECT_EQ(expected_max_tab_per_window, stats.max_tab_per_window);
  EXPECT_EQ(expected_window_count, stats.window_count_max);
  EXPECT_EQ(expected_tab_count, static_cast<size_t>(pref_service_.GetInteger(
                                    prefs::kTabStatsTotalTabCountMax)));
  EXPECT_EQ(expected_max_tab_per_window,
            static_cast<size_t>(
                pref_service_.GetInteger(prefs::kTabStatsMaxTabsPerWindow)));
  EXPECT_EQ(expected_window_count, static_cast<size_t>(pref_service_.GetInteger(
                                       prefs::kTabStatsWindowCountMax)));

  power_monitor_source_.GeneratePowerStateEvent(
      base::PowerStateObserver::BatteryPowerStatus::kBatteryPower);
  EXPECT_EQ(power_monitor_source_.GetBatteryPowerStatus(),
            base::PowerStateObserver::BatteryPowerStatus::kBatteryPower);

  // Trigger the daily event.
  tab_stats_tracker_->TriggerDailyEvent();

  // The values in the histograms should now be equal to the current state.
  ExpectBucketedSample(UmaStatsReportingDelegate::kMaxTabsInADayHistogramName,
                       stats.total_tab_count_max, 1);
  ExpectBucketedSample(
      GetHistogramNameWithBatteryStateSuffix(
          UmaStatsReportingDelegate::kMaxTabsInADayHistogramName),
      stats.total_tab_count_max, 1);
  ExpectBucketedSample(
      UmaStatsReportingDelegate::kMaxTabsPerWindowInADayHistogramName,
      stats.max_tab_per_window, 1);
  ExpectBucketedSample(
      GetHistogramNameWithBatteryStateSuffix(
          UmaStatsReportingDelegate::kMaxTabsPerWindowInADayHistogramName),
      stats.max_tab_per_window, 1);
  ExpectBucketedSample(
      UmaStatsReportingDelegate::kMaxWindowsInADayHistogramName,
      stats.window_count_max, 1);
  ExpectBucketedSample(
      GetHistogramNameWithBatteryStateSuffix(
          UmaStatsReportingDelegate::kMaxWindowsInADayHistogramName),
      stats.window_count_max, 1);
}

#if !BUILDFLAG(IS_ANDROID)
// TODO(crbug.com/412634171): Enable this when discarding is supported on
// Android.
TEST_F(TabStatsTrackerTest, DailyDiscards) {
  // This test checks that the discard/reload counts are reported when the
  // daily event triggers.

  // Daily report is skipped when there is no tab. Adds tabs to avoid that.
  tab_stats_tracker_->AddTabs(1, this, tab_strip_modifier_.get());

  constexpr size_t kExpectedDiscardsExternal = 1;
  constexpr size_t kExpectedDiscardsUrgent = 2;
  constexpr size_t kExpectedDiscardsProactive = 3;
  constexpr size_t kExpectedDiscardsSuggested = 4;
  constexpr size_t kExpectedDiscardsFrozenWithGrowingMemory = 5;
  constexpr size_t kExpectedReloadsExternal = 6;
  constexpr size_t kExpectedReloadsUrgent = 7;
  constexpr size_t kExpectedReloadsProactive = 8;
  constexpr size_t kExpectedReloadsSuggested = 9;
  constexpr size_t kExpectedReloadsFrozenWithGrowingMemory = 10;
  for (size_t i = 0; i < kExpectedDiscardsExternal; ++i) {
    tab_stats_tracker_->DiscardedStateChange(
        this, LifecycleUnitDiscardReason::EXTERNAL, /*is_discarded*/ true);
  }
  for (size_t i = 0; i < kExpectedDiscardsUrgent; ++i) {
    tab_stats_tracker_->DiscardedStateChange(
        this, LifecycleUnitDiscardReason::URGENT, /*is_discarded*/ true);
  }
  for (size_t i = 0; i < kExpectedDiscardsProactive; ++i) {
    tab_stats_tracker_->DiscardedStateChange(
        this, LifecycleUnitDiscardReason::PROACTIVE, /*is_discarded*/ true);
  }
  for (size_t i = 0; i < kExpectedDiscardsFrozenWithGrowingMemory; ++i) {
    tab_stats_tracker_->DiscardedStateChange(
        this, LifecycleUnitDiscardReason::FROZEN_WITH_GROWING_MEMORY,
        /*is_discarded*/ true);
  }
  for (size_t i = 0; i < kExpectedDiscardsSuggested; ++i) {
    tab_stats_tracker_->DiscardedStateChange(
        this, LifecycleUnitDiscardReason::SUGGESTED, /*is_discarded*/ true);
  }
  for (size_t i = 0; i < kExpectedReloadsExternal; ++i) {
    tab_stats_tracker_->DiscardedStateChange(
        this, LifecycleUnitDiscardReason::EXTERNAL, /*is_discarded*/ false);
  }
  for (size_t i = 0; i < kExpectedReloadsUrgent; ++i) {
    tab_stats_tracker_->DiscardedStateChange(
        this, LifecycleUnitDiscardReason::URGENT, /*is_discarded*/ false);
  }
  for (size_t i = 0; i < kExpectedReloadsProactive; ++i) {
    tab_stats_tracker_->DiscardedStateChange(
        this, LifecycleUnitDiscardReason::PROACTIVE, /*is_discarded*/ false);
  }
  for (size_t i = 0; i < kExpectedReloadsSuggested; ++i) {
    tab_stats_tracker_->DiscardedStateChange(
        this, LifecycleUnitDiscardReason::SUGGESTED, /*is_discarded*/ false);
  }
  for (size_t i = 0; i < kExpectedReloadsFrozenWithGrowingMemory; ++i) {
    tab_stats_tracker_->DiscardedStateChange(
        this, LifecycleUnitDiscardReason::FROZEN_WITH_GROWING_MEMORY,
        /*is_discarded*/ false);
  }

  // Triggers the daily event.
  tab_stats_tracker_->TriggerDailyEvent();

  // Checks that the histograms have been properly updated.
  ExpectUniqueBucketedSample(
      UmaStatsReportingDelegate::kDailyDiscardsExternalHistogramName,
      kExpectedDiscardsExternal, 1);
  ExpectUniqueBucketedSample(
      UmaStatsReportingDelegate::kDailyDiscardsUrgentHistogramName,
      kExpectedDiscardsUrgent, 1);
  ExpectUniqueBucketedSample(
      UmaStatsReportingDelegate::kDailyDiscardsProactiveHistogramName,
      kExpectedDiscardsProactive, 1);
  ExpectUniqueBucketedSample(
      UmaStatsReportingDelegate::kDailyDiscardsSuggestedHistogramName,
      kExpectedDiscardsSuggested, 1);
  ExpectUniqueBucketedSample(
      UmaStatsReportingDelegate::
          kDailyDiscardsFrozenWithGrowingMemoryHistogramName,
      kExpectedDiscardsFrozenWithGrowingMemory, 1);
  ExpectUniqueBucketedSample(
      UmaStatsReportingDelegate::kDailyReloadsExternalHistogramName,
      kExpectedReloadsExternal, 1);
  ExpectUniqueBucketedSample(
      UmaStatsReportingDelegate::kDailyReloadsUrgentHistogramName,
      kExpectedReloadsUrgent, 1);
  ExpectUniqueBucketedSample(
      UmaStatsReportingDelegate::kDailyReloadsProactiveHistogramName,
      kExpectedReloadsProactive, 1);
  ExpectUniqueBucketedSample(
      UmaStatsReportingDelegate::kDailyReloadsSuggestedHistogramName,
      kExpectedReloadsSuggested, 1);
  ExpectUniqueBucketedSample(
      UmaStatsReportingDelegate::
          kDailyReloadsFrozenWithGrowingMemoryHistogramName,
      kExpectedReloadsFrozenWithGrowingMemory, 1);

  // Checks that the second report also updates the histograms properly.
  constexpr size_t kExpectedDiscardsExternal2 = 11;
  constexpr size_t kExpectedDiscardsUrgent2 = 12;
  constexpr size_t kExpectedDiscardsProactive2 = 13;
  constexpr size_t kExpectedDiscardsSuggested2 = 14;
  constexpr size_t kExpectedDiscardsFrozenWithGrowingMemory2 = 15;
  constexpr size_t kExpectedReloadsExternal2 = 16;
  constexpr size_t kExpectedReloadsUrgent2 = 17;
  constexpr size_t kExpectedReloadsProactive2 = 18;
  constexpr size_t kExpectedReloadsSuggested2 = 19;
  constexpr size_t kExpectedReloadsFrozenWithGrowingMemory2 = 20;
  for (size_t i = 0; i < kExpectedDiscardsExternal2; ++i) {
    tab_stats_tracker_->DiscardedStateChange(
        this, LifecycleUnitDiscardReason::EXTERNAL, /*is_discarded=*/true);
  }
  for (size_t i = 0; i < kExpectedDiscardsUrgent2; ++i) {
    tab_stats_tracker_->DiscardedStateChange(
        this, LifecycleUnitDiscardReason::URGENT, /*is_discarded=*/true);
  }
  for (size_t i = 0; i < kExpectedDiscardsProactive2; ++i) {
    tab_stats_tracker_->DiscardedStateChange(
        this, LifecycleUnitDiscardReason::PROACTIVE, /*is_discarded=*/true);
  }
  for (size_t i = 0; i < kExpectedDiscardsSuggested2; ++i) {
    tab_stats_tracker_->DiscardedStateChange(
        this, LifecycleUnitDiscardReason::SUGGESTED, /*is_discarded=*/true);
  }
  for (size_t i = 0; i < kExpectedDiscardsFrozenWithGrowingMemory2; ++i) {
    tab_stats_tracker_->DiscardedStateChange(
        this, LifecycleUnitDiscardReason::FROZEN_WITH_GROWING_MEMORY,
        /*is_discarded=*/true);
  }
  for (size_t i = 0; i < kExpectedReloadsExternal2; ++i) {
    tab_stats_tracker_->DiscardedStateChange(
        this, LifecycleUnitDiscardReason::EXTERNAL, /*is_discarded=*/false);
  }
  for (size_t i = 0; i < kExpectedReloadsUrgent2; ++i) {
    tab_stats_tracker_->DiscardedStateChange(
        this, LifecycleUnitDiscardReason::URGENT, /*is_discarded=*/false);
  }
  for (size_t i = 0; i < kExpectedReloadsProactive2; ++i) {
    tab_stats_tracker_->DiscardedStateChange(
        this, LifecycleUnitDiscardReason::PROACTIVE, /*is_discarded=*/false);
  }
  for (size_t i = 0; i < kExpectedReloadsSuggested2; ++i) {
    tab_stats_tracker_->DiscardedStateChange(
        this, LifecycleUnitDiscardReason::SUGGESTED, /*is_discarded=*/false);
  }
  for (size_t i = 0; i < kExpectedReloadsFrozenWithGrowingMemory2; ++i) {
    tab_stats_tracker_->DiscardedStateChange(
        this, LifecycleUnitDiscardReason::FROZEN_WITH_GROWING_MEMORY,
        /*is_discarded=*/false);
  }

  // Triggers the daily event again.
  tab_stats_tracker_->TriggerDailyEvent();

  // Checks that the histograms have been properly updated.
  ExpectBucketedSample(
      UmaStatsReportingDelegate::kDailyDiscardsExternalHistogramName,
      kExpectedDiscardsExternal2, 1);
  ExpectBucketedSample(
      UmaStatsReportingDelegate::kDailyDiscardsUrgentHistogramName,
      kExpectedDiscardsUrgent2, 1);
  ExpectBucketedSample(
      UmaStatsReportingDelegate::kDailyDiscardsProactiveHistogramName,
      kExpectedDiscardsProactive2, 1);
  ExpectBucketedSample(
      UmaStatsReportingDelegate::kDailyDiscardsSuggestedHistogramName,
      kExpectedDiscardsSuggested2, 1);
  ExpectBucketedSample(UmaStatsReportingDelegate::
                           kDailyDiscardsFrozenWithGrowingMemoryHistogramName,
                       kExpectedDiscardsFrozenWithGrowingMemory2, 1);
  ExpectBucketedSample(
      UmaStatsReportingDelegate::kDailyReloadsExternalHistogramName,
      kExpectedReloadsExternal2, 1);
  ExpectBucketedSample(
      UmaStatsReportingDelegate::kDailyReloadsUrgentHistogramName,
      kExpectedReloadsUrgent2, 1);
  ExpectBucketedSample(
      UmaStatsReportingDelegate::kDailyReloadsProactiveHistogramName,
      kExpectedReloadsProactive2, 1);
  ExpectBucketedSample(
      UmaStatsReportingDelegate::kDailyReloadsSuggestedHistogramName,
      kExpectedReloadsSuggested2, 1);
  ExpectBucketedSample(UmaStatsReportingDelegate::
                           kDailyReloadsFrozenWithGrowingMemoryHistogramName,
                       kExpectedReloadsFrozenWithGrowingMemory2, 1);
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(TabStatsTrackerTest, HeartbeatMetrics) {
#if !BUILDFLAG(IS_ANDROID)
  size_t expected_split_tab_count = 2;
  tab_stats_tracker_->CreateSplitTab(expected_split_tab_count / 2, this,
                                     tab_strip_modifier_.get());
#endif
  size_t expected_tab_count =
      tab_stats_tracker_->AddTabs(12, this, tab_strip_modifier_.get());
  size_t expected_window_count = tab_stats_tracker_->AddWindows(5);

  tab_stats_tracker_->OnHeartbeatEvent();

  ExpectBucketedSample(UmaStatsReportingDelegate::kTabCountHistogramName,
                       expected_tab_count, 1);
  ExpectBucketedSample(UmaStatsReportingDelegate::kTabCount2HistogramName,
                       expected_tab_count, 1);
#if !BUILDFLAG(IS_ANDROID)
  ExpectBucketedSample(
      base::StrCat(
          {UmaStatsReportingDelegate::kTabCountHistogramName, ".SplitTabs"}),
      expected_split_tab_count, 1);

  ExpectBucketedSample(
      base::StrCat({UmaStatsReportingDelegate::kTabCountHistogramName,
                    ".HorizontalTabStrip"}),
      expected_tab_count, 1);
#endif
  ExpectBucketedSample(UmaStatsReportingDelegate::kWindowCountHistogramName,
                       expected_window_count, 1);
#if BUILDFLAG(IS_ANDROID)
  // On Android, `AddWindows()` only mutates `TabStatsDataStore` directly,
  // whereas `kWindowCount2HistogramName` scans active standard `TabModel`s in
  // `TabModelList` (`test_tab_model_`).
  ExpectBucketedSample(UmaStatsReportingDelegate::kWindowCount2HistogramName, 1,
                       1);
#else
  ExpectBucketedSample(UmaStatsReportingDelegate::kWindowCount2HistogramName,
                       expected_window_count, 1);
#endif

  expected_tab_count =
      tab_stats_tracker_->RemoveTabs(4, tab_strip_modifier_.get());
  expected_window_count = tab_stats_tracker_->RemoveWindows(3);

  tab_stats_tracker_->OnHeartbeatEvent();

  ExpectBucketedSample(UmaStatsReportingDelegate::kTabCount2HistogramName,
                       expected_tab_count, 1);
  ExpectBucketedSample(UmaStatsReportingDelegate::kWindowCountHistogramName,
                       expected_window_count, 1);
#if BUILDFLAG(IS_ANDROID)
  ExpectBucketedSample(UmaStatsReportingDelegate::kWindowCount2HistogramName, 1,
                       2);
#else
  ExpectBucketedSample(UmaStatsReportingDelegate::kWindowCount2HistogramName,
                       expected_window_count, 1);
#endif
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(TabStatsTrackerTest, HeartbeatMetricsPinnedTabs) {
  tab_stats_tracker_->AddTabs(5, this, tab_strip_modifier_.get());

  tab_strip_model_->SetTabPinned(0, true);
  tab_strip_model_->SetTabPinned(1, true);
  size_t expected_pinned_tab_count = 2;

  tab_stats_tracker_->OnHeartbeatEvent();

  ExpectBucketedSample(
      base::StrCat({UmaStatsReportingDelegate::kPinnedTabCountHistogramName,
                    ".HorizontalTabStrip"}),
      expected_pinned_tab_count, 1);
}

TEST_F(TabStatsTrackerTest, HeartbeatMetricsWithVerticalTabs) {
  tabs::VerticalTabStripStateController::From(&mock_browser_window_interface_)
      ->SetVerticalTabsEnabled(true);

  size_t expected_tab_count =
      tab_stats_tracker_->AddTabs(12, this, tab_strip_modifier_.get());

  tab_stats_tracker_->OnHeartbeatEvent();

  ExpectBucketedSample(
      base::StrCat({UmaStatsReportingDelegate::kTabCountHistogramName,
                    ".VerticalTabStrip"}),
      expected_tab_count, 1);
}

TEST_F(TabStatsTrackerTest, HeartbeatMetricsWithVerticalTabsCollapseState) {
  auto* controller = tabs::VerticalTabStripStateController::From(
      &mock_browser_window_interface_);
  tabs::TestVerticalTabStripStateControllerDelegate delegate;
  controller->SetDelegate(&delegate);
  controller->SetVerticalTabsEnabled(true);

  // Default is not collapsed (Expanded).
  EXPECT_FALSE(controller->IsCollapsed());
  tab_stats_tracker_->OnHeartbeatEvent();
  histogram_tester_.ExpectUniqueSample(
      UmaStatsReportingDelegate::kVerticalTabStripCollapseStateHistogramName,
      VerticalTabStripCollapseState::kExpanded, 1);

  // Collapse it.
  controller->RequestCollapse(true);
  tab_stats_tracker_->OnHeartbeatEvent();
  histogram_tester_.ExpectBucketCount(
      UmaStatsReportingDelegate::kVerticalTabStripCollapseStateHistogramName,
      VerticalTabStripCollapseState::kCollapsed, 1);

  // Disable vertical tabs.
  controller->SetVerticalTabsEnabled(false);
  tab_stats_tracker_->OnHeartbeatEvent();
  // No new sample for the collapse state.
  histogram_tester_.ExpectTotalCount(
      UmaStatsReportingDelegate::kVerticalTabStripCollapseStateHistogramName,
      2);

  controller->SetDelegate(nullptr);
}

TEST_F(TabStatsTrackerTest, HeartbeatMetricsFocusMode) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kTabGroupsFocusing);

  tab_stats_tracker_->AddTabs(3, this, tab_strip_modifier_.get());

  // Initially not in focus mode.
  EXPECT_FALSE(tab_strip_model_->GetFocusedGroup().has_value());
  tab_stats_tracker_->OnHeartbeatEvent();
  histogram_tester_.ExpectUniqueSample(
      UmaStatsReportingDelegate::kFocusModeIsActiveHistogramName, false, 1);

  // Group tabs and focus the group.
  tab_groups::TabGroupId group_id = tab_strip_model_->AddToNewGroup({0, 1});
  tab_strip_model_->EnterFocusMode(group_id);
  EXPECT_EQ(group_id, tab_strip_model_->GetFocusedGroup());

  tab_stats_tracker_->OnHeartbeatEvent();
  histogram_tester_.ExpectBucketCount(
      UmaStatsReportingDelegate::kFocusModeIsActiveHistogramName, true, 1);
  histogram_tester_.ExpectTotalCount(
      UmaStatsReportingDelegate::kFocusModeIsActiveHistogramName, 2);

  // Unfocus the group.
  tab_strip_model_->ExitFocusMode();
  EXPECT_FALSE(tab_strip_model_->GetFocusedGroup().has_value());

  tab_stats_tracker_->OnHeartbeatEvent();
  histogram_tester_.ExpectBucketCount(
      UmaStatsReportingDelegate::kFocusModeIsActiveHistogramName, false, 2);
  histogram_tester_.ExpectTotalCount(
      UmaStatsReportingDelegate::kFocusModeIsActiveHistogramName, 3);
}
#endif

TEST_F(TabStatsTrackerTest, VideoPlayingInTab) {
  content::WebContentsTester* const contents_tester =
      content::WebContentsTester::For(web_contents());

  constexpr auto kStoppedReason =
      content::WebContentsObserver::MediaStoppedReason::kReachedEndOfStream;

  const content::MediaPlayerId video_player_id0(
      web_contents()->GetPrimaryMainFrame()->GetGlobalId(), 0);
  const content::WebContentsObserver::MediaPlayerInfo video_player_info0(
      /*has_video=*/true, /*has_audio=*/true);

  const content::MediaPlayerId video_player_id1(
      web_contents()->GetPrimaryMainFrame()->GetGlobalId(), 1);
  const content::WebContentsObserver::MediaPlayerInfo video_player_info1(
      /*has_video=*/true, /*has_audio=*/false);

  const content::MediaPlayerId audio_video_player_id(
      web_contents()->GetPrimaryMainFrame()->GetGlobalId(), 2);
  content::WebContentsObserver::MediaPlayerInfo audio_video_player_info(
      /*has_video=*/false, /*has_audio=*/true);

  TestTabStatsObserver tab_stats_observer(*tab_stats_tracker_);

  tab_stats_tracker_->OnInitialOrInsertedTab(web_contents());

  content::WebContentsObserver* const observer =
      tab_stats_tracker_->GetWebContentsUsageObserverForTesting(web_contents());
  ASSERT_NE(observer, nullptr);

  EXPECT_FALSE(tab_stats_observer.is_video_playing_in_tab());

  observer->MediaMetadataChanged(video_player_info0, video_player_id0);
  observer->MediaMetadataChanged(video_player_info1, video_player_id1);
  observer->MediaMetadataChanged(audio_video_player_info,
                                 audio_video_player_id);
  EXPECT_FALSE(tab_stats_observer.is_video_playing_in_tab());

  observer->MediaStartedPlaying(audio_video_player_info, audio_video_player_id);
  EXPECT_FALSE(tab_stats_observer.is_video_playing_in_tab())
      << "Only audio is playing";

  contents_tester->SetCurrentlyPlayingVideoCount(1);
  observer->MediaStartedPlaying(video_player_info0, video_player_id0);
  EXPECT_TRUE(tab_stats_observer.is_video_playing_in_tab())
      << "One video is playing";

  contents_tester->SetCurrentlyPlayingVideoCount(2);
  observer->MediaStartedPlaying(video_player_info1, video_player_id1);
  EXPECT_TRUE(tab_stats_observer.is_video_playing_in_tab())
      << "Two videos are playing";

  contents_tester->SetCurrentlyPlayingVideoCount(1);
  observer->MediaStoppedPlaying(video_player_info1, video_player_id1,
                                kStoppedReason);
  EXPECT_TRUE(tab_stats_observer.is_video_playing_in_tab())
      << "One video is playing";

  contents_tester->SetCurrentlyPlayingVideoCount(0);
  observer->MediaStoppedPlaying(video_player_info0, video_player_id0,
                                kStoppedReason);
  EXPECT_FALSE(tab_stats_observer.is_video_playing_in_tab())
      << "No video is playing";

  audio_video_player_info.has_video = true;
  contents_tester->SetCurrentlyPlayingVideoCount(1);
  observer->MediaMetadataChanged(audio_video_player_info,
                                 audio_video_player_id);
  EXPECT_TRUE(tab_stats_observer.is_video_playing_in_tab())
      << "A video track was added to a player that was playing";

  audio_video_player_info.has_video = false;
  contents_tester->SetCurrentlyPlayingVideoCount(0);
  observer->MediaMetadataChanged(audio_video_player_info,
                                 audio_video_player_id);
  EXPECT_FALSE(tab_stats_observer.is_video_playing_in_tab())
      << "The video track was removed";

  observer->MediaStoppedPlaying(audio_video_player_info, audio_video_player_id,
                                kStoppedReason);
  EXPECT_FALSE(tab_stats_observer.is_video_playing_in_tab())
      << "No video is playing";
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(TabStatsTrackerTest, RecordKeyboardTabSwitchModeDaily) {
  base::HistogramTester histogram_tester;

  // Add a tab to make sure the profile is considered active and the daily
  // event triggers (ReportDailyMetrics returns early if max tab count is 0).
  tab_stats_tracker_->AddTabs(1, this, tab_strip_modifier_.get());

  // Set the preference to true (MRU).
  profile()->GetPrefs()->SetBoolean(prefs::kCtrlTabMru, true);

  // Trigger the daily event.
  tab_stats_tracker_->TriggerDailyEvent();

  histogram_tester.ExpectUniqueSample(
      UmaStatsReportingDelegate::kKeyboardTabSwitchModeHistogramName,
      static_cast<int>(UmaStatsReportingDelegate::KeyboardTabSwitchMode::kMRU),
      1);

  // Set the preference to false (Standard).
  profile()->GetPrefs()->SetBoolean(prefs::kCtrlTabMru, false);

  // Trigger the daily event again.
  tab_stats_tracker_->TriggerDailyEvent();

  histogram_tester.ExpectBucketCount(
      UmaStatsReportingDelegate::kKeyboardTabSwitchModeHistogramName,
      static_cast<int>(
          UmaStatsReportingDelegate::KeyboardTabSwitchMode::kStandard),
      1);
  histogram_tester.ExpectTotalCount(
      UmaStatsReportingDelegate::kKeyboardTabSwitchModeHistogramName, 2);
}
#endif

#if BUILDFLAG(IS_ANDROID)
TEST_F(TabStatsTrackerTest,
       HeartbeatMetricsAndroidFrozenHeadlessAndBackgroundState) {
  // `test_tab_model_` starts active with 1 live tab. Add 1 more live tab and 3
  // frozen tabs (`web_contents == nullptr`) for 5 open tabs in the window.
  test_tab_model_->AddEmptyTab(1);
  for (size_t i = 0; i < 3; ++i) {
    test_tab_model_->AddTabFromWebContents(/*web_contents=*/nullptr, 2 + i);
  }

  // Add a `kHeadless` model with 4 frozen tabs, an unassociated inactive empty
  // `kStandard` model (e.g., unused regular model in a dedicated OTR window),
  // and an empty regular model in an Incognito Custom Tab. All three inflate
  // legacy `Tabs.WindowCount` but must be excluded from `Tabs.WindowCount2` and
  // `Tabs.TabCount2`.
  OwningTestTabModel headless_model(profile(),
                                    chrome::android::ActivityType::kTabbed,
                                    TabModel::TabModelType::kHeadless);
  for (size_t i = 0; i < 4; ++i) {
    headless_model.AddTabFromWebContents(/*web_contents=*/nullptr, i);
  }
  OwningTestTabModel unused_empty_model(profile());
  OwningTestTabModel empty_incognito_cct_regular_model(
      profile(), chrome::android::ActivityType::kCustomTab,
      TabModel::TabModelType::kStandard,
      chrome::android::CustomTabProfileType::kIncognito);
  empty_incognito_cct_regular_model.SetIsActiveModel(true);

  {
    base::HistogramTester histogram_tester;
    tab_stats_tracker_->OnHeartbeatEvent();

    histogram_tester.ExpectUniqueSample(
        UmaStatsReportingDelegate::kWindowCountHistogramName, 4, 1);
    histogram_tester.ExpectUniqueSample(
        UmaStatsReportingDelegate::kTabCountHistogramName, 2, 1);
    histogram_tester.ExpectUniqueSample(
        UmaStatsReportingDelegate::kWindowCount2HistogramName, 1, 1);
    histogram_tester.ExpectUniqueSample(
        UmaStatsReportingDelegate::kTabCount2HistogramName, 5, 1);
  }

  // Closing all tabs while keeping `test_tab_model_` active (empty Tab Switcher
  // in an open window) still reports 1 window and 0 tabs.
  test_tab_model_->ForceCloseAllTabs();
  {
    base::HistogramTester histogram_tester;
    tab_stats_tracker_->OnHeartbeatEvent();

    histogram_tester.ExpectUniqueSample(
        UmaStatsReportingDelegate::kWindowCount2HistogramName, 1, 1);
    histogram_tester.ExpectUniqueSample(
        UmaStatsReportingDelegate::kTabCount2HistogramName, 0, 1);
  }

  // Once the last active browser window is closed (`window_count == 0`),
  // `*Count2` heartbeat metrics are suppressed.
  ResetMainAndroidTabModel();
  {
    base::HistogramTester histogram_tester;
    tab_stats_tracker_->OnHeartbeatEvent();

    histogram_tester.ExpectUniqueSample(
        UmaStatsReportingDelegate::kWindowCountHistogramName, 3, 1);
    histogram_tester.ExpectTotalCount(
        UmaStatsReportingDelegate::kWindowCount2HistogramName, 0);
    histogram_tester.ExpectTotalCount(
        UmaStatsReportingDelegate::kTabCount2HistogramName, 0);
  }
}

TEST_F(TabStatsTrackerTest,
       HeartbeatMetricsDeduplicatesModelsViaWebContentsTopLevelWindowFallback) {
  ResetMainAndroidTabModel();

  auto scoped_window = ui::WindowAndroid::CreateForTesting();

  // Attach regular and OTR models without `BrowserWindowInterface` associations
  // to the same `ui::WindowAndroid` via their tabs' native views.
  OwningTestTabModel regular_model(profile());
  regular_model.SetIsActiveModel(true);
  TabAndroid* regular_tab = regular_model.AddEmptyTab(0);
  scoped_window->get()->AddChild(regular_tab->web_contents()->GetNativeView());

  OwningTestTabModel incognito_model(
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true));
  TabAndroid* incognito_tab = incognito_model.AddEmptyTab(0);
  scoped_window->get()->AddChild(
      incognito_tab->web_contents()->GetNativeView());

  base::HistogramTester histogram_tester;
  tab_stats_tracker_->OnHeartbeatEvent();

  histogram_tester.ExpectUniqueSample(
      UmaStatsReportingDelegate::kWindowCountHistogramName, 2, 1);
  histogram_tester.ExpectUniqueSample(
      UmaStatsReportingDelegate::kWindowCount2HistogramName, 1, 1);
  histogram_tester.ExpectUniqueSample(
      UmaStatsReportingDelegate::kTabCount2HistogramName, 2, 1);

  regular_tab->web_contents()->GetNativeView()->RemoveFromParent();
  incognito_tab->web_contents()->GetNativeView()->RemoveFromParent();
}
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace metrics
