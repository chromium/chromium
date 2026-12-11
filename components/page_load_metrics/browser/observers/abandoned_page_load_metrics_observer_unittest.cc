// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_load_metrics/browser/observers/abandoned_page_load_metrics_observer.h"

#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

#include "base/strings/strcat.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/time/time.h"
#include "components/page_load_metrics/browser/observers/page_load_metrics_observer_content_test_harness.h"
#include "components/page_load_metrics/browser/observers/page_load_metrics_observer_tester.h"
#include "components/page_load_metrics/browser/page_load_tracker.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "net/base/net_errors.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/mojom/ukm_interface.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {

constexpr char kTestUrl[] = "https://example.test/";

using AbandonReason = AbandonedPageLoadMetricsObserver::AbandonReason;
using NavigationMilestone =
    AbandonedPageLoadMetricsObserver::NavigationMilestone;
using UkmEntry = ukm::builders::AbandonedSRPNavigation;

class TestAbandonedPageLoadMetricsObserver
    : public AbandonedPageLoadMetricsObserver {
 private:
  bool IsAllowedToLogUKM() const override { return true; }
};

class AbandonedPageLoadMetricsObserverTest
    : public page_load_metrics::PageLoadMetricsObserverContentTestHarness {
 protected:
  void RegisterObservers(page_load_metrics::PageLoadTracker* tracker) override {
    tracker->AddObserver(
        std::make_unique<TestAbandonedPageLoadMetricsObserver>());
  }

  std::string MilestoneHistogramName(NavigationMilestone milestone,
                                     std::string_view suffix = "") {
    return base::StrCat(
        {internal::kAbandonedPageLoadMetricsHistogramPrefix,
         AbandonedPageLoadMetricsObserver::
             GetMilestoneHistogramNameWithoutPrefixSuffix(milestone),
         suffix});
  }

  std::string LastMilestoneBeforeAbandonHistogramName(
      AbandonReason reason,
      std::string_view suffix = "") {
    return base::StrCat(
        {internal::kAbandonedPageLoadMetricsHistogramPrefix,
         AbandonedPageLoadMetricsObserver::
             GetLastMilestoneBeforeAbandonHistogramNameWithoutPrefixSuffix(
                 reason),
         suffix});
  }

  std::string NetErrorHistogramName(std::string_view suffix = "") {
    return base::StrCat({internal::kAbandonedPageLoadMetricsHistogramPrefix,
                         "NetError", suffix});
  }
};

// Verifies that hiding and showing in the same TimeTicks tick still classifies
// subsequent milestones as TabWasHiddenLaterShown.
TEST_F(AbandonedPageLoadMetricsObserverTest, HideAndShowInSameTick) {
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL(kTestUrl), web_contents());
  navigation->Start();

  task_environment()->FastForwardBy(base::Milliseconds(10));
  // Hide and show without advancing TimeTicks so
  // `first_shown_timestamp_ == first_hidden_timestamp_`.
  web_contents()->WasHidden();
  web_contents()->WasShown();

  task_environment()->FastForwardBy(base::Milliseconds(10));
  navigation->Commit();

  tester()->histogram_tester().ExpectTotalCount(
      MilestoneHistogramName(NavigationMilestone::kCommitSent,
                             internal::kSuffixTabWasHiddenLaterShown),
      1);
  tester()->histogram_tester().ExpectTotalCount(
      MilestoneHistogramName(NavigationMilestone::kCommitSent,
                             internal::kSuffixTabWasHiddenStaysHidden),
      0);
}

// Verifies that a second hide->show after a milestone (before Commit logs the
// milestone) does not misclassify that earlier milestone as
// TabWasHiddenStaysHidden.
TEST_F(AbandonedPageLoadMetricsObserverTest,
       MultipleHideAndShowPreservesFirstShownTimestamp) {
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL(kTestUrl), web_contents());
  navigation->Start();

  task_environment()->FastForwardBy(base::Milliseconds(10));
  web_contents()->WasHidden();

  task_environment()->FastForwardBy(base::Milliseconds(10));
  web_contents()->WasShown();

  // `ReadyToCommit()` records `navigation_commit_sent_time` after the first
  // show, before the second hide/show.
  task_environment()->FastForwardBy(base::Milliseconds(10));
  navigation->ReadyToCommit();

  task_environment()->FastForwardBy(base::Milliseconds(10));
  web_contents()->WasHidden();

  task_environment()->FastForwardBy(base::Milliseconds(10));
  web_contents()->WasShown();

  task_environment()->FastForwardBy(base::Milliseconds(10));
  navigation->Commit();

  tester()->histogram_tester().ExpectTotalCount(
      MilestoneHistogramName(NavigationMilestone::kCommitSent,
                             internal::kSuffixTabWasHiddenLaterShown),
      1);
  tester()->histogram_tester().ExpectTotalCount(
      MilestoneHistogramName(NavigationMilestone::kCommitSent,
                             internal::kSuffixTabWasHiddenStaysHidden),
      0);
}

// Verifies that abandoning in the same TimeTicks tick as a milestone attributes
// both UMA and UKM to that milestone (without recording PreviousHiddenTime for
// the hide itself).
TEST_F(AbandonedPageLoadMetricsObserverTest, AbandonInSameTickAsMilestone) {
  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL(kTestUrl), web_contents());
  navigation->Start();
  // `ReadyToCommit()` records `navigation_commit_sent_time` at the current
  // mock TimeTicks. Hide immediately without advancing time so
  // `abandon_timing == navigation_commit_sent_time`.
  navigation->ReadyToCommit();
  web_contents()->WasHidden();

  tester()->histogram_tester().ExpectUniqueSample(
      LastMilestoneBeforeAbandonHistogramName(AbandonReason::kHidden),
      NavigationMilestone::kCommitSent, 1);

  const auto entries =
      tester()->test_ukm_recorder().GetEntriesByName(UkmEntry::kEntryName);
  ASSERT_EQ(entries.size(), 1u);
  const ukm::mojom::UkmEntry* entry = entries[0];
  tester()->test_ukm_recorder().ExpectEntryMetric(
      entry, UkmEntry::kAbandonReasonName,
      static_cast<int64_t>(AbandonReason::kHidden));
  tester()->test_ukm_recorder().ExpectEntryMetric(
      entry, UkmEntry::kLastMilestoneBeforeAbandonName,
      static_cast<int64_t>(NavigationMilestone::kCommitSent));
  EXPECT_TRUE(tester()->test_ukm_recorder().EntryHasMetric(
      entry, UkmEntry::kLoaderStartTimeName));
  EXPECT_TRUE(tester()->test_ukm_recorder().EntryHasMetric(
      entry, UkmEntry::kCommitSentTimeName));
  EXPECT_FALSE(tester()->test_ukm_recorder().EntryHasMetric(
      entry, UkmEntry::kPreviousHiddenTimeName));
}

// Verifies that a network error occurring in the same TimeTicks tick as
// `loader_start_time` attributes both `LogMetricsOnAbandon()` and
// `LogNetError()` to `kLoaderStart` and preserves visibility suffixes.
TEST_F(AbandonedPageLoadMetricsObserverTest, NetErrorInSameTickAsLoaderStart) {
  web_contents()->WasHidden();

  auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
      GURL(kTestUrl), web_contents());
  navigation->Start();
  // Fail immediately without advancing mock time so
  // `request_failed_time == loader_start_time`.
  navigation->Fail(net::ERR_CONNECTION_REFUSED);

  tester()->histogram_tester().ExpectUniqueSample(
      LastMilestoneBeforeAbandonHistogramName(
          AbandonReason::kErrorPage,
          internal::kSuffixTabWasHiddenAtStartStaysHidden),
      NavigationMilestone::kLoaderStart, 1);
  tester()->histogram_tester().ExpectUniqueSample(
      NetErrorHistogramName(internal::kSuffixTabWasHiddenAtStartStaysHidden),
      std::abs(net::ERR_CONNECTION_REFUSED), 1);
  tester()->histogram_tester().ExpectTotalCount(NetErrorHistogramName(), 0);
}

}  // namespace
