// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/resource_coordinator/tab_lifecycle_unit_source.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/byte_size.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/performance_manager/public/user_tuning/user_performance_tuning_manager.h"
#include "chrome/browser/resource_coordinator/lifecycle_unit.h"
#include "chrome/browser/resource_coordinator/lifecycle_unit_observer.h"
#include "chrome/browser/resource_coordinator/lifecycle_unit_source_observer.h"
#include "chrome/browser/resource_coordinator/tab_helper.h"
#include "chrome/browser/resource_coordinator/tab_lifecycle_unit.h"
#include "chrome/browser/resource_coordinator/tab_load_tracker.h"
#include "chrome/browser/resource_coordinator/tab_manager.h"
#include "chrome/browser/resource_coordinator/test_lifecycle_unit.h"
#include "chrome/browser/resource_coordinator/time.h"
#include "chrome/browser/resource_coordinator/utils.h"
#include "chrome/browser/ui/recently_audible_helper.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/performance_manager/public/performance_manager.h"
#include "components/performance_manager/test_support/graph_impl.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_process_host_observer.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/content_features.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/mock_web_contents_observer.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace resource_coordinator {

namespace {

using ::testing::_;

constexpr base::TimeDelta kShortDelay = base::Seconds(1);

using PreDiscardResourceUsage = performance_manager::user_tuning::
    UserPerformanceTuningManager::PreDiscardResourceUsage;

class MockLifecycleUnitSourceObserver : public LifecycleUnitSourceObserver {
 public:
  MockLifecycleUnitSourceObserver() = default;

  MockLifecycleUnitSourceObserver(const MockLifecycleUnitSourceObserver&) =
      delete;
  MockLifecycleUnitSourceObserver& operator=(
      const MockLifecycleUnitSourceObserver&) = delete;

  MOCK_METHOD1(OnLifecycleUnitCreated, void(LifecycleUnit*));
};

class MockLifecycleUnitObserver : public LifecycleUnitObserver {
 public:
  MockLifecycleUnitObserver() = default;

  MockLifecycleUnitObserver(const MockLifecycleUnitObserver&) = delete;
  MockLifecycleUnitObserver& operator=(const MockLifecycleUnitObserver&) =
      delete;

  // Invokes the mock method with the new state and discard reason as extra
  // parameters, so they can be easily matched by gmock.
  void OnLifecycleUnitStateChanged(LifecycleUnit* lifecycle_unit,
                                   LifecycleUnitState last_state) override {
    MockOnLifecycleUnitStateChanged(lifecycle_unit, last_state,
                                    lifecycle_unit->GetState(),
                                    lifecycle_unit->GetDiscardReason());
  }

  MOCK_METHOD(void,
              MockOnLifecycleUnitStateChanged,
              (LifecycleUnit * lifecycle_unit,
               mojom::LifecycleUnitState previous_state,
               mojom::LifecycleUnitState new_state,
               LifecycleUnitDiscardReason discard_reason),
              ());
  MOCK_METHOD(void,
              OnLifecycleUnitDestroyed,
              (LifecycleUnit * lifecycle_unit),
              (override));
};

bool IsFocused(LifecycleUnit* lifecycle_unit) {
  return lifecycle_unit->GetLastFocusedTimeTicks() == base::TimeTicks::Max();
}

class TabLifecycleUnitSourceTest : public ChromeRenderViewHostTestHarness {
 public:
  TabLifecycleUnitSourceTest(const TabLifecycleUnitSourceTest&) = delete;
  TabLifecycleUnitSourceTest& operator=(const TabLifecycleUnitSourceTest&) =
      delete;

 protected:
  TabLifecycleUnitSourceTest()
      : ChromeRenderViewHostTestHarness(
            base::test::SingleThreadTaskEnvironment::TimeSource::MOCK_TIME) {
    task_runner_ = task_environment()->GetMainThreadTaskRunner();
  }

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    // Force TabManager/TabLifecycleUnitSource creation.
    g_browser_process->GetTabManager();

    source_ = GetTabLifecycleUnitSource();
    source_->AddObserver(&source_observer_);
    source_->AddLifecycleObserver(&tab_observer_);

    tab_strip_model_ =
        std::make_unique<TabStripModel>(&tab_strip_model_delegate_, profile());
    tab_strip_model_->AddObserver(source_);
  }

  void TearDown() override {
    // Don't observe OnLifecycleUnitDestroyed notifications after the test.
    source_->RemoveLifecycleObserver(&tab_observer_);

    focused_tab_strip_model_override_.RunAndReset();
    tab_strip_model_->CloseAllTabs();
    tab_strip_model_.reset();
    DeleteContents();

    task_environment()->RunUntilIdle();
    TearDownBeforeHarness();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  // Subclasses can override this to tear down resources (such as a custom
  // RenderProcessHostFactory) after WebContents are destroyed and tasks are
  // flushed, but before the harness destroys BrowserContext and the task
  // environment.
  virtual void TearDownBeforeHarness() {}

  // If |focus_tab_strip| is true, focuses the tab strip. Then, appends 2 tabs
  // to the tab strip and returns the associated LifecycleUnits via
  // |first_lifecycle_unit| and |second_lifecycle_unit|. The first tab is
  // background and the second tab is active.
  void CreateTwoTabs(bool focus_tab_strip,
                     LifecycleUnit** first_lifecycle_unit,
                     LifecycleUnit** second_lifecycle_unit) {
    if (focus_tab_strip) {
      focused_tab_strip_model_override_ =
          source_->SetFocusedTabStripModelForTesting(tab_strip_model_.get());
    }

    // Add a foreground tab to the tab strip.
    task_environment()->FastForwardBy(kShortDelay);
    auto time_before_first_tab = NowTicks();
    EXPECT_CALL(source_observer_, OnLifecycleUnitCreated(_))
        .WillOnce([&](LifecycleUnit* lifecycle_unit) {
          *first_lifecycle_unit = lifecycle_unit;

          if (focus_tab_strip) {
            EXPECT_TRUE(IsFocused(*first_lifecycle_unit));
          } else {
            EXPECT_EQ(time_before_first_tab,
                      (*first_lifecycle_unit)->GetLastFocusedTimeTicks());
          }
        });
    std::unique_ptr<content::WebContents> first_web_contents =
        CreateAndNavigateWebContents();
    content::WebContents* raw_first_web_contents = first_web_contents.get();
    tab_strip_model_->AppendWebContents(std::move(first_web_contents), true);
    ::testing::Mock::VerifyAndClear(&source_observer_);
    EXPECT_TRUE(source_->GetTabLifecycleUnitExternal(raw_first_web_contents));
    base::RepeatingClosure run_loop_cb = base::BindRepeating(
        &base::test::SingleThreadTaskEnvironment::RunUntilIdle,
        base::Unretained(task_environment()));

    // Add another foreground tab to the focused tab strip.
    task_environment()->FastForwardBy(kShortDelay);
    auto time_before_second_tab = NowTicks();
    EXPECT_CALL(source_observer_, OnLifecycleUnitCreated(_))
        .WillOnce([&](LifecycleUnit* lifecycle_unit) {
          *second_lifecycle_unit = lifecycle_unit;

          if (focus_tab_strip) {
            EXPECT_EQ(time_before_second_tab,
                      (*first_lifecycle_unit)->GetLastFocusedTimeTicks());
            EXPECT_TRUE(IsFocused(*second_lifecycle_unit));
          } else {
            EXPECT_EQ(time_before_first_tab,
                      (*first_lifecycle_unit)->GetLastFocusedTimeTicks());
            EXPECT_EQ(time_before_second_tab,
                      (*second_lifecycle_unit)->GetLastFocusedTimeTicks());
          }
        });
    std::unique_ptr<content::WebContents> second_web_contents =
        CreateAndNavigateWebContents();
    content::WebContents* raw_second_web_contents = second_web_contents.get();
    tab_strip_model_->AppendWebContents(std::move(second_web_contents), true);
    ::testing::Mock::VerifyAndClear(&source_observer_);
    EXPECT_TRUE(source_->GetTabLifecycleUnitExternal(raw_second_web_contents));

    // TabStripModel doesn't update the visibility of its WebContents by itself.
    raw_first_web_contents->WasHidden();
  }

  void TestAppendTabsToTabStrip(bool focus_tab_strip) {
    LifecycleUnit* first_lifecycle_unit = nullptr;
    LifecycleUnit* second_lifecycle_unit = nullptr;
    CreateTwoTabs(focus_tab_strip, &first_lifecycle_unit,
                  &second_lifecycle_unit);

    const base::TimeTicks first_tab_last_focused_time =
        first_lifecycle_unit->GetLastFocusedTimeTicks();
    const base::TimeTicks second_tab_last_focused_time =
        second_lifecycle_unit->GetLastFocusedTimeTicks();

    // Add a background tab to the focused tab strip.
    task_environment()->FastForwardBy(kShortDelay);
    LifecycleUnit* third_lifecycle_unit = nullptr;
    EXPECT_CALL(source_observer_, OnLifecycleUnitCreated(_))
        .WillOnce([&](LifecycleUnit* lifecycle_unit) {
          third_lifecycle_unit = lifecycle_unit;

          if (focus_tab_strip) {
            EXPECT_EQ(first_tab_last_focused_time,
                      first_lifecycle_unit->GetLastFocusedTimeTicks());
            EXPECT_TRUE(IsFocused(second_lifecycle_unit));
          } else {
            EXPECT_EQ(first_tab_last_focused_time,
                      first_lifecycle_unit->GetLastFocusedTimeTicks());
            EXPECT_EQ(second_tab_last_focused_time,
                      second_lifecycle_unit->GetLastFocusedTimeTicks());
          }
          EXPECT_EQ(NowTicks(),
                    third_lifecycle_unit->GetLastFocusedTimeTicks());
        });
    std::unique_ptr<content::WebContents> third_web_contents =
        CreateAndNavigateWebContents();
    content::WebContents* raw_third_web_contents = third_web_contents.get();
    tab_strip_model_->AppendWebContents(std::move(third_web_contents), false);
    ::testing::Mock::VerifyAndClear(&source_observer_);
    EXPECT_TRUE(source_->GetTabLifecycleUnitExternal(raw_third_web_contents));

    // Expect notifications when tabs are closed.
    CloseTabsAndExpectNotifications(
        tab_strip_model_.get(),
        {first_lifecycle_unit, second_lifecycle_unit, third_lifecycle_unit});
  }

  void CloseTabsAndExpectNotifications(
      TabStripModel* tab_strip_model,
      std::vector<LifecycleUnit*> lifecycle_units) {
    for (LifecycleUnit* lifecycle_unit : lifecycle_units) {
      EXPECT_CALL(tab_observer_, OnLifecycleUnitDestroyed(lifecycle_unit));
    }
    tab_strip_model->CloseAllTabs();
  }

  void DiscardAndAttachTabHelpers(LifecycleUnit* lifecycle_unit) {}

  void DetachWebContentsTest(LifecycleUnitDiscardReason reason) {
    LifecycleUnit* first_lifecycle_unit = nullptr;
    LifecycleUnit* second_lifecycle_unit = nullptr;
    CreateTwoTabs(true /* focus_tab_strip */, &first_lifecycle_unit,
                  &second_lifecycle_unit);

    // Detach the non-active tab. Verify that it can no longer be discarded.
    std::unique_ptr<tabs::TabModel> detached_tab =
        tab_strip_model_->DetachTabAtForInsertion(0);
    EXPECT_FALSE(first_lifecycle_unit->Discard(reason));

    // Create a second tab strip.
    TestTabStripModelDelegate other_tab_strip_model_delegate;
    TabStripModel other_tab_strip_model(&other_tab_strip_model_delegate,
                                        profile());
    other_tab_strip_model.AddObserver(source_);

    // Make sure that the second tab strip has a foreground tab.
    LifecycleUnit* third_lifecycle_unit = nullptr;
    EXPECT_CALL(source_observer_, OnLifecycleUnitCreated(_))
        .WillOnce([&](LifecycleUnit* unit) { third_lifecycle_unit = unit; });
    other_tab_strip_model.AppendWebContents(CreateTestWebContents(),
                                            /*foreground=*/true);
    ::testing::Mock::VerifyAndClear(&source_observer_);

    // Insert the tab into the second tab strip without focusing it. Verify that
    // it can be discarded.
    other_tab_strip_model.AppendTab(std::move(detached_tab), false);

    EXPECT_EQ(LifecycleUnitState::ACTIVE, first_lifecycle_unit->GetState());
    EXPECT_CALL(tab_observer_,
                MockOnLifecycleUnitStateChanged(
                    first_lifecycle_unit, ::mojom::LifecycleUnitState::ACTIVE,
                    ::mojom::LifecycleUnitState::DISCARDED, reason));
    EXPECT_TRUE(first_lifecycle_unit->Discard(reason));

    ::testing::Mock::VerifyAndClear(&tab_observer_);

    // Expect notifications when the tabs are closed.
    CloseTabsAndExpectNotifications(
        &other_tab_strip_model, {first_lifecycle_unit, third_lifecycle_unit});
  }

  void DiscardTest(LifecycleUnitDiscardReason reason) {
    const base::TimeTicks kDummyLastActiveTime =
        base::TimeTicks() + kShortDelay;

    LifecycleUnit* background_lifecycle_unit = nullptr;
    LifecycleUnit* foreground_lifecycle_unit = nullptr;
    CreateTwoTabs(true /* focus_tab_strip */, &background_lifecycle_unit,
                  &foreground_lifecycle_unit);
    content::WebContents* initial_web_contents =
        tab_strip_model_->GetWebContentsAt(0);
    content::WebContentsTester::For(initial_web_contents)
        ->SetLastActiveTimeTicks(kDummyLastActiveTime);

    // Discard the tab.
    EXPECT_EQ(LifecycleUnitState::ACTIVE,
              background_lifecycle_unit->GetState());
    EXPECT_CALL(tab_observer_,
                MockOnLifecycleUnitStateChanged(
                    _, ::mojom::LifecycleUnitState::ACTIVE,
                    ::mojom::LifecycleUnitState::DISCARDED, reason));
    background_lifecycle_unit->Discard(reason);
    ::testing::Mock::VerifyAndClear(&tab_observer_);

    EXPECT_NE(initial_web_contents, tab_strip_model_->GetWebContentsAt(0));
    EXPECT_FALSE(tab_strip_model_->GetWebContentsAt(0)
                     ->GetController()
                     .GetPendingEntry());
    EXPECT_EQ(kDummyLastActiveTime,
              tab_strip_model_->GetWebContentsAt(0)->GetLastActiveTimeTicks());

    focused_tab_strip_model_override_.RunAndReset();
  }

  void DiscardAndActivateTest(LifecycleUnitDiscardReason reason) {
    LifecycleUnit* background_lifecycle_unit = nullptr;
    LifecycleUnit* foreground_lifecycle_unit = nullptr;
    CreateTwoTabs(true /* focus_tab_strip */, &background_lifecycle_unit,
                  &foreground_lifecycle_unit);
    content::WebContents* initial_web_contents =
        tab_strip_model_->GetWebContentsAt(0);

    // Discard the tab.
    EXPECT_EQ(LifecycleUnitState::ACTIVE,
              background_lifecycle_unit->GetState());
    EXPECT_CALL(tab_observer_,
                MockOnLifecycleUnitStateChanged(
                    _, ::mojom::LifecycleUnitState::ACTIVE,
                    ::mojom::LifecycleUnitState::DISCARDED, reason));
    background_lifecycle_unit->Discard(reason);
    ::testing::Mock::VerifyAndClear(&tab_observer_);

    EXPECT_NE(initial_web_contents, tab_strip_model_->GetWebContentsAt(0));
    EXPECT_FALSE(tab_strip_model_->GetWebContentsAt(0)
                     ->GetController()
                     .GetPendingEntry());

    // Focus the tab. Expect the state to be ACTIVE.
    EXPECT_CALL(tab_observer_,
                MockOnLifecycleUnitStateChanged(
                    _, ::mojom::LifecycleUnitState::DISCARDED,
                    ::mojom::LifecycleUnitState::ACTIVE, reason));
    tab_strip_model_->ActivateTabAt(
        0, TabStripUserGestureDetails(
               TabStripUserGestureDetails::GestureType::kOther));
    ::testing::Mock::VerifyAndClear(&tab_observer_);
    EXPECT_EQ(LifecycleUnitState::ACTIVE,
              background_lifecycle_unit->GetState());
    EXPECT_TRUE(tab_strip_model_->GetWebContentsAt(0)
                    ->GetController()
                    .GetPendingEntry());
  }

  void DiscardAndActivateSplitTest(LifecycleUnitDiscardReason reason) {
    LifecycleUnit* first_lifecycle_unit = nullptr;
    LifecycleUnit* second_lifecycle_unit = nullptr;
    CreateTwoTabs(true /* focus_tab_strip */, &first_lifecycle_unit,
                  &second_lifecycle_unit);

    content::WebContents* initial_first_web_contents =
        tab_strip_model_->GetWebContentsAt(0);
    content::WebContents* initial_second_web_contents =
        tab_strip_model_->GetWebContentsAt(1);

    // Combine the first and second tabs into a split tab.
    tab_strip_model_->AddToNewSplit(
        {0}, split_tabs::SplitTabVisualData(),
        split_tabs::SplitTabCreatedSource::kToolbarButton);

    // Add a third foreground tab to the focused tab strip.
    task_environment()->FastForwardBy(kShortDelay);
    LifecycleUnit* third_lifecycle_unit = nullptr;
    EXPECT_CALL(source_observer_, OnLifecycleUnitCreated(_))
        .WillOnce([&](LifecycleUnit* lifecycle_unit) {
          third_lifecycle_unit = lifecycle_unit;
        });
    std::unique_ptr<content::WebContents> third_web_contents =
        CreateAndNavigateWebContents();
    content::WebContents* raw_third_web_contents = third_web_contents.get();
    tab_strip_model_->AppendWebContents(std::move(third_web_contents), true);
    ::testing::Mock::VerifyAndClear(&source_observer_);
    EXPECT_TRUE(source_->GetTabLifecycleUnitExternal(raw_third_web_contents));

    // Discard both tabs in the split.
    EXPECT_EQ(LifecycleUnitState::ACTIVE, first_lifecycle_unit->GetState());
    EXPECT_CALL(tab_observer_,
                MockOnLifecycleUnitStateChanged(
                    first_lifecycle_unit, ::mojom::LifecycleUnitState::ACTIVE,
                    ::mojom::LifecycleUnitState::DISCARDED, reason));
    first_lifecycle_unit->Discard(reason);
    ::testing::Mock::VerifyAndClear(&tab_observer_);

    EXPECT_NE(initial_first_web_contents,
              tab_strip_model_->GetWebContentsAt(0));
    EXPECT_FALSE(tab_strip_model_->GetWebContentsAt(0)
                     ->GetController()
                     .GetPendingEntry());

    EXPECT_EQ(LifecycleUnitState::ACTIVE, second_lifecycle_unit->GetState());
    EXPECT_CALL(tab_observer_,
                MockOnLifecycleUnitStateChanged(
                    second_lifecycle_unit, ::mojom::LifecycleUnitState::ACTIVE,
                    ::mojom::LifecycleUnitState::DISCARDED, reason));
    second_lifecycle_unit->Discard(reason);
    ::testing::Mock::VerifyAndClear(&tab_observer_);

    EXPECT_NE(initial_second_web_contents,
              tab_strip_model_->GetWebContentsAt(1));
    EXPECT_FALSE(tab_strip_model_->GetWebContentsAt(1)
                     ->GetController()
                     .GetPendingEntry());

    // Focus the first tab in the split. Expect both tabs' states to be ACTIVE.
    EXPECT_CALL(
        tab_observer_,
        MockOnLifecycleUnitStateChanged(
            first_lifecycle_unit, ::mojom::LifecycleUnitState::DISCARDED,
            ::mojom::LifecycleUnitState::ACTIVE, reason));
    EXPECT_CALL(
        tab_observer_,
        MockOnLifecycleUnitStateChanged(
            second_lifecycle_unit, ::mojom::LifecycleUnitState::DISCARDED,
            ::mojom::LifecycleUnitState::ACTIVE, reason));
    tab_strip_model_->ActivateTabAt(
        0, TabStripUserGestureDetails(
               TabStripUserGestureDetails::GestureType::kOther));
    ::testing::Mock::VerifyAndClear(&tab_observer_);
    EXPECT_EQ(LifecycleUnitState::ACTIVE, first_lifecycle_unit->GetState());
    EXPECT_EQ(LifecycleUnitState::ACTIVE, second_lifecycle_unit->GetState());
    EXPECT_TRUE(tab_strip_model_->GetWebContentsAt(0)
                    ->GetController()
                    .GetPendingEntry());
    EXPECT_TRUE(tab_strip_model_->GetWebContentsAt(1)
                    ->GetController()
                    .GetPendingEntry());

    // Expect notifications when tabs are closed.
    CloseTabsAndExpectNotifications(
        tab_strip_model_.get(),
        {first_lifecycle_unit, second_lifecycle_unit, third_lifecycle_unit});
  }

  void DiscardAndExplicitlyReloadTest(LifecycleUnitDiscardReason reason) {
    LifecycleUnit* background_lifecycle_unit = nullptr;
    LifecycleUnit* foreground_lifecycle_unit = nullptr;
    CreateTwoTabs(true /* focus_tab_strip */, &background_lifecycle_unit,
                  &foreground_lifecycle_unit);
    content::WebContents* initial_web_contents =
        tab_strip_model_->GetWebContentsAt(0);

    // Discard the tab.
    EXPECT_EQ(LifecycleUnitState::ACTIVE,
              background_lifecycle_unit->GetState());
    EXPECT_CALL(tab_observer_,
                MockOnLifecycleUnitStateChanged(
                    _, ::mojom::LifecycleUnitState::ACTIVE,
                    ::mojom::LifecycleUnitState::DISCARDED, reason));
    background_lifecycle_unit->Discard(reason);
    ::testing::Mock::VerifyAndClear(&tab_observer_);

    EXPECT_NE(initial_web_contents, tab_strip_model_->GetWebContentsAt(0));
    EXPECT_FALSE(tab_strip_model_->GetWebContentsAt(0)
                     ->GetController()
                     .GetPendingEntry());

    // Explicitly reload the tab. Expect the state to be ACTIVE.
    EXPECT_CALL(tab_observer_,
                MockOnLifecycleUnitStateChanged(
                    _, ::mojom::LifecycleUnitState::DISCARDED,
                    ::mojom::LifecycleUnitState::ACTIVE, reason));
    tab_strip_model_->GetWebContentsAt(0)->GetController().Reload(
        content::ReloadType::NORMAL, false);
    ::testing::Mock::VerifyAndClear(&tab_observer_);
    EXPECT_EQ(LifecycleUnitState::ACTIVE,
              background_lifecycle_unit->GetState());
    EXPECT_TRUE(tab_strip_model_->GetWebContentsAt(0)
                    ->GetController()
                    .GetPendingEntry());
  }

  raw_ptr<TabLifecycleUnitSource> source_ = nullptr;
  ::testing::StrictMock<MockLifecycleUnitSourceObserver> source_observer_;
  ::testing::StrictMock<MockLifecycleUnitObserver> tab_observer_;
  std::unique_ptr<TabStripModel> tab_strip_model_;
  base::ScopedClosureRunner focused_tab_strip_model_override_;
  scoped_refptr<base::SingleThreadTaskRunner> task_runner_;

  std::unique_ptr<content::WebContents> CreateAndNavigateWebContents() {
    std::unique_ptr<content::WebContents> web_contents =
        CreateTestWebContents();
    // Attach the RC tab helper. In production code the browser
    // WebContentsDelegate takes care of this.
    ResourceCoordinatorTabHelper::CreateForWebContents(web_contents.get());
    // Commit an URL to allow discarding.
    content::WebContentsTester::For(web_contents.get())
        ->NavigateAndCommit(GURL("https://www.example.com"));
    return web_contents;
  }

 private:
  TestTabStripModelDelegate tab_strip_model_delegate_;
  const tabs::TabModel::PreventFeatureInitializationForTesting prevent_;
};

}  // namespace

TEST_F(TabLifecycleUnitSourceTest, AppendTabsToFocusedTabStrip) {
  TestAppendTabsToTabStrip(true /* focus_tab_strip */);
}

TEST_F(TabLifecycleUnitSourceTest, AppendTabsToNonFocusedTabStrip) {
  TestAppendTabsToTabStrip(false /* focus_tab_strip */);
}

TEST_F(TabLifecycleUnitSourceTest, SwitchTabInFocusedTabStrip) {
  LifecycleUnit* first_lifecycle_unit = nullptr;
  LifecycleUnit* second_lifecycle_unit = nullptr;
  CreateTwoTabs(true /* focus_tab_strip */, &first_lifecycle_unit,
                &second_lifecycle_unit);

  // Activate the first tab.
  task_environment()->FastForwardBy(kShortDelay);
  auto time_before_activate = NowTicks();
  tab_strip_model_->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
  EXPECT_TRUE(IsFocused(first_lifecycle_unit));
  EXPECT_EQ(time_before_activate,
            second_lifecycle_unit->GetLastFocusedTimeTicks());

  // Expect notifications when tabs are closed.
  CloseTabsAndExpectNotifications(
      tab_strip_model_.get(), {first_lifecycle_unit, second_lifecycle_unit});
}

TEST_F(TabLifecycleUnitSourceTest, CloseTabInFocusedTabStrip) {
  LifecycleUnit* first_lifecycle_unit = nullptr;
  LifecycleUnit* second_lifecycle_unit = nullptr;
  CreateTwoTabs(true /* focus_tab_strip */, &first_lifecycle_unit,
                &second_lifecycle_unit);

  // Close the second tab. The first tab should be focused.
  task_environment()->FastForwardBy(kShortDelay);
  EXPECT_CALL(tab_observer_, OnLifecycleUnitDestroyed(second_lifecycle_unit));
  tab_strip_model_->CloseWebContentsAt(1, 0);
  ::testing::Mock::VerifyAndClear(&tab_observer_);
  EXPECT_TRUE(IsFocused(first_lifecycle_unit));

  // Expect notifications when tabs are closed.
  CloseTabsAndExpectNotifications(tab_strip_model_.get(),
                                  {first_lifecycle_unit});
}

TEST_F(TabLifecycleUnitSourceTest, DiscardWebContents) {
  LifecycleUnit* first_lifecycle_unit = nullptr;
  LifecycleUnit* second_lifecycle_unit = nullptr;
  CreateTwoTabs(true /* focus_tab_strip */, &first_lifecycle_unit,
                &second_lifecycle_unit);

  // Replace the WebContents in the active tab with a second WebContents. Expect
  // GetTabLifecycleUnitExternal() to return the TabLifecycleUnitExternal when
  // called with the second WebContents as argument.
  content::WebContents* original_web_contents =
      tab_strip_model_->GetWebContentsAt(1);
  TabLifecycleUnitExternal* tab_lifecycle_unit_external =
      source_->GetTabLifecycleUnitExternal(original_web_contents);
  std::unique_ptr<content::WebContents> new_web_contents =
      CreateTestWebContents();
  content::WebContents* raw_new_web_contents = new_web_contents.get();
  std::unique_ptr<content::WebContents> original_web_contents_deleter =
      tab_strip_model_->DiscardWebContents(original_web_contents,
                                           std::move(new_web_contents));
  EXPECT_EQ(original_web_contents, original_web_contents_deleter.get());
  EXPECT_FALSE(source_->GetTabLifecycleUnitExternal(original_web_contents));
  EXPECT_EQ(tab_lifecycle_unit_external,
            source_->GetTabLifecycleUnitExternal(raw_new_web_contents));

  original_web_contents_deleter.reset();

  // Expect notifications when tabs are closed.
  CloseTabsAndExpectNotifications(
      tab_strip_model_.get(), {first_lifecycle_unit, second_lifecycle_unit});
}

// Tracks discard notifications for a tab's WebContents.
class TabDiscardNotificationsObserver : public content::MockWebContentsObserver,
                                        public TabStripModelObserver {
 public:
  TabDiscardNotificationsObserver(TabStripModel* tab_strip_model,
                                  content::WebContents* original_web_contents)
      : content::MockWebContentsObserver(original_web_contents),
        tab_strip_model_(tab_strip_model) {
    tab_strip_model_->AddObserver(this);
  }
  ~TabDiscardNotificationsObserver() override {
    tab_strip_model_->RemoveObserver(this);
  }

  // TabStripModelObserver:
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override {
    CHECK_EQ(change.type(), TabStripModelChange::kReplaced);
    CHECK_EQ(change.GetReplace()->old_contents, web_contents());
    Observe(change.GetReplace()->new_contents);
  }

 private:
  raw_ptr<TabStripModel> tab_strip_model_;
};

TEST_F(TabLifecycleUnitSourceTest, PropagatesWebContentsDiscardNotifications) {
  LifecycleUnit* first_lifecycle_unit = nullptr;
  LifecycleUnit* second_lifecycle_unit = nullptr;
  CreateTwoTabs(true /* focus_tab_strip */, &first_lifecycle_unit,
                &second_lifecycle_unit);

  content::WebContents* original_web_contents =
      tab_strip_model_->GetWebContentsAt(1);
  ::testing::NiceMock<TabDiscardNotificationsObserver>
      tab_discard_notifications_observer(tab_strip_model_.get(),
                                         original_web_contents);
  EXPECT_CALL(tab_discard_notifications_observer, AboutToBeDiscarded(_));
  EXPECT_CALL(tab_discard_notifications_observer, WasDiscarded());
  EXPECT_CALL(tab_observer_, MockOnLifecycleUnitStateChanged(
                                 _, ::mojom::LifecycleUnitState::ACTIVE,
                                 ::mojom::LifecycleUnitState::DISCARDED,
                                 LifecycleUnitDiscardReason::PROACTIVE));
  EXPECT_TRUE(second_lifecycle_unit->Discard(
      LifecycleUnitDiscardReason::PROACTIVE, 100));
}

TEST_F(TabLifecycleUnitSourceTest, UpdateMemorySavingsOnMultipleDiscards) {
  LifecycleUnit* first_lifecycle_unit = nullptr;
  LifecycleUnit* second_lifecycle_unit = nullptr;
  CreateTwoTabs(/*focus_tab_strip=*/true, &first_lifecycle_unit,
                &second_lifecycle_unit);

  // Discard the tab.
  EXPECT_CALL(tab_observer_, MockOnLifecycleUnitStateChanged(
                                 _, ::mojom::LifecycleUnitState::ACTIVE,
                                 ::mojom::LifecycleUnitState::DISCARDED,
                                 LifecycleUnitDiscardReason::PROACTIVE));
  EXPECT_TRUE(second_lifecycle_unit->Discard(
      LifecycleUnitDiscardReason::PROACTIVE, 100));
  ::testing::Mock::VerifyAndClear(&tab_observer_);

  const auto* pre_discard_resource_usage =
      PreDiscardResourceUsage::FromWebContents(
          tab_strip_model_->GetWebContentsAt(1));
  EXPECT_NE(pre_discard_resource_usage, nullptr);
  EXPECT_EQ(pre_discard_resource_usage->memory_footprint_estimate(),
            base::KiB(100));

  // Navigate the tab so that it is no longer discarded.
  EXPECT_CALL(tab_observer_, MockOnLifecycleUnitStateChanged(
                                 _, ::mojom::LifecycleUnitState::DISCARDED,
                                 ::mojom::LifecycleUnitState::ACTIVE,
                                 LifecycleUnitDiscardReason::PROACTIVE));
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://www.example.com"), tab_strip_model_->GetWebContentsAt(1));
  navigation->SetKeepLoading(true);
  navigation->Commit();
  ::testing::Mock::VerifyAndClear(&tab_observer_);

  // Discarding the tab with a different memory usage should update the
  // PreDiscardResourceUsage tab helper.
  EXPECT_CALL(tab_observer_, MockOnLifecycleUnitStateChanged(
                                 _, ::mojom::LifecycleUnitState::ACTIVE,
                                 ::mojom::LifecycleUnitState::DISCARDED,
                                 LifecycleUnitDiscardReason::PROACTIVE));
  EXPECT_TRUE(second_lifecycle_unit->Discard(
      LifecycleUnitDiscardReason::PROACTIVE, 500));
  pre_discard_resource_usage = PreDiscardResourceUsage::FromWebContents(
      tab_strip_model_->GetWebContentsAt(1));
  EXPECT_NE(pre_discard_resource_usage, nullptr);
  EXPECT_EQ(pre_discard_resource_usage->memory_footprint_estimate(),
            base::KiB(500));
  ::testing::Mock::VerifyAndClear(&tab_observer_);

  // Expect notifications when tabs are closed.
  CloseTabsAndExpectNotifications(
      tab_strip_model_.get(), {first_lifecycle_unit, second_lifecycle_unit});
}

TEST_F(TabLifecycleUnitSourceTest, DetachWebContents_Urgent) {
  DetachWebContentsTest(LifecycleUnitDiscardReason::URGENT);
}

TEST_F(TabLifecycleUnitSourceTest, DetachWebContents_External) {
  DetachWebContentsTest(LifecycleUnitDiscardReason::EXTERNAL);
}

// Regression test for https://crbug.com/40090674. Previously, TabLifecycleUnits
// were destroyed from TabStripModelObserver::TabClosingAt(). If a tab was
// detached (TabStripModel::DetachWebContentsAt) and its WebContents destroyed,
// the TabLifecycleUnit was never destroyed. This was solved by giving ownership
// of a tab lifecycleunit to a WebContentsUserData.
TEST_F(TabLifecycleUnitSourceTest, DetachAndDeleteWebContents) {
  LifecycleUnit* first_lifecycle_unit = nullptr;
  LifecycleUnit* second_lifecycle_unit = nullptr;
  CreateTwoTabs(true /* focus_tab_strip */, &first_lifecycle_unit,
                &second_lifecycle_unit);

  // Detach and destroy the non-active tab. Verify that the LifecycleUnit is
  // destroyed.
  std::unique_ptr<tabs::TabModel> detached_tab =
      tab_strip_model_->DetachTabAtForInsertion(0);
  EXPECT_CALL(tab_observer_, OnLifecycleUnitDestroyed(first_lifecycle_unit));
  detached_tab.reset();
  ::testing::Mock::VerifyAndClear(&tab_observer_);
}

// Tab discarding is tested here rather than in TabLifecycleUnitTest because
// collaboration from the TabLifecycleUnitSource is required to replace the
// WebContents in the TabLifecycleUnit.

TEST_F(TabLifecycleUnitSourceTest, Discard_Urgent) {
  DiscardTest(LifecycleUnitDiscardReason::URGENT);
}

TEST_F(TabLifecycleUnitSourceTest, Discard_External) {
  DiscardTest(LifecycleUnitDiscardReason::EXTERNAL);
}

TEST_F(TabLifecycleUnitSourceTest, DiscardAndActivate_Urgent) {
  DiscardAndActivateTest(LifecycleUnitDiscardReason::URGENT);
}

TEST_F(TabLifecycleUnitSourceTest, DiscardAndActivate_External) {
  DiscardAndActivateTest(LifecycleUnitDiscardReason::EXTERNAL);
}

TEST_F(TabLifecycleUnitSourceTest, DiscardAndActivateSplit_Urgent) {
  DiscardAndActivateSplitTest(LifecycleUnitDiscardReason::URGENT);
}

TEST_F(TabLifecycleUnitSourceTest, DiscardAndActivateSplit_External) {
  DiscardAndActivateSplitTest(LifecycleUnitDiscardReason::EXTERNAL);
}

TEST_F(TabLifecycleUnitSourceTest, DiscardAndExplicitlyReload_Urgent) {
  DiscardAndExplicitlyReloadTest(LifecycleUnitDiscardReason::URGENT);
}

TEST_F(TabLifecycleUnitSourceTest, DiscardAndExplicitlyReload_External) {
  DiscardAndExplicitlyReloadTest(LifecycleUnitDiscardReason::EXTERNAL);
}

TEST_F(TabLifecycleUnitSourceTest, Freeze) {
  LifecycleUnit* first_lifecycle_unit = nullptr;
  LifecycleUnit* second_lifecycle_unit = nullptr;
  CreateTwoTabs(/*focus_tab_strip=*/true, &first_lifecycle_unit,
                &second_lifecycle_unit);
  content::WebContents* second_web_contents =
      second_lifecycle_unit->AsTabLifecycleUnitExternal()->GetWebContents();
  EXPECT_FALSE(ResourceCoordinatorTabHelper::IsFrozen(second_web_contents));

  // Pretend that the tab is frozen. The observer should be notified and the
  // `LifecyleState` should become `FROZEN`.
  EXPECT_CALL(tab_observer_, MockOnLifecycleUnitStateChanged(
                                 _, ::mojom::LifecycleUnitState::ACTIVE,
                                 ::mojom::LifecycleUnitState::FROZEN, _));
  TabLifecycleUnitSource::OnLifecycleStateChanged(
      second_web_contents, performance_manager::mojom::LifecycleState::kFrozen);
  EXPECT_EQ(second_lifecycle_unit->GetState(),
            ::mojom::LifecycleUnitState::FROZEN);
  EXPECT_TRUE(ResourceCoordinatorTabHelper::IsFrozen(second_web_contents));
}

TEST_F(TabLifecycleUnitSourceTest, DiscardSharedProcessFastShutdown) {
  scoped_refptr<content::SiteInstance> site_instance =
      content::SiteInstance::Create(profile());

  // Create two WebContents that share the same SiteInstance (and thus process).
  std::unique_ptr<content::WebContents> first_web_contents =
      content::WebContentsTester::CreateTestWebContents(profile(),
                                                        site_instance);
  ResourceCoordinatorTabHelper::CreateForWebContents(first_web_contents.get());
  content::WebContents* raw_first_web_contents = first_web_contents.get();

  std::unique_ptr<content::WebContents> second_web_contents =
      content::WebContentsTester::CreateTestWebContents(profile(),
                                                        site_instance);
  ResourceCoordinatorTabHelper::CreateForWebContents(second_web_contents.get());
  content::WebContents* raw_second_web_contents = second_web_contents.get();

  // Append both tabs to the TabStripModel.
  LifecycleUnit* first_lifecycle_unit = nullptr;
  EXPECT_CALL(source_observer_, OnLifecycleUnitCreated(_))
      .WillOnce([&](LifecycleUnit* lifecycle_unit) {
        first_lifecycle_unit = lifecycle_unit;
      });
  tab_strip_model_->AppendWebContents(std::move(first_web_contents), true);
  ::testing::Mock::VerifyAndClear(&source_observer_);

  LifecycleUnit* second_lifecycle_unit = nullptr;
  EXPECT_CALL(source_observer_, OnLifecycleUnitCreated(_))
      .WillOnce([&](LifecycleUnit* lifecycle_unit) {
        second_lifecycle_unit = lifecycle_unit;
      });
  tab_strip_model_->AppendWebContents(std::move(second_web_contents), false);
  ::testing::Mock::VerifyAndClear(&source_observer_);

  // Verify they share a process.
  EXPECT_EQ(raw_first_web_contents->GetPrimaryMainFrame()->GetProcess(),
            raw_second_web_contents->GetPrimaryMainFrame()->GetProcess());

  content::MockRenderProcessHost* process =
      static_cast<content::MockRenderProcessHost*>(
          raw_first_web_contents->GetPrimaryMainFrame()->GetProcess());

  // Discard the background tab. Fast shutdown shouldn't start because another
  // tab is sharing the process.
  EXPECT_CALL(tab_observer_,
              MockOnLifecycleUnitStateChanged(
                  second_lifecycle_unit, ::mojom::LifecycleUnitState::ACTIVE,
                  ::mojom::LifecycleUnitState::DISCARDED,
                  LifecycleUnitDiscardReason::PROACTIVE));
  EXPECT_TRUE(
      second_lifecycle_unit->Discard(LifecycleUnitDiscardReason::PROACTIVE));
  EXPECT_FALSE(process->FastShutdownStarted());

  // Hide the first tab so it can be discarded.
  raw_first_web_contents->WasHidden();

  // Discard the first tab. Now the process only has discarded tabs, so fast
  // shutdown should start.
  EXPECT_CALL(tab_observer_,
              MockOnLifecycleUnitStateChanged(
                  first_lifecycle_unit, ::mojom::LifecycleUnitState::ACTIVE,
                  ::mojom::LifecycleUnitState::DISCARDED,
                  LifecycleUnitDiscardReason::PROACTIVE));
  EXPECT_TRUE(
      first_lifecycle_unit->Discard(LifecycleUnitDiscardReason::PROACTIVE));
  EXPECT_TRUE(process->FastShutdownStarted());

  ::testing::Mock::VerifyAndClear(&tab_observer_);

  // Expect notifications when tabs are closed.
  CloseTabsAndExpectNotifications(
      tab_strip_model_.get(), {first_lifecycle_unit, second_lifecycle_unit});
}

namespace {

class ExitingMockRenderProcessHost : public content::MockRenderProcessHost {
 public:
  using content::MockRenderProcessHost::MockRenderProcessHost;

  ExitingMockRenderProcessHost(const ExitingMockRenderProcessHost&) = delete;
  ExitingMockRenderProcessHost& operator=(const ExitingMockRenderProcessHost&) =
      delete;

  // content::MockRenderProcessHost:
  bool FastShutdownIfPossible(size_t page_count,
                              bool skip_unload_handlers,
                              bool ignore_workers,
                              bool ignore_keep_alive,
                              bool ignore_pending_reuse,
                              bool use_outermost_main_frame_check) override {
    if (FastShutdownStarted()) {
      return false;
    }
    if (!content::MockRenderProcessHost::FastShutdownIfPossible(
            page_count, skip_unload_handlers, ignore_workers, ignore_keep_alive,
            ignore_pending_reuse, use_outermost_main_frame_check)) {
      return false;
    }
    SimulateRenderProcessExit(base::TERMINATION_STATUS_NORMAL_TERMINATION, 0);
    return true;
  }
};

class ExitingMockRenderProcessHostFactory
    : public content::MockRenderProcessHostFactory {
 public:
  ExitingMockRenderProcessHostFactory() = default;

  ExitingMockRenderProcessHostFactory(
      const ExitingMockRenderProcessHostFactory&) = delete;
  ExitingMockRenderProcessHostFactory& operator=(
      const ExitingMockRenderProcessHostFactory&) = delete;

 protected:
  // content::MockRenderProcessHostFactory:
  std::unique_ptr<content::MockRenderProcessHost> BuildRenderProcessHost(
      content::BrowserContext* browser_context,
      content::SiteInstance* site_instance) override {
    return std::make_unique<ExitingMockRenderProcessHost>(browser_context);
  }
};

class RenderProcessExitedActionObserver
    : public content::RenderProcessHostObserver {
 public:
  RenderProcessExitedActionObserver(content::RenderProcessHost* process,
                                    base::OnceClosure on_exit)
      : on_exit_(std::move(on_exit)) {
    observation_.Observe(process);
  }

  RenderProcessExitedActionObserver(const RenderProcessExitedActionObserver&) =
      delete;
  RenderProcessExitedActionObserver& operator=(
      const RenderProcessExitedActionObserver&) = delete;

  // content::RenderProcessHostObserver:
  void RenderProcessExited(
      content::RenderProcessHost* host,
      const content::ChildProcessTerminationInfo& info) override {
    observation_.Reset();
    if (on_exit_) {
      std::move(on_exit_).Run();
    }
  }

  void RenderProcessHostDestroyed(content::RenderProcessHost* host) override {
    observation_.Reset();
  }

 private:
  base::OnceClosure on_exit_;
  base::ScopedObservation<content::RenderProcessHost,
                          content::RenderProcessHostObserver>
      observation_{this};
};

class ProcessGoneActionObserver : public content::WebContentsObserver {
 public:
  ProcessGoneActionObserver(content::WebContents* contents,
                            base::OnceClosure on_gone)
      : content::WebContentsObserver(contents), on_gone_(std::move(on_gone)) {}

  ProcessGoneActionObserver(const ProcessGoneActionObserver&) = delete;
  ProcessGoneActionObserver& operator=(const ProcessGoneActionObserver&) =
      delete;

  // content::WebContentsObserver:
  void PrimaryMainFrameRenderProcessGone(base::TerminationStatus) override {
    if (on_gone_) {
      std::move(on_gone_).Run();
    }
  }

 private:
  base::OnceClosure on_gone_;
};

class WasDiscardedActionObserver : public content::WebContentsObserver {
 public:
  WasDiscardedActionObserver(content::WebContents* contents,
                             base::OnceClosure on_discarded)
      : content::WebContentsObserver(contents),
        on_discarded_(std::move(on_discarded)) {}

  WasDiscardedActionObserver(const WasDiscardedActionObserver&) = delete;
  WasDiscardedActionObserver& operator=(const WasDiscardedActionObserver&) =
      delete;

  // content::WebContentsObserver:
  void WasDiscarded() override {
    if (on_discarded_) {
      std::move(on_discarded_).Run();
    }
  }

 private:
  base::OnceClosure on_discarded_;
};

class TabLifecycleUnitSourceFastKillTest
    : public TabLifecycleUnitSourceTest,
      public ::testing::WithParamInterface<bool> {
 public:
  TabLifecycleUnitSourceFastKillTest(
      const TabLifecycleUnitSourceFastKillTest&) = delete;
  TabLifecycleUnitSourceFastKillTest& operator=(
      const TabLifecycleUnitSourceFastKillTest&) = delete;

 protected:
  // Mirror DiscardTabOutcome values in tab_lifecycle_unit.cc.
  static constexpr int kDiscardTabOutcomeSuccess = 0;
  static constexpr int kDiscardTabOutcomeAlreadyDiscarded = 2;
  static constexpr int kDiscardTabOutcomeDestroyedOrDetached = 3;

  TabLifecycleUnitSourceFastKillTest() {
    feature_list_.InitWithFeatureState(features::kWebContentsDiscard,
                                       GetParam());
  }

  // TabLifecycleUnitSourceTest:
  void SetUp() override {
    TabLifecycleUnitSourceTest::SetUp();
    // Install the custom factory after base SetUp() so
    // RenderViewHostTestHarness::factory_ stays null; setting it beforehand
    // leaves a dangling raw_ptr on teardown because
    // SetRenderProcessHostFactory(nullptr) does not clear factory_ while
    // rvh_test_enabler_ is alive. These tests create all tabs via
    // CreateTwoTabs() rather than using the harness's default web_contents().
    rph_factory_ = std::make_unique<ExitingMockRenderProcessHostFactory>();
    SetRenderProcessHostFactory(rph_factory_.get());
  }

  void TearDownBeforeHarness() override {
    SetRenderProcessHostFactory(nullptr);
    rph_factory_.reset();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<ExitingMockRenderProcessHostFactory> rph_factory_;
};

}  // namespace

TEST_P(TabLifecycleUnitSourceFastKillTest,
       DiscardReturnsFalseWhenTabClosedDuringFastKill) {
  base::HistogramTester histogram_tester;
  LifecycleUnit* first_lifecycle_unit = nullptr;
  LifecycleUnit* second_lifecycle_unit = nullptr;
  CreateTwoTabs(/*focus_tab_strip=*/true, &first_lifecycle_unit,
                &second_lifecycle_unit);

  content::WebContents* background_contents =
      tab_strip_model_->GetWebContentsAt(0);
  RenderProcessExitedActionObserver process_exited_observer(
      background_contents->GetPrimaryMainFrame()->GetProcess(),
      base::BindLambdaForTesting([&]() {
        tab_strip_model_->CloseWebContentsAt(0, TabCloseTypes::CLOSE_NONE);
      }));

  EXPECT_CALL(tab_observer_, MockOnLifecycleUnitStateChanged(_, _, _, _))
      .Times(0);
  EXPECT_CALL(tab_observer_, OnLifecycleUnitDestroyed(first_lifecycle_unit));
  EXPECT_FALSE(
      first_lifecycle_unit->Discard(LifecycleUnitDiscardReason::PROACTIVE));
  ::testing::Mock::VerifyAndClear(&tab_observer_);

  EXPECT_EQ(1, tab_strip_model_->count());
  histogram_tester.ExpectUniqueSample("Discarding.DiscardTabOutcome",
                                      kDiscardTabOutcomeDestroyedOrDetached, 1);

  CloseTabsAndExpectNotifications(tab_strip_model_.get(),
                                  {second_lifecycle_unit});
}

TEST_P(TabLifecycleUnitSourceFastKillTest,
       DiscardTabByExtensionReturnsNullWhenTabClosedDuringFastKill) {
  LifecycleUnit* first_lifecycle_unit = nullptr;
  LifecycleUnit* second_lifecycle_unit = nullptr;
  CreateTwoTabs(/*focus_tab_strip=*/true, &first_lifecycle_unit,
                &second_lifecycle_unit);

  content::WebContents* background_contents =
      tab_strip_model_->GetWebContentsAt(0);
  RenderProcessExitedActionObserver process_exited_observer(
      background_contents->GetPrimaryMainFrame()->GetProcess(),
      base::BindLambdaForTesting([&]() {
        tab_strip_model_->CloseWebContentsAt(0, TabCloseTypes::CLOSE_NONE);
      }));

  EXPECT_CALL(tab_observer_, MockOnLifecycleUnitStateChanged(_, _, _, _))
      .Times(0);
  EXPECT_CALL(tab_observer_, OnLifecycleUnitDestroyed(first_lifecycle_unit));
  EXPECT_EQ(nullptr, g_browser_process->GetTabManager()->DiscardTabByExtension(
                         background_contents));
  ::testing::Mock::VerifyAndClear(&tab_observer_);

  CloseTabsAndExpectNotifications(tab_strip_model_.get(),
                                  {second_lifecycle_unit});
}

TEST_P(TabLifecycleUnitSourceFastKillTest,
       DiscardReturnsFalseWhenTabDetachedDuringFastKill) {
  base::HistogramTester histogram_tester;
  LifecycleUnit* first_lifecycle_unit = nullptr;
  LifecycleUnit* second_lifecycle_unit = nullptr;
  CreateTwoTabs(/*focus_tab_strip=*/true, &first_lifecycle_unit,
                &second_lifecycle_unit);

  std::unique_ptr<tabs::TabModel> detached_tab;
  content::WebContents* background_contents =
      tab_strip_model_->GetWebContentsAt(0);
  ProcessGoneActionObserver process_gone_observer(
      background_contents, base::BindLambdaForTesting([&]() {
        detached_tab = tab_strip_model_->DetachTabAtForInsertion(0);
      }));

  EXPECT_CALL(tab_observer_, MockOnLifecycleUnitStateChanged(_, _, _, _))
      .Times(0);
  EXPECT_FALSE(
      first_lifecycle_unit->Discard(LifecycleUnitDiscardReason::PROACTIVE,
                                    /*resident_set_size_estimate=*/100));
  ::testing::Mock::VerifyAndClear(&tab_observer_);

  ASSERT_TRUE(detached_tab);
  EXPECT_EQ(LifecycleUnitState::ACTIVE, first_lifecycle_unit->GetState());
  EXPECT_EQ(LifecycleUnitDiscardReason::EXTERNAL,
            first_lifecycle_unit->GetDiscardReason());
  EXPECT_EQ(nullptr,
            PreDiscardResourceUsage::FromWebContents(background_contents));
  histogram_tester.ExpectUniqueSample("Discarding.DiscardTabOutcome",
                                      kDiscardTabOutcomeDestroyedOrDetached, 1);

  // Re-attaching the detached tab allows subsequent discards to succeed.
  tab_strip_model_->AppendTab(std::move(detached_tab), /*foreground=*/false);
  EXPECT_CALL(tab_observer_,
              MockOnLifecycleUnitStateChanged(
                  first_lifecycle_unit, ::mojom::LifecycleUnitState::ACTIVE,
                  ::mojom::LifecycleUnitState::DISCARDED,
                  LifecycleUnitDiscardReason::PROACTIVE));
  EXPECT_TRUE(
      first_lifecycle_unit->Discard(LifecycleUnitDiscardReason::PROACTIVE));
  ::testing::Mock::VerifyAndClear(&tab_observer_);

  CloseTabsAndExpectNotifications(
      tab_strip_model_.get(), {first_lifecycle_unit, second_lifecycle_unit});
}

TEST_P(TabLifecycleUnitSourceFastKillTest,
       DiscardReturnsFalseWhenWebContentsReplacedDuringFastKill) {
  base::HistogramTester histogram_tester;
  LifecycleUnit* first_lifecycle_unit = nullptr;
  LifecycleUnit* second_lifecycle_unit = nullptr;
  CreateTwoTabs(/*focus_tab_strip=*/true, &first_lifecycle_unit,
                &second_lifecycle_unit);

  std::unique_ptr<content::WebContents> replacement_contents =
      CreateAndNavigateWebContents();
  content::WebContents* raw_replacement_contents = replacement_contents.get();
  raw_replacement_contents->WasHidden();

  // Keep the replaced WebContents alive until after Discard() returns so the
  // test isolates the web_contents() pointer-mismatch check from WebContents
  // destruction.
  std::unique_ptr<content::WebContents> old_contents;
  content::WebContents* background_contents =
      tab_strip_model_->GetWebContentsAt(0);
  ProcessGoneActionObserver process_gone_observer(
      background_contents, base::BindLambdaForTesting([&]() {
        EXPECT_FALSE(
            first_lifecycle_unit->Discard(LifecycleUnitDiscardReason::URGENT));
        old_contents = tab_strip_model_->DiscardWebContents(
            background_contents, std::move(replacement_contents));
      }));

  EXPECT_CALL(tab_observer_, MockOnLifecycleUnitStateChanged(_, _, _, _))
      .Times(0);
  EXPECT_FALSE(
      first_lifecycle_unit->Discard(LifecycleUnitDiscardReason::PROACTIVE));
  ::testing::Mock::VerifyAndClear(&tab_observer_);

  ASSERT_TRUE(old_contents);
  old_contents.reset();
  EXPECT_EQ(LifecycleUnitState::ACTIVE, first_lifecycle_unit->GetState());
  EXPECT_EQ(raw_replacement_contents, tab_strip_model_->GetWebContentsAt(0));
  EXPECT_FALSE(raw_replacement_contents->WasDiscarded());
  histogram_tester.ExpectBucketCount("Discarding.DiscardTabOutcome",
                                     kDiscardTabOutcomeAlreadyDiscarded, 1);
  histogram_tester.ExpectBucketCount("Discarding.DiscardTabOutcome",
                                     kDiscardTabOutcomeDestroyedOrDetached, 1);
  histogram_tester.ExpectTotalCount("Discarding.DiscardTabOutcome", 2);

  CloseTabsAndExpectNotifications(
      tab_strip_model_.get(), {first_lifecycle_unit, second_lifecycle_unit});
}

TEST_P(TabLifecycleUnitSourceFastKillTest,
       DiscardReturnsTrueWhenDetachedAfterDiscardCommitted) {
  base::HistogramTester histogram_tester;
  LifecycleUnit* first_lifecycle_unit = nullptr;
  LifecycleUnit* second_lifecycle_unit = nullptr;
  CreateTwoTabs(/*focus_tab_strip=*/true, &first_lifecycle_unit,
                &second_lifecycle_unit);

  std::unique_ptr<tabs::TabModel> detached_tab;
  EXPECT_CALL(tab_observer_,
              MockOnLifecycleUnitStateChanged(
                  first_lifecycle_unit, ::mojom::LifecycleUnitState::ACTIVE,
                  ::mojom::LifecycleUnitState::DISCARDED,
                  LifecycleUnitDiscardReason::PROACTIVE))
      .WillOnce([&]() {
        detached_tab = tab_strip_model_->DetachTabAtForInsertion(0);
      });
  EXPECT_TRUE(
      first_lifecycle_unit->Discard(LifecycleUnitDiscardReason::PROACTIVE));
  ::testing::Mock::VerifyAndClear(&tab_observer_);

  ASSERT_TRUE(detached_tab);
  EXPECT_EQ(LifecycleUnitState::DISCARDED, first_lifecycle_unit->GetState());
  histogram_tester.ExpectUniqueSample("Discarding.DiscardTabOutcome",
                                      kDiscardTabOutcomeSuccess, 1);

  EXPECT_CALL(tab_observer_, OnLifecycleUnitDestroyed(first_lifecycle_unit));
  detached_tab.reset();
  CloseTabsAndExpectNotifications(tab_strip_model_.get(),
                                  {second_lifecycle_unit});
}

TEST_P(TabLifecycleUnitSourceFastKillTest,
       DiscardReturnsTrueWhenDetachedDuringWebContentsDiscard) {
  if (!GetParam()) {
    GTEST_SKIP();
  }

  base::HistogramTester histogram_tester;
  LifecycleUnit* first_lifecycle_unit = nullptr;
  LifecycleUnit* second_lifecycle_unit = nullptr;
  CreateTwoTabs(/*focus_tab_strip=*/true, &first_lifecycle_unit,
                &second_lifecycle_unit);

  std::unique_ptr<tabs::TabModel> detached_tab;
  content::WebContents* background_contents =
      tab_strip_model_->GetWebContentsAt(0);
  WasDiscardedActionObserver was_discarded_observer(
      background_contents, base::BindLambdaForTesting([&]() {
        detached_tab = tab_strip_model_->DetachTabAtForInsertion(0);
      }));

  EXPECT_CALL(tab_observer_,
              MockOnLifecycleUnitStateChanged(
                  first_lifecycle_unit, ::mojom::LifecycleUnitState::ACTIVE,
                  ::mojom::LifecycleUnitState::DISCARDED,
                  LifecycleUnitDiscardReason::PROACTIVE));
  EXPECT_TRUE(
      first_lifecycle_unit->Discard(LifecycleUnitDiscardReason::PROACTIVE));
  ::testing::Mock::VerifyAndClear(&tab_observer_);

  ASSERT_TRUE(detached_tab);
  EXPECT_TRUE(background_contents->WasDiscarded());
  EXPECT_EQ(LifecycleUnitState::DISCARDED, first_lifecycle_unit->GetState());
  histogram_tester.ExpectUniqueSample("Discarding.DiscardTabOutcome",
                                      kDiscardTabOutcomeSuccess, 1);

  EXPECT_CALL(tab_observer_, OnLifecycleUnitDestroyed(first_lifecycle_unit));
  detached_tab.reset();
  CloseTabsAndExpectNotifications(tab_strip_model_.get(),
                                  {second_lifecycle_unit});
}

TEST_P(TabLifecycleUnitSourceFastKillTest,
       DiscardSucceedsWhenTabSurvivesFastKill) {
  base::HistogramTester histogram_tester;
  LifecycleUnit* first_lifecycle_unit = nullptr;
  LifecycleUnit* second_lifecycle_unit = nullptr;
  CreateTwoTabs(/*focus_tab_strip=*/true, &first_lifecycle_unit,
                &second_lifecycle_unit);

  content::WebContents* background_contents =
      tab_strip_model_->GetWebContentsAt(0);
  bool process_exited = false;
  ProcessGoneActionObserver process_gone_observer(
      background_contents,
      base::BindLambdaForTesting([&]() { process_exited = true; }));

  EXPECT_CALL(tab_observer_,
              MockOnLifecycleUnitStateChanged(
                  first_lifecycle_unit, ::mojom::LifecycleUnitState::ACTIVE,
                  ::mojom::LifecycleUnitState::DISCARDED,
                  LifecycleUnitDiscardReason::URGENT));
  EXPECT_TRUE(
      first_lifecycle_unit->Discard(LifecycleUnitDiscardReason::URGENT));
  ::testing::Mock::VerifyAndClear(&tab_observer_);

  EXPECT_TRUE(process_exited);
  EXPECT_EQ(LifecycleUnitState::DISCARDED, first_lifecycle_unit->GetState());
  histogram_tester.ExpectUniqueSample("Discarding.DiscardTabOutcome",
                                      kDiscardTabOutcomeSuccess, 1);

  CloseTabsAndExpectNotifications(
      tab_strip_model_.get(), {first_lifecycle_unit, second_lifecycle_unit});
}

INSTANTIATE_TEST_SUITE_P(,
                         TabLifecycleUnitSourceFastKillTest,
                         ::testing::Bool(),
                         [](const ::testing::TestParamInfo<bool>& info) {
                           return info.param ? "RetainedWebContents"
                                             : "UnretainedWebContents";
                         });
}  // namespace resource_coordinator
