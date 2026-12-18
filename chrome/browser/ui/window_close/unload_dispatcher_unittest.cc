// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/window_close/unload_dispatcher.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

using testing::ElementsAre;

constexpr char kUnloadPhaseDurationHistogram[] =
    "Browser.UnloadController.UnloadPhaseDuration";

using Batch = std::pair<size_t, size_t>;

// Fake `UnloadDispatcher::Delegate` that lets unit tests control per-tab
// renderer process identity, RenderViewHost presence, and synchronous
// `ClosePage()` behavior without spinning up real renderer processes.
class FakeUnloadDispatcherDelegate : public UnloadDispatcher::Delegate {
 public:
  using ClosePageAction = base::RepeatingCallback<void(content::WebContents*)>;

  FakeUnloadDispatcherDelegate() = default;
  ~FakeUnloadDispatcherDelegate() override = default;

  void SetProcessId(content::WebContents* contents, uintptr_t process_id) {
    process_ids_[contents] = process_id;
  }

  void SetHasRenderViewHost(content::WebContents* contents, bool has_rvh) {
    has_rvh_[contents] = has_rvh;
  }

  void SetClosePageAction(ClosePageAction action) {
    close_page_action_ = std::move(action);
  }

  const std::vector<raw_ptr<content::WebContents>>& closed_tabs() const {
    return closed_tabs_;
  }

  void ClearClosedTabs() { closed_tabs_.clear(); }

  // UnloadDispatcher::Delegate:
  content::RenderProcessHost* GetRenderProcessHost(
      content::WebContents* web_contents) const override {
    auto it = process_ids_.find(web_contents);
    const uintptr_t id = it != process_ids_.end()
                             ? it->second
                             : reinterpret_cast<uintptr_t>(web_contents);
    return reinterpret_cast<content::RenderProcessHost*>(id);
  }

  bool HasRenderViewHost(content::WebContents* web_contents) const override {
    auto it = has_rvh_.find(web_contents);
    return it != has_rvh_.end() ? it->second : true;
  }

  void ClosePage(content::WebContents* web_contents) override {
    closed_tabs_.push_back(web_contents);
    if (close_page_action_) {
      close_page_action_.Run(web_contents);
    }
  }

  void OnReentrantDispatch(UnloadDispatcher& dispatcher) override {
    ++reentrant_dispatch_count_;
    UnloadDispatcher::Delegate::OnReentrantDispatch(dispatcher);
  }

  int reentrant_dispatch_count() const { return reentrant_dispatch_count_; }

 private:
  std::map<const content::WebContents*, uintptr_t> process_ids_;
  std::map<const content::WebContents*, bool> has_rvh_;
  std::vector<raw_ptr<content::WebContents>> closed_tabs_;
  ClosePageAction close_page_action_;
  int reentrant_dispatch_count_ = 0;
};

class UnloadDispatcherTest : public testing::Test {
 protected:
  UnloadDispatcherTest()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void TearDown() override {
    // Clear dispatcher and recorded pointers before destroying WebContents so
    // raw_ptr entries do not dangle.
    dispatcher_.Reset();
    delegate_.ClearClosedTabs();
    tabs_.clear();
  }

  // Creates `count` test WebContents and returns their raw pointers sorted by
  // address so tests can assert deterministic `TabSet` iteration order.
  std::vector<content::WebContents*> CreateSortedTabs(size_t count) {
    std::vector<content::WebContents*> result;
    result.reserve(count);
    for (size_t i = 0; i < count; ++i) {
      tabs_.push_back(content::WebContentsTester::CreateTestWebContents(
          &profile_, nullptr));
      result.push_back(tabs_.back().get());
    }
    std::ranges::sort(result);
    return result;
  }

  void RecordBatches(std::vector<Batch>& batches) {
    dispatcher_.SetUnloadBatchCallbackForTesting(base::BindLambdaForTesting(
        [&batches](size_t dispatched, size_t in_flight) {
          batches.emplace_back(dispatched, in_flight);
        }));
  }

  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  TestingProfile profile_;
  std::vector<std::unique_ptr<content::WebContents>> tabs_;
  FakeUnloadDispatcherDelegate delegate_;
  UnloadDispatcher dispatcher_{delegate_};
};

TEST_F(UnloadDispatcherTest, SerialDispatchDispatchesOneTabAtATimeInOrder) {
  base::test::ScopedFeatureList features;
  features.InitAndDisableFeature(features::kParallelUnloadDispatch);

  auto tabs = CreateSortedTabs(3);
  for (size_t i = 0; i < tabs.size(); ++i) {
    delegate_.SetProcessId(tabs[i], i + 1);
    dispatcher_.AddTab(tabs[i]);
  }

  EXPECT_TRUE(dispatcher_.HasPendingTabs());
  EXPECT_FALSE(dispatcher_.HasInFlightTabs());
  EXPECT_TRUE(dispatcher_.ContainsTab(tabs[0]));

  dispatcher_.DispatchNextBatch();
  EXPECT_THAT(delegate_.closed_tabs(), ElementsAre(tabs[0]));
  // Serial mode does not populate tabs_unload_in_flight_.
  EXPECT_FALSE(dispatcher_.HasInFlightTabs());

  // Removing tab 0 and dispatching advances to tab 1.
  EXPECT_TRUE(dispatcher_.RemoveTab(tabs[0]));
  EXPECT_FALSE(dispatcher_.ContainsTab(tabs[0]));
  EXPECT_FALSE(dispatcher_.RemoveTab(tabs[0]));

  dispatcher_.DispatchNextBatch();
  EXPECT_THAT(delegate_.closed_tabs(), ElementsAre(tabs[0], tabs[1]));

  // Removing tab 1 and dispatching advances to tab 2.
  EXPECT_TRUE(dispatcher_.RemoveTab(tabs[1]));
  dispatcher_.DispatchNextBatch();
  EXPECT_THAT(delegate_.closed_tabs(), ElementsAre(tabs[0], tabs[1], tabs[2]));

  // Completing the final tab leaves no pending tabs.
  EXPECT_TRUE(dispatcher_.RemoveTab(tabs[2]));
  EXPECT_FALSE(dispatcher_.HasPendingTabs());
  dispatcher_.DispatchNextBatch();
  EXPECT_THAT(delegate_.closed_tabs(), ElementsAre(tabs[0], tabs[1], tabs[2]));
}

TEST_F(UnloadDispatcherTest, ParallelDispatchDispatchesDistinctProcesses) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeature(features::kParallelUnloadDispatch);

  auto tabs = CreateSortedTabs(3);
  UnloadDispatcher::TabSet tab_set;
  for (size_t i = 0; i < tabs.size(); ++i) {
    delegate_.SetProcessId(tabs[i], i + 1);
    tab_set.insert(tabs[i]);
  }
  dispatcher_.AddTabs(tab_set);

  std::vector<Batch> batches;
  RecordBatches(batches);

  dispatcher_.DispatchNextBatch();
  EXPECT_THAT(delegate_.closed_tabs(), ElementsAre(tabs[0], tabs[1], tabs[2]));
  EXPECT_THAT(batches, ElementsAre(Batch{3, 3}));
  EXPECT_TRUE(dispatcher_.HasPendingTabs());
  EXPECT_TRUE(dispatcher_.HasInFlightTabs());

  // Re-invoking while all tabs are in flight does not re-dispatch.
  dispatcher_.DispatchNextBatch();
  EXPECT_THAT(delegate_.closed_tabs(), ElementsAre(tabs[0], tabs[1], tabs[2]));
  EXPECT_THAT(batches, ElementsAre(Batch{3, 3}));

  for (content::WebContents* tab : tabs) {
    EXPECT_TRUE(dispatcher_.RemoveTab(tab));
  }
  EXPECT_FALSE(dispatcher_.HasPendingTabs());
  EXPECT_FALSE(dispatcher_.HasInFlightTabs());
}

TEST_F(UnloadDispatcherTest, ParallelDispatchSerializesSameRenderProcessHost) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeature(features::kParallelUnloadDispatch);

  auto tabs = CreateSortedTabs(3);
  // tabs[0] and tabs[1] share process 1; tabs[2] is on process 2.
  delegate_.SetProcessId(tabs[0], 1);
  delegate_.SetProcessId(tabs[1], 1);
  delegate_.SetProcessId(tabs[2], 2);
  for (content::WebContents* tab : tabs) {
    dispatcher_.AddTab(tab);
  }

  std::vector<Batch> batches;
  RecordBatches(batches);

  // Batch 1 dispatches tabs[0] (process 1) and tabs[2] (process 2), holding
  // back tabs[1] (process 1).
  dispatcher_.DispatchNextBatch();
  EXPECT_THAT(delegate_.closed_tabs(), ElementsAre(tabs[0], tabs[2]));
  EXPECT_THAT(batches, ElementsAre(Batch{2, 2}));

  // Completing tabs[2] (process 2) does not unblock tabs[1] (process 1).
  EXPECT_TRUE(dispatcher_.RemoveTab(tabs[2]));
  dispatcher_.DispatchNextBatch();
  EXPECT_THAT(delegate_.closed_tabs(), ElementsAre(tabs[0], tabs[2]));
  EXPECT_THAT(batches, ElementsAre(Batch{2, 2}));

  // Completing tabs[0] (process 1) unblocks tabs[1].
  EXPECT_TRUE(dispatcher_.RemoveTab(tabs[0]));
  dispatcher_.DispatchNextBatch();
  EXPECT_THAT(delegate_.closed_tabs(), ElementsAre(tabs[0], tabs[2], tabs[1]));
  EXPECT_THAT(batches, ElementsAre(Batch{2, 2}, Batch{1, 1}));

  EXPECT_TRUE(dispatcher_.RemoveTab(tabs[1]));
  EXPECT_FALSE(dispatcher_.HasPendingTabs());
  EXPECT_FALSE(dispatcher_.HasInFlightTabs());
}

TEST_F(UnloadDispatcherTest, ParallelDispatchRespectsMaxInFlightCap) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeatureWithParameters(
      features::kParallelUnloadDispatch,
      {{features::kParallelUnloadMaxInFlight.name, "2"}});

  auto tabs = CreateSortedTabs(4);
  for (size_t i = 0; i < tabs.size(); ++i) {
    delegate_.SetProcessId(tabs[i], i + 1);
    dispatcher_.AddTab(tabs[i]);
  }

  std::vector<Batch> batches;
  RecordBatches(batches);

  // Batch 1 capped at 2 in flight.
  dispatcher_.DispatchNextBatch();
  EXPECT_THAT(delegate_.closed_tabs(), ElementsAre(tabs[0], tabs[1]));
  EXPECT_THAT(batches, ElementsAre(Batch{2, 2}));

  // Re-dispatching while already at the cap dispatches nothing.
  dispatcher_.DispatchNextBatch();
  EXPECT_THAT(delegate_.closed_tabs(), ElementsAre(tabs[0], tabs[1]));
  EXPECT_THAT(batches, ElementsAre(Batch{2, 2}));

  // Completing 1 tab leaves 1 in flight, so only 1 more tab is dispatched.
  EXPECT_TRUE(dispatcher_.RemoveTab(tabs[0]));
  dispatcher_.DispatchNextBatch();
  EXPECT_THAT(delegate_.closed_tabs(), ElementsAre(tabs[0], tabs[1], tabs[2]));
  EXPECT_THAT(batches, ElementsAre(Batch{2, 2}, Batch{1, 2}));

  // Completing 2 tabs allows the final tab to dispatch.
  EXPECT_TRUE(dispatcher_.RemoveTab(tabs[1]));
  EXPECT_TRUE(dispatcher_.RemoveTab(tabs[2]));
  dispatcher_.DispatchNextBatch();
  EXPECT_THAT(delegate_.closed_tabs(),
              ElementsAre(tabs[0], tabs[1], tabs[2], tabs[3]));
  EXPECT_THAT(batches, ElementsAre(Batch{2, 2}, Batch{1, 2}, Batch{1, 1}));
}

TEST_F(UnloadDispatcherTest, ParallelDispatchMaxInFlightOne) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeatureWithParameters(
      features::kParallelUnloadDispatch,
      {{features::kParallelUnloadMaxInFlight.name, "1"}});

  auto tabs = CreateSortedTabs(3);
  for (size_t i = 0; i < tabs.size(); ++i) {
    delegate_.SetProcessId(tabs[i], i + 1);
    dispatcher_.AddTab(tabs[i]);
  }

  std::vector<Batch> batches;
  RecordBatches(batches);

  for (content::WebContents* tab : tabs) {
    dispatcher_.DispatchNextBatch();
    EXPECT_TRUE(dispatcher_.RemoveTab(tab));
  }

  EXPECT_THAT(delegate_.closed_tabs(), ElementsAre(tabs[0], tabs[1], tabs[2]));
  EXPECT_THAT(batches, ElementsAre(Batch{1, 1}, Batch{1, 1}, Batch{1, 1}));
}

TEST_F(UnloadDispatcherTest, ParallelDispatchSynchronousReentrancyRetries) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeature(features::kParallelUnloadDispatch);

  auto tabs = CreateSortedTabs(3);
  // tabs[0] and tabs[1] share process 1; tabs[2] is on process 2.
  delegate_.SetProcessId(tabs[0], 1);
  delegate_.SetProcessId(tabs[1], 1);
  delegate_.SetProcessId(tabs[2], 2);
  for (content::WebContents* tab : tabs) {
    dispatcher_.AddTab(tab);
  }

  std::vector<Batch> batches;
  RecordBatches(batches);

  // tabs[0] completes synchronously inside ClosePage() and re-enters
  // DispatchNextBatch(). The re-entrancy latch must defer the retry until the
  // first batch finishes (after tabs[2] is dispatched and batch callback runs),
  // and then retry to dispatch tabs[1].
  bool saw_dispatching_during_close = false;
  size_t batches_seen_during_tab0_close = 99;
  delegate_.SetClosePageAction(
      base::BindLambdaForTesting([&](content::WebContents* contents) {
        if (contents == tabs[0]) {
          saw_dispatching_during_close = dispatcher_.is_dispatching();
          dispatcher_.RemoveTab(contents);
          dispatcher_.DispatchNextBatch();
          batches_seen_during_tab0_close = batches.size();
        }
      }));

  dispatcher_.DispatchNextBatch();

  EXPECT_TRUE(saw_dispatching_during_close);
  EXPECT_EQ(0u, batches_seen_during_tab0_close);
  EXPECT_FALSE(dispatcher_.is_dispatching());
  EXPECT_EQ(1, delegate_.reentrant_dispatch_count());
  EXPECT_THAT(delegate_.closed_tabs(), ElementsAre(tabs[0], tabs[2], tabs[1]));
  EXPECT_THAT(batches, ElementsAre(Batch{2, 1}, Batch{1, 2}));
}

TEST_F(UnloadDispatcherTest,
       ParallelDispatchAllTabsCompleteSynchronouslyTriggersReentrantHookOnce) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeature(features::kParallelUnloadDispatch);

  auto tabs = CreateSortedTabs(2);
  delegate_.SetProcessId(tabs[0], 1);
  delegate_.SetProcessId(tabs[1], 2);
  dispatcher_.AddTab(tabs[0]);
  dispatcher_.AddTab(tabs[1]);

  std::vector<Batch> batches;
  RecordBatches(batches);

  delegate_.SetClosePageAction(
      base::BindLambdaForTesting([&](content::WebContents* contents) {
        dispatcher_.RemoveTab(contents);
        dispatcher_.RequestReentrantDispatch();
      }));

  dispatcher_.DispatchNextBatch();

  EXPECT_THAT(delegate_.closed_tabs(), ElementsAre(tabs[0], tabs[1]));
  EXPECT_THAT(batches, ElementsAre(Batch{2, 0}));
  EXPECT_EQ(1, delegate_.reentrant_dispatch_count());
  EXPECT_FALSE(dispatcher_.HasPendingTabs());
  EXPECT_FALSE(dispatcher_.HasInFlightTabs());
}

TEST_F(UnloadDispatcherTest, MissingRenderViewHostAdvancesInSerialMode) {
  base::test::ScopedFeatureList features;
  features.InitAndDisableFeature(features::kParallelUnloadDispatch);

  auto tabs = CreateSortedTabs(2);
  delegate_.SetHasRenderViewHost(tabs[0], false);
  delegate_.SetHasRenderViewHost(tabs[1], true);
  dispatcher_.AddTab(tabs[0]);
  dispatcher_.AddTab(tabs[1]);

  dispatcher_.DispatchNextBatch();

  // tabs[0] had no RenderViewHost so it was removed without calling ClosePage()
  // and dispatch advanced immediately to tabs[1].
  EXPECT_FALSE(dispatcher_.ContainsTab(tabs[0]));
  EXPECT_TRUE(dispatcher_.ContainsTab(tabs[1]));
  EXPECT_THAT(delegate_.closed_tabs(), ElementsAre(tabs[1]));
}

TEST_F(UnloadDispatcherTest, MissingRenderViewHostAdvancesInParallelMode) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeature(features::kParallelUnloadDispatch);

  auto tabs = CreateSortedTabs(3);
  // tabs[0] (no RVH) and tabs[1] (has RVH) share process 1; tabs[2] is on
  // process 2.
  delegate_.SetProcessId(tabs[0], 1);
  delegate_.SetProcessId(tabs[1], 1);
  delegate_.SetProcessId(tabs[2], 2);
  delegate_.SetHasRenderViewHost(tabs[0], false);
  delegate_.SetHasRenderViewHost(tabs[1], true);
  delegate_.SetHasRenderViewHost(tabs[2], true);
  for (content::WebContents* tab : tabs) {
    dispatcher_.AddTab(tab);
  }

  std::vector<Batch> batches;
  RecordBatches(batches);

  dispatcher_.DispatchNextBatch();

  // Batch 1 processes tabs[0] (missing RVH -> removed + latches re-entry) and
  // tabs[2] (dispatched), reporting (2, 1). Deferred re-entry then dispatches
  // tabs[1] on process 1, reporting (1, 2).
  EXPECT_FALSE(dispatcher_.ContainsTab(tabs[0]));
  EXPECT_THAT(delegate_.closed_tabs(), ElementsAre(tabs[2], tabs[1]));
  EXPECT_THAT(batches, ElementsAre(Batch{2, 1}, Batch{1, 2}));
}

TEST_F(UnloadDispatcherTest, CrashRemovalAdvancesRemainingTabs) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeature(features::kParallelUnloadDispatch);

  auto tabs = CreateSortedTabs(2);
  delegate_.SetProcessId(tabs[0], 1);
  delegate_.SetProcessId(tabs[1], 1);
  dispatcher_.AddTab(tabs[0]);
  dispatcher_.AddTab(tabs[1]);

  dispatcher_.DispatchNextBatch();
  EXPECT_THAT(delegate_.closed_tabs(), ElementsAre(tabs[0]));
  EXPECT_TRUE(dispatcher_.HasInFlightTabs());

  // Simulate RenderProcessGone removing tabs[0].
  EXPECT_TRUE(dispatcher_.RemoveTab(tabs[0]));
  EXPECT_FALSE(dispatcher_.HasInFlightTabs());

  dispatcher_.DispatchNextBatch();
  EXPECT_THAT(delegate_.closed_tabs(), ElementsAre(tabs[0], tabs[1]));
}

TEST_F(UnloadDispatcherTest, UnloadPhaseDurationHistogramEmittedOnComplete) {
  base::HistogramTester histograms;

  // RecordPhaseComplete() with no started timer emits nothing.
  dispatcher_.RecordPhaseComplete();
  histograms.ExpectTotalCount(kUnloadPhaseDurationHistogram, 0);

  dispatcher_.StartPhaseTimerIfUnset();
  task_environment_.FastForwardBy(base::Milliseconds(150));

  // Subsequent StartPhaseTimerIfUnset() calls must preserve the original start
  // time.
  dispatcher_.StartPhaseTimerIfUnset();
  task_environment_.FastForwardBy(base::Milliseconds(100));

  dispatcher_.RecordPhaseComplete();
  histograms.ExpectUniqueTimeSample(kUnloadPhaseDurationHistogram,
                                    base::Milliseconds(250), 1);

  // Calling RecordPhaseComplete() again without restarting does not emit a
  // duplicate sample.
  dispatcher_.RecordPhaseComplete();
  histograms.ExpectTotalCount(kUnloadPhaseDurationHistogram, 1);
}

TEST_F(UnloadDispatcherTest, UnloadPhaseDurationHistogramNotEmittedOnReset) {
  base::HistogramTester histograms;

  auto tabs = CreateSortedTabs(1);
  dispatcher_.AddTab(tabs[0]);
  dispatcher_.StartPhaseTimerIfUnset();
  task_environment_.FastForwardBy(base::Milliseconds(200));

  dispatcher_.Reset();
  EXPECT_FALSE(dispatcher_.HasPendingTabs());
  EXPECT_FALSE(dispatcher_.HasInFlightTabs());
  histograms.ExpectTotalCount(kUnloadPhaseDurationHistogram, 0);

  // A subsequent RecordPhaseComplete() after Reset() must still emit nothing.
  dispatcher_.RecordPhaseComplete();
  histograms.ExpectTotalCount(kUnloadPhaseDurationHistogram, 0);
}

TEST_F(UnloadDispatcherTest,
       UnloadPhaseDurationHistogramNotEmittedOnResetPhaseTimer) {
  base::HistogramTester histograms;

  dispatcher_.StartPhaseTimerIfUnset();
  task_environment_.FastForwardBy(base::Milliseconds(200));

  dispatcher_.ResetPhaseTimer();
  histograms.ExpectTotalCount(kUnloadPhaseDurationHistogram, 0);

  dispatcher_.RecordPhaseComplete();
  histograms.ExpectTotalCount(kUnloadPhaseDurationHistogram, 0);
}

}  // namespace
