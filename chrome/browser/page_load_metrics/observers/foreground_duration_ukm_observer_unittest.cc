// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/page_load_metrics/observers/foreground_duration_ukm_observer.h"

#include <stdint.h>

#include <memory>
#include <vector>

#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chrome/browser/page_load_metrics/observers/page_load_metrics_observer_test_harness.h"
#include "components/page_load_metrics/browser/page_load_tracker.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/navigation_simulator.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {

using UkmEntry = ukm::builders::PageForegroundSession;
using testing::ElementsAre;

constexpr char kUrl1[] = "https://a.test/";
constexpr char kUrl2[] = "https://b.test/";

class ForegroundDurationUKMObserverTest
    : public page_load_metrics::PageLoadMetricsObserverTestHarness {
 protected:
  ForegroundDurationUKMObserverTest()
      : page_load_metrics::PageLoadMetricsObserverTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void RegisterObservers(page_load_metrics::PageLoadTracker* tracker) override {
    tracker->AddObserver(std::make_unique<ForegroundDurationUKMObserver>());
  }

  // Returns the recorded foreground durations in milliseconds, in the order in
  // which they were recorded.
  std::vector<int64_t> ForegroundDurations() {
    return tester()->test_ukm_recorder().GetMetricsEntryValues(
        UkmEntry::kEntryName, UkmEntry::kForegroundDurationName);
  }
};

// A page that a navigation replaces stops accruing foreground time when that
// navigation starts. The time until the navigation commits belongs to the new
// page only.
TEST_F(ForegroundDurationUKMObserverTest, SessionEndsWhenNextNavigationStarts) {
  NavigateAndCommit(GURL(kUrl1));
  task_environment()->FastForwardBy(base::Seconds(5));
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL(kUrl2), web_contents());
  navigation->Start();
  task_environment()->FastForwardBy(base::Seconds(2));
  navigation->Commit();
  EXPECT_THAT(ForegroundDurations(), ElementsAre(5000));

  task_environment()->FastForwardBy(base::Seconds(3));
  DeleteContents();
  EXPECT_THAT(ForegroundDurations(), ElementsAre(5000, 5000));
}

// Stopping a load sets the page end time, but the page stays open. The session
// runs until the tab closes.
TEST_F(ForegroundDurationUKMObserverTest, StoppedPageRunsUntilClose) {
  NavigateAndCommit(GURL(kUrl1));
  task_environment()->FastForwardBy(base::Seconds(1));
  web_contents()->Stop();
  task_environment()->FastForwardBy(base::Seconds(4));
  DeleteContents();

  EXPECT_THAT(ForegroundDurations(), ElementsAre(5000));
}

// Regression test for crbug.com/40223827. The page end time set by a stop
// precedes a later show, which used to produce a negative duration.
TEST_F(ForegroundDurationUKMObserverTest, StopThenHideShowThenClose) {
  NavigateAndCommit(GURL(kUrl1));
  task_environment()->FastForwardBy(base::Seconds(1));
  web_contents()->Stop();
  task_environment()->FastForwardBy(base::Seconds(1));
  web_contents()->WasHidden();
  task_environment()->FastForwardBy(base::Seconds(5));
  web_contents()->WasShown();
  task_environment()->FastForwardBy(base::Seconds(3));
  DeleteContents();

  EXPECT_THAT(ForegroundDurations(), ElementsAre(2000, 3000));
}

// Regression test for crbug.com/40223827. When the tab is shown after the
// navigation that replaces the page has started, the page end time precedes
// the show, which used to produce a negative duration. The new page counts the
// time from the show, so the old page records no session for it.
TEST_F(ForegroundDurationUKMObserverTest, ShownWhileNavigationPending) {
  NavigateAndCommit(GURL(kUrl1));
  task_environment()->FastForwardBy(base::Seconds(1));
  web_contents()->WasHidden();
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL(kUrl2), web_contents());
  navigation->Start();
  task_environment()->FastForwardBy(base::Seconds(2));
  web_contents()->WasShown();
  task_environment()->FastForwardBy(base::Seconds(4));
  navigation->Commit();
  EXPECT_THAT(ForegroundDurations(), ElementsAre(1000));

  task_environment()->FastForwardBy(base::Seconds(3));
  DeleteContents();
  EXPECT_THAT(ForegroundDurations(), ElementsAre(1000, 7000));
}

}  // namespace
