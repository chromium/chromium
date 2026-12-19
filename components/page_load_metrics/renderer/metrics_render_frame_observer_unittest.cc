// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_load_metrics/renderer/metrics_render_frame_observer.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "base/timer/mock_timer.h"
#include "base/unguessable_token.h"
#include "components/page_load_metrics/common/page_load_metrics.mojom.h"
#include "components/page_load_metrics/common/page_load_timing.h"
#include "components/page_load_metrics/common/test/weak_mock_timer.h"
#include "components/page_load_metrics/renderer/fake_page_timing_sender.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/web/web_performance_metrics_for_reporting.h"
#include "url/gurl.h"

namespace page_load_metrics {

// Implementation of the MetricsRenderFrameObserver class we're testing, with
// several virtual methods stubbed out to make the rest of the class more
// testable.
class TestMetricsRenderFrameObserver : public MetricsRenderFrameObserver,
                                       public test::WeakMockTimerProvider {
 public:
  explicit TestMetricsRenderFrameObserver(
      FakePageTimingSender::PageTimingRecorder* recorder)
      : MetricsRenderFrameObserver(nullptr), recorder_(recorder) {}

  std::unique_ptr<base::OneShotTimer> CreateTimer() override {
    auto timer = std::make_unique<test::WeakMockTimer>();
    SetMockTimer(timer->AsWeakPtr());
    return std::move(timer);
  }

  std::unique_ptr<PageTimingSender> CreatePageTimingSender(
      bool limited_sending_mode) override {
    return std::make_unique<FakePageTimingSender>(recorder_);
  }

  double GetNavigationStart() const override {
    EXPECT_NE(nullptr, fake_timing_.get());
    return fake_timing_->navigation_start.InSecondsFSinceUnixEpoch();
  }

  Timing GetTiming() const override {
    EXPECT_NE(nullptr, fake_timing_.get());
    return Timing(fake_timing_.Clone(),
                  PageTimingMetadataRecorder::MonotonicTiming());
  }

  mojom::CustomUserTimingMarkPtr GetCustomUserTimingMark() const override {
    return mojom::CustomUserTimingMark::New("fake_user_timing_mark",
                                            base::Milliseconds(100));
  }

  mojom::FontLoadingMetricsPtr GetFontLoadingMetrics() const override {
    return nullptr;
  }

  bool HasNoRenderFrame() const override { return false; }

  bool IsMainFrame() const override { return true; }

  void SetFakePageLoadTiming(const mojom::PageLoadTiming& timing) {
    fake_timing_ = timing.Clone();
  }

 private:
  mojom::PageLoadTimingPtr fake_timing_;
  raw_ptr<FakePageTimingSender::PageTimingRecorder> recorder_;
};

class MetricsRenderFrameObserverTest : public testing::Test {
 public:
  MetricsRenderFrameObserverTest() : observer_(&recorder_) {}

 protected:
  FakePageTimingSender::PageTimingRecorder recorder_;
  TestMetricsRenderFrameObserver observer_;
};

TEST_F(MetricsRenderFrameObserverTest, NoMetrics) {
  observer_.DidChangePerformanceTiming();
  ASSERT_EQ(nullptr, observer_.GetMockTimer());
  EXPECT_TRUE(recorder_.updates().empty());
}

TEST_F(MetricsRenderFrameObserverTest, SingleMetric) {
  base::Time nav_start = base::Time::FromSecondsSinceUnixEpoch(10);

  mojom::PageLoadTiming timing;
  page_load_metrics::InitPageLoadTimingForTest(&timing);
  timing.navigation_start = nav_start;
  observer_.SetFakePageLoadTiming(timing);

  observer_.DidStartNavigation(GURL(), std::nullopt);
  observer_.ReadyToCommitNavigation(nullptr);
  observer_.DidCommitProvisionalLoad(ui::PAGE_TRANSITION_LINK);
  observer_.GetMockTimer()->Fire();

  ASSERT_EQ(recorder_.updates().size(), 1u);
  EXPECT_TRUE(recorder_.updates().back().timing->Equals(timing));

  timing.parse_timing->parse_start = base::Milliseconds(10);
  observer_.SetFakePageLoadTiming(timing);
  observer_.DidChangePerformanceTiming();
  observer_.GetMockTimer()->Fire();

  ASSERT_EQ(recorder_.updates().size(), 2u);
  EXPECT_TRUE(recorder_.updates().back().timing->Equals(timing));
}

TEST_F(MetricsRenderFrameObserverTest,
       MainFrameIntersectionUpdateBeforeMetricsSenderCreated) {
  base::Time nav_start = base::Time::FromSecondsSinceUnixEpoch(10);

  observer_.OnMainFrameRectangleChanged(gfx::Rect(1, 2, 3, 4));

  mojom::PageLoadTiming timing;
  page_load_metrics::InitPageLoadTimingForTest(&timing);
  timing.navigation_start = nav_start;
  observer_.SetFakePageLoadTiming(timing);
  observer_.DidStartNavigation(GURL(), std::nullopt);
  observer_.ReadyToCommitNavigation(nullptr);
  observer_.DidCommitProvisionalLoad(ui::PAGE_TRANSITION_LINK);

  observer_.GetMockTimer()->Fire();
  ASSERT_EQ(recorder_.updates().size(), 1u);
  EXPECT_EQ(recorder_.updates().back().metadata->main_frame_rect,
            gfx::Rect(1, 2, 3, 4));
}

// Verify that when two CpuTimings come in, they're grouped into a single
// Message with the total being the sum of the two.
TEST_F(MetricsRenderFrameObserverTest, SingleCpuMetric) {
  base::Time nav_start = base::Time::FromSecondsSinceUnixEpoch(10);
  mojom::PageLoadTiming timing;

  page_load_metrics::InitPageLoadTimingForTest(&timing);
  timing.navigation_start = nav_start;
  observer_.SetFakePageLoadTiming(timing);
  observer_.DidStartNavigation(GURL(), std::nullopt);
  observer_.ReadyToCommitNavigation(nullptr);
  observer_.DidCommitProvisionalLoad(ui::PAGE_TRANSITION_LINK);

  // Send cpu timing updates and verify the expected result.
  observer_.DidChangeCpuTiming(base::Milliseconds(110), base::TimeDelta());
  observer_.DidChangeCpuTiming(base::Milliseconds(50), base::TimeDelta());
  observer_.GetMockTimer()->Fire();

  ASSERT_EQ(recorder_.updates().size(), 1u);
  const auto& cpu_timing = recorder_.updates().back().cpu_timing;
  EXPECT_EQ(cpu_timing->task_time, base::Milliseconds(160));
  EXPECT_EQ(cpu_timing->ad_task_time, base::TimeDelta());
}

TEST_F(MetricsRenderFrameObserverTest, SingleCpuMetricWithAdTime) {
  base::Time nav_start = base::Time::FromSecondsSinceUnixEpoch(42);

  mojom::PageLoadTiming timing;
  page_load_metrics::InitPageLoadTimingForTest(&timing);
  timing.navigation_start = nav_start;
  observer_.SetFakePageLoadTiming(timing);
  observer_.DidStartNavigation(GURL(), std::nullopt);
  observer_.ReadyToCommitNavigation(nullptr);
  observer_.DidCommitProvisionalLoad(ui::PAGE_TRANSITION_LINK);

  // Send cpu timing updates with ad time and verify the expected result.
  observer_.DidChangeCpuTiming(base::Milliseconds(110), base::Milliseconds(40));
  observer_.DidChangeCpuTiming(base::Milliseconds(50), base::Milliseconds(20));
  observer_.GetMockTimer()->Fire();

  ASSERT_EQ(recorder_.updates().size(), 1u);
  const auto& first_cpu_timing = recorder_.updates().back().cpu_timing;
  EXPECT_EQ(first_cpu_timing->task_time, base::Milliseconds(160));
  EXPECT_EQ(first_cpu_timing->ad_task_time, base::Milliseconds(60));

  // Verify that ad_task_time and task_time are properly reset after sending,
  // and subsequent timing updates are not accumulated on top of the previous
  // batch.
  observer_.DidChangeCpuTiming(base::Milliseconds(70), base::Milliseconds(30));
  observer_.GetMockTimer()->Fire();

  ASSERT_EQ(recorder_.updates().size(), 2u);
  const auto& second_cpu_timing = recorder_.updates().back().cpu_timing;
  EXPECT_EQ(second_cpu_timing->task_time, base::Milliseconds(70));
  EXPECT_EQ(second_cpu_timing->ad_task_time, base::Milliseconds(30));
}

TEST_F(MetricsRenderFrameObserverTest, MultipleMetricsAndSoftNavigations) {
  // Navigation start: 42 seconds after the Unix epoch.
  mojom::PageLoadTiming timing;
  page_load_metrics::InitPageLoadTimingForTest(&timing);
  timing.navigation_start = base::Time::FromSecondsSinceUnixEpoch(42);
  observer_.SetFakePageLoadTiming(timing);

  observer_.DidStartNavigation(GURL(), std::nullopt);
  observer_.ReadyToCommitNavigation(nullptr);
  observer_.DidCommitProvisionalLoad(ui::PAGE_TRANSITION_LINK);
  observer_.GetMockTimer()->Fire();
  ASSERT_EQ(recorder_.updates().size(), 1u);
  EXPECT_TRUE(recorder_.updates().back().timing->Equals(timing));

  // DOM content loaded: 100 milliseconds after navigation start.
  timing.document_timing->dom_content_loaded_event_start =
      base::Milliseconds(100);
  observer_.SetFakePageLoadTiming(timing);
  observer_.DidChangePerformanceTiming();
  observer_.GetMockTimer()->Fire();
  ASSERT_EQ(recorder_.updates().size(), 2u);
  EXPECT_TRUE(recorder_.updates().back().timing->Equals(timing));

  // LOAD: 200 milliseconds after navigation start.
  // First soft navigation: 221.1 milliseconds after navigation start.
  timing.document_timing->load_event_start = base::Milliseconds(200);
  observer_.SetFakePageLoadTiming(timing);
  observer_.DidChangePerformanceTiming();

  base::UnguessableToken token1 = base::UnguessableToken::Create();
  observer_.DidObserveSoftNavigation(blink::SoftNavigationMetricsForReporting{
      .performance_timeline_navigation_id = 2,
      .start_time = timing.navigation_start - base::Time::UnixEpoch() +
                    base::Milliseconds(221.1),
      .same_document_metrics_token = token1,
  });

  observer_.GetMockTimer()->Fire();
  ASSERT_EQ(recorder_.updates().size(), 3u);
  EXPECT_TRUE(recorder_.updates().back().timing->Equals(timing));
  ASSERT_EQ(recorder_.updates().back().soft_navigation_metrics.size(), 1u);
  const auto& soft_nav1 = recorder_.updates().back().soft_navigation_metrics[0];
  EXPECT_EQ(soft_nav1->performance_timeline_navigation_id, 2u);
  ASSERT_TRUE(soft_nav1->commit);
  EXPECT_EQ(soft_nav1->commit->start_time, base::Milliseconds(221.1));
  EXPECT_EQ(soft_nav1->commit->same_document_metrics_token, token1);
  EXPECT_FALSE(soft_nav1->first_contentful_paint.has_value());
  ASSERT_FALSE(observer_.GetMockTimer()->IsRunning());

  // Soft FCP: 250 milliseconds after navigation start.
  observer_.DidObserveSoftNavigationFirstContentfulPaint(
      2, timing.navigation_start - base::Time::UnixEpoch() +
             base::Milliseconds(250.0));
  observer_.GetMockTimer()->Fire();
  ASSERT_EQ(recorder_.updates().size(), 4u);
  ASSERT_EQ(recorder_.updates().back().soft_navigation_metrics.size(), 1u);
  const auto& soft_fcp = recorder_.updates().back().soft_navigation_metrics[0];
  EXPECT_EQ(soft_fcp->performance_timeline_navigation_id, 2u);
  EXPECT_FALSE(soft_fcp->commit);
  EXPECT_EQ(soft_fcp->first_contentful_paint, base::Milliseconds(250.0));
  ASSERT_FALSE(observer_.GetMockTimer()->IsRunning());

  // Soft LCP: 120 milliseconds after soft navigation start.
  observer_.DidObserveSoftLargestContentfulPaint(
      blink::LargestContentfulPaintDetailsForReporting{
          .image_paint_time =
              (timing.navigation_start - base::Time::UnixEpoch() +
               base::Milliseconds(120) + base::Milliseconds(221.1))
                  .InSecondsF(),
          .image_paint_size = 2500,
          .performance_timeline_navigation_id = 2});
  observer_.GetMockTimer()->Fire();
  ASSERT_EQ(recorder_.updates().size(), 5u);
  EXPECT_TRUE(recorder_.updates().back().soft_navigation_metrics.empty());
  ASSERT_EQ(recorder_.updates().back().soft_largest_contentful_paint.size(),
            1u);
  const auto& soft_lcp =
      recorder_.updates().back().soft_largest_contentful_paint[0];
  EXPECT_EQ(soft_lcp->performance_timeline_navigation_id, 2u);
  EXPECT_EQ(soft_lcp->largest_image_paint,
            base::Milliseconds(120) + base::Milliseconds(221.1));
  EXPECT_EQ(soft_lcp->largest_image_paint_size, 2500u);
  ASSERT_FALSE(observer_.GetMockTimer()->IsRunning());

  // Second soft navigation: 4020.71 milliseconds after navigation start.
  base::UnguessableToken token2 = base::UnguessableToken::Create();
  observer_.DidObserveSoftNavigation(blink::SoftNavigationMetricsForReporting{
      .performance_timeline_navigation_id = 3,
      .start_time = timing.navigation_start - base::Time::UnixEpoch() +
                    base::Milliseconds(4020.71),
      .same_document_metrics_token = token2,
  });

  observer_.GetMockTimer()->Fire();
  ASSERT_EQ(recorder_.updates().size(), 6u);
  EXPECT_TRUE(recorder_.updates().back().soft_largest_contentful_paint.empty());
  ASSERT_EQ(recorder_.updates().back().soft_navigation_metrics.size(), 1u);
  const auto& soft_nav2 = recorder_.updates().back().soft_navigation_metrics[0];
  EXPECT_EQ(soft_nav2->performance_timeline_navigation_id, 3u);
  ASSERT_TRUE(soft_nav2->commit);
  EXPECT_EQ(soft_nav2->commit->start_time, base::Milliseconds(4020.71));
  EXPECT_EQ(soft_nav2->commit->same_document_metrics_token, token2);
  EXPECT_FALSE(soft_nav2->first_contentful_paint.has_value());
  ASSERT_FALSE(observer_.GetMockTimer()->IsRunning());
}

TEST_F(MetricsRenderFrameObserverTest, SoftNavigationsWithInterleavedFCP) {
  base::Time nav_start = base::Time::FromSecondsSinceUnixEpoch(42);
  mojom::PageLoadTiming timing;
  page_load_metrics::InitPageLoadTimingForTest(&timing);
  timing.navigation_start = nav_start;
  observer_.SetFakePageLoadTiming(timing);

  observer_.DidStartNavigation(GURL(), std::nullopt);
  observer_.ReadyToCommitNavigation(nullptr);
  observer_.DidCommitProvisionalLoad(ui::PAGE_TRANSITION_LINK);
  observer_.GetMockTimer()->Fire();
  ASSERT_EQ(recorder_.updates().size(), 1u);

  // 1. Soft navigation 2 commits.
  base::UnguessableToken token2 = base::UnguessableToken::Create();
  observer_.DidObserveSoftNavigation(blink::SoftNavigationMetricsForReporting{
      .performance_timeline_navigation_id = 2,
      .start_time = timing.navigation_start - base::Time::UnixEpoch() +
                    base::Milliseconds(100),
      .same_document_metrics_token = token2,
  });
  // Flush IPC for navigation 2 commit.
  observer_.GetMockTimer()->Fire();
  ASSERT_EQ(recorder_.updates().size(), 2u);
  ASSERT_EQ(recorder_.updates().back().soft_navigation_metrics.size(), 1u);
  EXPECT_EQ(recorder_.updates()
                .back()
                .soft_navigation_metrics[0]
                ->performance_timeline_navigation_id,
            2u);

  // 2. Soft navigation 3 commits. Not sent yet.
  base::UnguessableToken token3 = base::UnguessableToken::Create();
  observer_.DidObserveSoftNavigation(blink::SoftNavigationMetricsForReporting{
      .performance_timeline_navigation_id = 3,
      .start_time = timing.navigation_start - base::Time::UnixEpoch() +
                    base::Milliseconds(200),
      .same_document_metrics_token = token3,
  });

  // 3. FCP for navigation 2 arrives asynchronously while navigation 3 is still
  // buffered. This appends a standalone FCP update for ID 2 to the queue.
  observer_.DidObserveSoftNavigationFirstContentfulPaint(
      2, timing.navigation_start - base::Time::UnixEpoch() +
             base::Milliseconds(150));

  // 4. Soft navigation 4 commits while navigation 2's standalone FCP is at
  // the back of the queue. This must not crash.
  base::UnguessableToken token4 = base::UnguessableToken::Create();
  observer_.DidObserveSoftNavigation(blink::SoftNavigationMetricsForReporting{
      .performance_timeline_navigation_id = 4,
      .start_time = timing.navigation_start - base::Time::UnixEpoch() +
                    base::Milliseconds(300),
      .same_document_metrics_token = token4,
  });

  // Fire the timer to flush the batch.
  observer_.GetMockTimer()->Fire();
  ASSERT_FALSE(observer_.GetMockTimer()->IsRunning());
  ASSERT_EQ(recorder_.updates().size(), 3u);

  // Verify that all three metrics were dispatched together in this single batch
  // in order: Nav 3 commit, Nav 2 FCP update, Nav 4 commit.
  const auto& batch = recorder_.updates().back().soft_navigation_metrics;
  ASSERT_EQ(batch.size(), 3u);

  EXPECT_EQ(batch[0]->performance_timeline_navigation_id, 3u);
  ASSERT_TRUE(batch[0]->commit);
  EXPECT_EQ(batch[0]->commit->start_time, base::Milliseconds(200));
  EXPECT_EQ(batch[0]->commit->same_document_metrics_token, token3);
  EXPECT_FALSE(batch[0]->first_contentful_paint.has_value());

  EXPECT_EQ(batch[1]->performance_timeline_navigation_id, 2u);
  EXPECT_FALSE(batch[1]->commit);
  EXPECT_EQ(batch[1]->first_contentful_paint, base::Milliseconds(150));

  EXPECT_EQ(batch[2]->performance_timeline_navigation_id, 4u);
  ASSERT_TRUE(batch[2]->commit);
  EXPECT_EQ(batch[2]->commit->start_time, base::Milliseconds(300));
  EXPECT_EQ(batch[2]->commit->same_document_metrics_token, token4);
  EXPECT_FALSE(batch[2]->first_contentful_paint.has_value());
}

TEST_F(MetricsRenderFrameObserverTest, MultipleNavigations) {
  base::Time nav_start = base::Time::FromSecondsSinceUnixEpoch(10);
  base::TimeDelta dom_event = base::Milliseconds(2);
  base::TimeDelta load_event = base::Milliseconds(2);

  mojom::PageLoadTiming timing;
  page_load_metrics::InitPageLoadTimingForTest(&timing);
  timing.navigation_start = nav_start;
  observer_.SetFakePageLoadTiming(timing);
  observer_.DidStartNavigation(GURL(), std::nullopt);
  observer_.ReadyToCommitNavigation(nullptr);
  observer_.DidCommitProvisionalLoad(ui::PAGE_TRANSITION_LINK);
  observer_.GetMockTimer()->Fire();
  ASSERT_EQ(recorder_.updates().size(), 1u);
  EXPECT_TRUE(recorder_.updates().back().timing->Equals(timing));

  timing.document_timing->dom_content_loaded_event_start = dom_event;
  timing.document_timing->load_event_start = load_event;
  observer_.SetFakePageLoadTiming(timing);
  observer_.DidChangePerformanceTiming();
  observer_.GetMockTimer()->Fire();
  ASSERT_EQ(recorder_.updates().size(), 2u);
  EXPECT_TRUE(recorder_.updates().back().timing->Equals(timing));

  base::Time nav_start_2 = base::Time::FromSecondsSinceUnixEpoch(100);
  base::TimeDelta dom_event_2 = base::Milliseconds(20);
  base::TimeDelta load_event_2 = base::Milliseconds(20);
  mojom::PageLoadTiming timing_2;
  page_load_metrics::InitPageLoadTimingForTest(&timing_2);
  timing_2.navigation_start = nav_start_2;

  observer_.SetMockTimer(nullptr);

  observer_.SetFakePageLoadTiming(timing_2);
  observer_.DidStartNavigation(GURL(), std::nullopt);
  observer_.ReadyToCommitNavigation(nullptr);
  observer_.DidCommitProvisionalLoad(ui::PAGE_TRANSITION_LINK);
  observer_.GetMockTimer()->Fire();
  ASSERT_EQ(recorder_.updates().size(), 3u);
  EXPECT_TRUE(recorder_.updates().back().timing->Equals(timing_2));

  timing_2.document_timing->dom_content_loaded_event_start = dom_event_2;
  timing_2.document_timing->load_event_start = load_event_2;
  observer_.SetFakePageLoadTiming(timing_2);
  observer_.DidChangePerformanceTiming();
  observer_.GetMockTimer()->Fire();
  ASSERT_EQ(recorder_.updates().size(), 4u);
  EXPECT_TRUE(recorder_.updates().back().timing->Equals(timing_2));
}

}  // namespace page_load_metrics
