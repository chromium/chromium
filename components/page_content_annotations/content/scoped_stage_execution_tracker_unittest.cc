// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_content_annotations/content/scoped_stage_execution_tracker.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "components/page_content_annotations/content/logical_page_handle.h"
#include "components/page_content_annotations/content/page_context.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace page_content_annotations {

namespace {

class ScopedStageExecutionTrackerTest
    : public content::RenderViewHostTestHarness {
 protected:
  ScopedStageExecutionTrackerTest()
      : content::RenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  LogicalPageHandle& logical_page() {
    return PageContext::GetOrCreateLogicalPageHandle(
        web_contents()->GetPrimaryPage());
  }
};

TEST_F(ScopedStageExecutionTrackerTest, SucceededRecordsStatusAndLatency) {
  base::HistogramTester histogram_tester;
  {
    ScopedStageExecutionTracker tracker =
        ScopedStageExecutionTracker::CreateForRootStage("TestStage",
                                                        logical_page());
    task_environment()->FastForwardBy(base::Milliseconds(250));
    tracker.SetExecutionStatus(ScopedStageExecutionTracker::Status::kSucceeded);
  }
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentMediator.TestStage.Status",
      ScopedStageExecutionTracker::Status::kSucceeded, 1);
  histogram_tester.ExpectUniqueTimeSample(
      "OptimizationGuide.PageContentMediator.TestStage.Latency",
      base::Milliseconds(250), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "OptimizationGuide.PageContentMediator.TestStage.TotalLatency",
      base::Milliseconds(250), 1);
}

TEST_F(ScopedStageExecutionTrackerTest,
       DownstreamTrackerRecordsStageLatencyAndCumulativeTotalLatency) {
  base::HistogramTester histogram_tester;
  {
    ScopedStageExecutionTracker stage1 =
        ScopedStageExecutionTracker::CreateForRootStage("TestStage1",
                                                        logical_page());
    task_environment()->FastForwardBy(base::Milliseconds(100));
    stage1.SetExecutionStatus(ScopedStageExecutionTracker::Status::kSucceeded);

    ScopedStageExecutionTracker stage2 =
        ScopedStageExecutionTracker::CreateForDownstreamStage("TestStage2",
                                                              stage1);
    task_environment()->FastForwardBy(base::Milliseconds(150));
    stage2.SetExecutionStatus(ScopedStageExecutionTracker::Status::kSucceeded);
  }

  histogram_tester.ExpectUniqueTimeSample(
      "OptimizationGuide.PageContentMediator.TestStage1.Latency",
      base::Milliseconds(100), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "OptimizationGuide.PageContentMediator.TestStage1.TotalLatency",
      base::Milliseconds(100), 1);

  histogram_tester.ExpectUniqueTimeSample(
      "OptimizationGuide.PageContentMediator.TestStage2.Latency",
      base::Milliseconds(150), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "OptimizationGuide.PageContentMediator.TestStage2.TotalLatency",
      base::Milliseconds(250), 1);
}

TEST_F(ScopedStageExecutionTrackerTest,
       LogicalPageInvalidatedWhileAliveRecordsImmediatelyWithoutLatency) {
  base::HistogramTester histogram_tester;
  {
    ScopedStageExecutionTracker tracker =
        ScopedStageExecutionTracker::CreateForRootStage("TestStage",
                                                        logical_page());
    task_environment()->FastForwardBy(base::Milliseconds(50));
    PageContext::ClearLogicalPageHandleForTesting(
        web_contents()->GetPrimaryPage());

    // Status is recorded immediately upon invalidation without waiting for
    // `tracker` destruction.
    histogram_tester.ExpectUniqueSample(
        "OptimizationGuide.PageContentMediator.TestStage.Status",
        ScopedStageExecutionTracker::Status::kPageNavigatedOrClosed, 1);
  }
  // Subsequent destruction after invalidation must not double-record.
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentMediator.TestStage.Status",
      ScopedStageExecutionTracker::Status::kPageNavigatedOrClosed, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentMediator.TestStage.Latency", 0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentMediator.TestStage.TotalLatency", 0);
}

TEST_F(ScopedStageExecutionTrackerTest,
       DestroyedDuringEarlierInvalidationCallbackRecordsPageNavigatedOrClosed) {
  base::HistogramTester histogram_tester;
  std::optional<ScopedStageExecutionTracker> tracker;

  // Register an invalidation callback before creating `tracker` so the earlier
  // callback destroys `tracker` before `tracker`'s own callback executes.
  base::CallbackListSubscription earlier_sub =
      logical_page().RegisterInvalidatedCallback(
          base::BindLambdaForTesting([&]() { tracker.reset(); }));

  tracker.emplace(ScopedStageExecutionTracker::CreateForRootStage(
      "TestStage", logical_page()));

  PageContext::ClearLogicalPageHandleForTesting(
      web_contents()->GetPrimaryPage());

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentMediator.TestStage.Status",
      ScopedStageExecutionTracker::Status::kPageNavigatedOrClosed, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentMediator.TestStage.Latency", 0);
}

TEST_F(ScopedStageExecutionTrackerTest,
       CompletedTrackerIgnoresSubsequentInvalidation) {
  base::HistogramTester histogram_tester;
  ScopedStageExecutionTracker tracker =
      ScopedStageExecutionTracker::CreateForRootStage("TestStage",
                                                      logical_page());
  tracker.SetExecutionStatus(ScopedStageExecutionTracker::Status::kSucceeded);

  PageContext::ClearLogicalPageHandleForTesting(
      web_contents()->GetPrimaryPage());

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentMediator.TestStage.Status",
      ScopedStageExecutionTracker::Status::kSucceeded, 1);
}

TEST_F(ScopedStageExecutionTrackerTest,
       DownstreamTrackerInheritsLogicalPageAndRecordsPageNavigatedOrClosed) {
  base::HistogramTester histogram_tester;
  ScopedStageExecutionTracker stage1 =
      ScopedStageExecutionTracker::CreateForRootStage("TestStage1",
                                                      logical_page());
  stage1.SetExecutionStatus(ScopedStageExecutionTracker::Status::kSucceeded);

  ScopedStageExecutionTracker stage2 =
      ScopedStageExecutionTracker::CreateForDownstreamStage("TestStage2",
                                                            stage1);
  PageContext::ClearLogicalPageHandleForTesting(
      web_contents()->GetPrimaryPage());

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentMediator.TestStage2.Status",
      ScopedStageExecutionTracker::Status::kPageNavigatedOrClosed, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentMediator.TestStage2.Latency", 0);
}

TEST_F(ScopedStageExecutionTrackerTest, SkippedRecordsStatusWithoutLatency) {
  base::HistogramTester histogram_tester;
  {
    ScopedStageExecutionTracker tracker =
        ScopedStageExecutionTracker::CreateForRootStage("TestStage",
                                                        logical_page());
    task_environment()->FastForwardBy(base::Milliseconds(50));
    tracker.SetExecutionStatus(ScopedStageExecutionTracker::Status::kSkipped);
  }
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentMediator.TestStage.Status",
      ScopedStageExecutionTracker::Status::kSkipped, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentMediator.TestStage.Latency", 0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentMediator.TestStage.TotalLatency", 0);
}

TEST_F(ScopedStageExecutionTrackerTest, FailedRecordsStatusWithoutLatency) {
  base::HistogramTester histogram_tester;
  {
    ScopedStageExecutionTracker tracker =
        ScopedStageExecutionTracker::CreateForRootStage("TestStage",
                                                        logical_page());
    task_environment()->FastForwardBy(base::Milliseconds(75));
    tracker.SetExecutionStatus(ScopedStageExecutionTracker::Status::kFailed);
  }
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentMediator.TestStage.Status",
      ScopedStageExecutionTracker::Status::kFailed, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentMediator.TestStage.Latency", 0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentMediator.TestStage.TotalLatency", 0);
}

TEST_F(ScopedStageExecutionTrackerTest, CancelledRecordsStatusWithoutLatency) {
  base::HistogramTester histogram_tester;
  {
    ScopedStageExecutionTracker tracker =
        ScopedStageExecutionTracker::CreateForRootStage("TestStage",
                                                        logical_page());
    task_environment()->FastForwardBy(base::Milliseconds(40));
    tracker.SetExecutionStatus(ScopedStageExecutionTracker::Status::kCancelled);
  }
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentMediator.TestStage.Status",
      ScopedStageExecutionTracker::Status::kCancelled, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentMediator.TestStage.Latency", 0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentMediator.TestStage.TotalLatency", 0);
}

TEST_F(ScopedStageExecutionTrackerTest,
       DestroyedWithoutStatusWhilePageValidRecordsCancelled) {
  base::HistogramTester histogram_tester;
  {
    ScopedStageExecutionTracker tracker =
        ScopedStageExecutionTracker::CreateForRootStage("TestStage",
                                                        logical_page());
    task_environment()->FastForwardBy(base::Milliseconds(40));
  }
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentMediator.TestStage.Status",
      ScopedStageExecutionTracker::Status::kCancelled, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentMediator.TestStage.Latency", 0);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentMediator.TestStage.TotalLatency", 0);
}

TEST_F(ScopedStageExecutionTrackerTest,
       MoveConstructionTransfersOwnershipAndPreservesElapsedLatency) {
  base::HistogramTester histogram_tester;
  {
    ScopedStageExecutionTracker source =
        ScopedStageExecutionTracker::CreateForRootStage("TestStage",
                                                        logical_page());
    task_environment()->FastForwardBy(base::Milliseconds(100));
    ScopedStageExecutionTracker moved(std::move(source));
    task_environment()->FastForwardBy(base::Milliseconds(150));
    moved.SetExecutionStatus(ScopedStageExecutionTracker::Status::kSucceeded);
  }

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentMediator.TestStage.Status",
      ScopedStageExecutionTracker::Status::kSucceeded, 1);
  histogram_tester.ExpectUniqueTimeSample(
      "OptimizationGuide.PageContentMediator.TestStage.Latency",
      base::Milliseconds(250), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "OptimizationGuide.PageContentMediator.TestStage.TotalLatency",
      base::Milliseconds(250), 1);
}

TEST_F(ScopedStageExecutionTrackerTest,
       MoveConstructionPreservesInvalidationCallback) {
  base::HistogramTester histogram_tester;
  std::optional<ScopedStageExecutionTracker> moved;
  {
    ScopedStageExecutionTracker source =
        ScopedStageExecutionTracker::CreateForRootStage("TestStage",
                                                        logical_page());
    moved.emplace(std::move(source));
  }

  PageContext::ClearLogicalPageHandleForTesting(
      web_contents()->GetPrimaryPage());

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentMediator.TestStage.Status",
      ScopedStageExecutionTracker::Status::kPageNavigatedOrClosed, 1);
}

TEST_F(ScopedStageExecutionTrackerTest,
       DestroyedOffSequencePostsCleanupToOriginatingSequence) {
  base::HistogramTester histogram_tester;
  ScopedStageExecutionTracker tracker =
      ScopedStageExecutionTracker::CreateForRootStage("TestStage",
                                                      logical_page());

  scoped_refptr<base::SequencedTaskRunner> background_runner =
      base::ThreadPool::CreateSequencedTaskRunner({});
  base::test::TestFuture<void> cleanup_flushed;
  // Post `DeleteSoon` from the background sequence before `PostTaskAndReply`
  // posts `cleanup_flushed` to the same FIFO originating sequence.
  background_runner->PostTaskAndReply(
      FROM_HERE,
      base::BindOnce([](ScopedStageExecutionTracker) {}, std::move(tracker)),
      cleanup_flushed.GetCallback());
  ASSERT_TRUE(cleanup_flushed.Wait());

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentMediator.TestStage.Status",
      ScopedStageExecutionTracker::Status::kCancelled, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentMediator.TestStage.Latency", 0);
}

TEST_F(ScopedStageExecutionTrackerTest,
       MoveConstructionPreservesDownstreamCumulativeTotalLatency) {
  base::HistogramTester histogram_tester;
  {
    ScopedStageExecutionTracker stage1 =
        ScopedStageExecutionTracker::CreateForRootStage("TestStage1",
                                                        logical_page());
    task_environment()->FastForwardBy(base::Milliseconds(100));
    stage1.SetExecutionStatus(ScopedStageExecutionTracker::Status::kSucceeded);

    ScopedStageExecutionTracker source =
        ScopedStageExecutionTracker::CreateForDownstreamStage("TestStage2",
                                                              stage1);
    task_environment()->FastForwardBy(base::Milliseconds(75));
    ScopedStageExecutionTracker moved(std::move(source));
    task_environment()->FastForwardBy(base::Milliseconds(125));
    moved.SetExecutionStatus(ScopedStageExecutionTracker::Status::kSucceeded);
  }

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentMediator.TestStage2.Status",
      ScopedStageExecutionTracker::Status::kSucceeded, 1);
  histogram_tester.ExpectUniqueTimeSample(
      "OptimizationGuide.PageContentMediator.TestStage2.Latency",
      base::Milliseconds(200), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "OptimizationGuide.PageContentMediator.TestStage2.TotalLatency",
      base::Milliseconds(300), 1);
}

TEST_F(ScopedStageExecutionTrackerTest,
       HasSucceededForReturnsFalseBeforeStatusSet) {
  LogicalPageHandle& handle = logical_page();
  ScopedStageExecutionTracker tracker =
      ScopedStageExecutionTracker::CreateForRootStage("TestStage", handle);
  EXPECT_FALSE(tracker.HasSucceededFor(handle));
}

TEST_F(ScopedStageExecutionTrackerTest,
       HasSucceededForReturnsTrueAfterSucceeded) {
  LogicalPageHandle& handle = logical_page();
  ScopedStageExecutionTracker tracker =
      ScopedStageExecutionTracker::CreateForRootStage("TestStage", handle);
  tracker.SetExecutionStatus(ScopedStageExecutionTracker::Status::kSucceeded);
  EXPECT_TRUE(tracker.HasSucceededFor(handle));
}

TEST_F(ScopedStageExecutionTrackerTest, HasSucceededForTransfersOnMove) {
  LogicalPageHandle& handle = logical_page();
  ScopedStageExecutionTracker tracker =
      ScopedStageExecutionTracker::CreateForRootStage("TestStage", handle);
  tracker.SetExecutionStatus(ScopedStageExecutionTracker::Status::kSucceeded);

  ScopedStageExecutionTracker moved(std::move(tracker));
  // NOLINTNEXTLINE(bugprone-use-after-move)
  EXPECT_FALSE(tracker.HasSucceededFor(handle));
  EXPECT_TRUE(moved.HasSucceededFor(handle));
}

TEST_F(ScopedStageExecutionTrackerTest,
       HasSucceededForReturnsFalseAfterHandleInvalidation) {
  LogicalPageHandle& handle = logical_page();
  ScopedStageExecutionTracker tracker =
      ScopedStageExecutionTracker::CreateForRootStage("TestStage", handle);
  tracker.SetExecutionStatus(ScopedStageExecutionTracker::Status::kSucceeded);

  PageContext::ClearLogicalPageHandleForTesting(
      web_contents()->GetPrimaryPage());
  EXPECT_FALSE(tracker.HasSucceededFor(logical_page()));
}

TEST_F(ScopedStageExecutionTrackerTest,
       HasSucceededForReturnsFalseForNonSucceededStatuses) {
  LogicalPageHandle& handle = logical_page();
  for (ScopedStageExecutionTracker::Status status :
       {ScopedStageExecutionTracker::Status::kSkipped,
        ScopedStageExecutionTracker::Status::kFailed,
        ScopedStageExecutionTracker::Status::kCancelled}) {
    ScopedStageExecutionTracker tracker =
        ScopedStageExecutionTracker::CreateForRootStage("TestStage", handle);
    tracker.SetExecutionStatus(status);
    EXPECT_FALSE(tracker.HasSucceededFor(handle));
  }
}

TEST_F(ScopedStageExecutionTrackerTest,
       HasSucceededForReturnsFalseForDifferentLogicalPage) {
  std::unique_ptr<content::WebContents> other_contents =
      CreateTestWebContents();
  LogicalPageHandle& handle = logical_page();
  LogicalPageHandle& other_handle = PageContext::GetOrCreateLogicalPageHandle(
      other_contents->GetPrimaryPage());

  ScopedStageExecutionTracker tracker =
      ScopedStageExecutionTracker::CreateForRootStage("TestStage", handle);
  tracker.SetExecutionStatus(ScopedStageExecutionTracker::Status::kSucceeded);

  EXPECT_TRUE(tracker.HasSucceededFor(handle));
  EXPECT_FALSE(tracker.HasSucceededFor(other_handle));
}

TEST_F(ScopedStageExecutionTrackerTest,
       HasSucceededForReturnsFalseDuringInvalidationCallback) {
  LogicalPageHandle& handle = logical_page();
  ScopedStageExecutionTracker tracker =
      ScopedStageExecutionTracker::CreateForRootStage("TestStage", handle);
  tracker.SetExecutionStatus(ScopedStageExecutionTracker::Status::kSucceeded);

  bool has_succeeded_during_invalidation = true;
  base::CallbackListSubscription sub =
      handle.RegisterInvalidatedCallback(base::BindLambdaForTesting([&]() {
        has_succeeded_during_invalidation = tracker.HasSucceededFor(handle);
      }));

  PageContext::ClearLogicalPageHandleForTesting(
      web_contents()->GetPrimaryPage());
  EXPECT_FALSE(has_succeeded_during_invalidation);
}

}  // namespace

}  // namespace page_content_annotations
