// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_load_metrics/renderer/page_timing_metrics_sender.h"

#include <memory>
#include <utility>

#include "base/time/time.h"
#include "base/timer/mock_timer.h"
#include "base/unguessable_token.h"
#include "components/page_load_metrics/common/page_load_metrics.mojom.h"
#include "components/page_load_metrics/common/page_load_timing.h"
#include "components/page_load_metrics/renderer/fake_page_timing_sender.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/subresource_load_metrics.h"
#include "third_party/blink/public/common/use_counter/use_counter_feature.h"
#include "third_party/blink/public/mojom/navigation/navigation_type_for_navigation_api.mojom-shared.h"
#include "third_party/blink/public/mojom/use_counter/use_counter_feature.mojom-shared.h"
#include "third_party/blink/public/web/web_performance_metrics_for_reporting.h"

namespace page_load_metrics {

// Thin wrapper around PageTimingMetricsSender that provides access to the
// MockOneShotTimer instance.
class TestPageTimingMetricsSender : public PageTimingMetricsSender {
 public:
  explicit TestPageTimingMetricsSender(
      std::unique_ptr<PageTimingSender> page_timing_sender,
      mojom::PageLoadTimingPtr initial_timing,
      const PageTimingMetadataRecorder::MonotonicTiming& monotonic_timing)
      : PageTimingMetricsSender(std::move(page_timing_sender),
                                std::make_unique<base::MockOneShotTimer>(),
                                std::move(initial_timing),
                                monotonic_timing,
                                /* initial_request=*/nullptr,
                                /*is_main_frame=*/true) {}

  base::MockOneShotTimer* mock_timer() const {
    return static_cast<base::MockOneShotTimer*>(timer());
  }
};

class PageTimingMetricsSenderTest : public testing::Test {
 public:
  PageTimingMetricsSenderTest()
      : metrics_sender_(std::make_unique<TestPageTimingMetricsSender>(
            std::make_unique<FakePageTimingSender>(&recorder_),
            CreatePageLoadTiming(),
            PageTimingMetadataRecorder::MonotonicTiming())) {}

 protected:
  FakePageTimingSender::PageTimingRecorder recorder_;
  std::unique_ptr<TestPageTimingMetricsSender> metrics_sender_;
};

TEST_F(PageTimingMetricsSenderTest, Basic) {
  base::Time nav_start = base::Time::FromSecondsSinceUnixEpoch(10);

  mojom::PageLoadTiming timing;
  InitPageLoadTimingForTest(&timing);
  timing.navigation_start = nav_start;

  metrics_sender_->Update(timing.Clone(),
                          PageTimingMetadataRecorder::MonotonicTiming());

  ASSERT_TRUE(metrics_sender_->mock_timer()->IsRunning());
  metrics_sender_->mock_timer()->Fire();
  EXPECT_FALSE(metrics_sender_->mock_timer()->IsRunning());

  ASSERT_EQ(recorder_.updates().size(), 1u);
  EXPECT_TRUE(recorder_.updates().back().timing->Equals(timing));

  // Attempt to send the same timing instance again. The send should be
  // suppressed, since the timing instance hasn't changed since the last send.
  metrics_sender_->Update(timing.Clone(),
                          PageTimingMetadataRecorder::MonotonicTiming());
  EXPECT_FALSE(metrics_sender_->mock_timer()->IsRunning());
  EXPECT_EQ(recorder_.updates().size(), 1u);
}

TEST_F(PageTimingMetricsSenderTest, CoalesceMultipleTimings) {
  base::Time nav_start = base::Time::FromSecondsSinceUnixEpoch(10);
  base::TimeDelta load_event = base::Milliseconds(4);

  mojom::PageLoadTiming timing;
  InitPageLoadTimingForTest(&timing);
  timing.navigation_start = nav_start;

  metrics_sender_->Update(timing.Clone(),
                          PageTimingMetadataRecorder::MonotonicTiming());
  ASSERT_TRUE(metrics_sender_->mock_timer()->IsRunning());

  // Send an updated PageLoadTiming before the timer has fired. When the timer
  // fires, the updated PageLoadTiming should be sent.
  timing.document_timing->load_event_start = load_event;
  metrics_sender_->Update(timing.Clone(),
                          PageTimingMetadataRecorder::MonotonicTiming());

  // Firing the timer should trigger sending of the SendTiming call with
  // the most recently provided PageLoadTiming instance.
  metrics_sender_->mock_timer()->Fire();
  EXPECT_FALSE(metrics_sender_->mock_timer()->IsRunning());
  ASSERT_EQ(recorder_.updates().size(), 1u);
  EXPECT_TRUE(recorder_.updates().back().timing->Equals(timing));
}

TEST_F(PageTimingMetricsSenderTest, MultipleTimings) {
  base::Time nav_start = base::Time::FromSecondsSinceUnixEpoch(10);
  base::TimeDelta load_event = base::Milliseconds(4);

  mojom::PageLoadTiming timing;
  InitPageLoadTimingForTest(&timing);
  timing.navigation_start = nav_start;

  metrics_sender_->Update(timing.Clone(),
                          PageTimingMetadataRecorder::MonotonicTiming());
  ASSERT_TRUE(metrics_sender_->mock_timer()->IsRunning());
  metrics_sender_->mock_timer()->Fire();
  EXPECT_FALSE(metrics_sender_->mock_timer()->IsRunning());
  ASSERT_EQ(recorder_.updates().size(), 1u);
  EXPECT_TRUE(recorder_.updates().back().timing->Equals(timing));

  // Send an updated PageLoadTiming after the timer for the first send request
  // has fired, and verify that a second timing is sent.
  timing.document_timing->load_event_start = load_event;
  metrics_sender_->Update(timing.Clone(),
                          PageTimingMetadataRecorder::MonotonicTiming());
  ASSERT_TRUE(metrics_sender_->mock_timer()->IsRunning());
  metrics_sender_->mock_timer()->Fire();
  EXPECT_FALSE(metrics_sender_->mock_timer()->IsRunning());
  ASSERT_EQ(recorder_.updates().size(), 2u);
  EXPECT_TRUE(recorder_.updates().back().timing->Equals(timing));
}

TEST_F(PageTimingMetricsSenderTest, SendTimingOnSendLatest) {
  mojom::PageLoadTiming timing;
  InitPageLoadTimingForTest(&timing);
  timing.navigation_start = base::Time::FromSecondsSinceUnixEpoch(10);

  metrics_sender_->Update(timing.Clone(),
                          PageTimingMetadataRecorder::MonotonicTiming());
  ASSERT_TRUE(metrics_sender_->mock_timer()->IsRunning());

  metrics_sender_->SendLatest();
  EXPECT_FALSE(metrics_sender_->mock_timer()->IsRunning());
  ASSERT_EQ(recorder_.updates().size(), 1u);
  EXPECT_TRUE(recorder_.updates().back().timing->Equals(timing));
}

TEST_F(PageTimingMetricsSenderTest, SendSubresourceLoadMetrics) {
  blink::SubresourceLoadMetrics metrics{
      .number_of_subresources_loaded = 5,
      .number_of_subresource_loads_handled_by_service_worker = 2,
      .service_worker_subresource_load_metrics =
          blink::ServiceWorkerSubresourceLoadMetrics{
              .mock_handled = true,
              .mock_fallback = true,
          },
  };
  metrics_sender_->DidObserveSubresourceLoad(metrics);
  metrics_sender_->mock_timer()->Fire();

  ASSERT_EQ(recorder_.updates().size(), 1u);
  ASSERT_TRUE(recorder_.updates().back().subresource_load_metrics.has_value());
  EXPECT_EQ(*recorder_.updates().back().subresource_load_metrics, metrics);
}

TEST_F(PageTimingMetricsSenderTest, SendSingleFeature) {
  blink::UseCounterFeature feature = {
      blink::mojom::UseCounterFeatureType::kWebFeature, 0};

  metrics_sender_->DidObserveNewFeatureUsage(feature);
  metrics_sender_->mock_timer()->Fire();

  ASSERT_EQ(recorder_.updates().size(), 1u);
  EXPECT_THAT(recorder_.updates().back().new_features,
              testing::ElementsAre(feature));
}

TEST_F(PageTimingMetricsSenderTest, SendMultipleFeatures) {
  blink::UseCounterFeature feature_0 = {
      blink::mojom::UseCounterFeatureType::kWebFeature, 0};
  blink::UseCounterFeature feature_1 = {
      blink::mojom::UseCounterFeatureType::kCssProperty, 1};
  blink::UseCounterFeature feature_2 = {
      blink::mojom::UseCounterFeatureType::kAnimatedCssProperty, 2};
  blink::UseCounterFeature feature_3 = {
      blink::mojom::UseCounterFeatureType::kWebDXFeature, 3};

  metrics_sender_->DidObserveNewFeatureUsage(feature_0);
  metrics_sender_->DidObserveNewFeatureUsage(feature_1);
  metrics_sender_->DidObserveNewFeatureUsage(feature_2);
  metrics_sender_->DidObserveNewFeatureUsage(feature_3);
  metrics_sender_->mock_timer()->Fire();

  ASSERT_EQ(recorder_.updates().size(), 1u);
  EXPECT_THAT(recorder_.updates().back().new_features,
              testing::UnorderedElementsAre(feature_0, feature_1, feature_2,
                                            feature_3));
}

TEST_F(PageTimingMetricsSenderTest, SendDuplicatedFeatures) {
  blink::UseCounterFeature feature = {
      blink::mojom::UseCounterFeatureType::kWebFeature, 0};

  metrics_sender_->DidObserveNewFeatureUsage(feature);
  metrics_sender_->DidObserveNewFeatureUsage(feature);
  metrics_sender_->mock_timer()->Fire();

  ASSERT_EQ(recorder_.updates().size(), 1u);
  EXPECT_THAT(recorder_.updates().back().new_features,
              testing::ElementsAre(feature));
}

TEST_F(PageTimingMetricsSenderTest, SendMultipleFeaturesTwice) {
  blink::UseCounterFeature feature_0 = {
      blink::mojom::UseCounterFeatureType::kWebFeature, 0};
  blink::UseCounterFeature feature_1 = {
      blink::mojom::UseCounterFeatureType::kCssProperty, 1};
  blink::UseCounterFeature feature_2 = {
      blink::mojom::UseCounterFeatureType::kAnimatedCssProperty, 2};
  blink::UseCounterFeature feature_3 = {
      blink::mojom::UseCounterFeatureType::kWebDXFeature, 3};

  metrics_sender_->DidObserveNewFeatureUsage(feature_0);
  metrics_sender_->DidObserveNewFeatureUsage(feature_1);
  metrics_sender_->DidObserveNewFeatureUsage(feature_0);
  metrics_sender_->mock_timer()->Fire();

  ASSERT_EQ(recorder_.updates().size(), 1u);
  EXPECT_THAT(recorder_.updates()[0].new_features,
              testing::UnorderedElementsAre(feature_0, feature_1));

  // Previously observed features should not be re-sent in a subsequent batch.
  metrics_sender_->DidObserveNewFeatureUsage(feature_0);
  metrics_sender_->DidObserveNewFeatureUsage(feature_1);
  metrics_sender_->DidObserveNewFeatureUsage(feature_2);
  metrics_sender_->DidObserveNewFeatureUsage(feature_3);
  metrics_sender_->mock_timer()->Fire();

  ASSERT_EQ(recorder_.updates().size(), 2u);
  EXPECT_THAT(recorder_.updates()[1].new_features,
              testing::UnorderedElementsAre(feature_2, feature_3));
}

TEST_F(PageTimingMetricsSenderTest, SendPageRenderData) {
  metrics_sender_->DidObserveLayoutShift(
      0.5, false, /*performance_timeline_navigation_id=*/1);
  metrics_sender_->DidObserveLayoutShift(
      0.5, false, /*performance_timeline_navigation_id=*/1);
  metrics_sender_->DidObserveLayoutShift(
      0.5, true, /*performance_timeline_navigation_id=*/1);

  metrics_sender_->mock_timer()->Fire();

  ASSERT_EQ(recorder_.updates().size(), 1u);
  const auto& shifts =
      recorder_.updates().back().render_data->new_layout_shifts;
  ASSERT_EQ(shifts.size(), 3u);
  EXPECT_FLOAT_EQ(shifts[0]->layout_shift_score, 0.5);
  EXPECT_FALSE(shifts[0]->after_input_or_scroll);
  EXPECT_EQ(shifts[0]->performance_timeline_navigation_id, 1u);
  EXPECT_FLOAT_EQ(shifts[1]->layout_shift_score, 0.5);
  EXPECT_FALSE(shifts[1]->after_input_or_scroll);
  EXPECT_EQ(shifts[1]->performance_timeline_navigation_id, 1u);
  EXPECT_FLOAT_EQ(shifts[2]->layout_shift_score, 0.5);
  EXPECT_TRUE(shifts[2]->after_input_or_scroll);
  EXPECT_EQ(shifts[2]->performance_timeline_navigation_id, 1u);
}

TEST_F(PageTimingMetricsSenderTest, SendMainFrameRect) {
  metrics_sender_->OnMainFrameRectangleChanged(gfx::Rect(0, 0, 1, 1));
  metrics_sender_->mock_timer()->Fire();

  ASSERT_EQ(recorder_.updates().size(), 1u);
  EXPECT_EQ(recorder_.updates().back().metadata->main_frame_rect,
            gfx::Rect(0, 0, 1, 1));
}

TEST_F(PageTimingMetricsSenderTest, SendMainFrameViewportRect) {
  metrics_sender_->OnMainFrameViewportRectangleChanged(gfx::Rect(2, 2, 1, 1));
  metrics_sender_->mock_timer()->Fire();

  ASSERT_EQ(recorder_.updates().size(), 1u);
  EXPECT_EQ(recorder_.updates().back().metadata->main_frame_viewport_rect,
            gfx::Rect(2, 2, 1, 1));
}

TEST_F(PageTimingMetricsSenderTest, SendInteractions) {
  base::TimeDelta interaction_duration_1 = base::Milliseconds(90);
  base::TimeTicks interaction_start_1 = base::TimeTicks::Now();
  base::TimeTicks interaction_end_1 =
      interaction_start_1 + interaction_duration_1;
  base::TimeDelta interaction_duration_2 = base::Milliseconds(600);
  base::TimeTicks interaction_start_2 =
      base::TimeTicks::Now() + base::Milliseconds(2000);
  base::TimeTicks interaction_end_2 =
      interaction_start_2 + interaction_duration_2;

  // max_event_queued and max_event_commit_finish is irrelevant to this test.
  metrics_sender_->DidObserveUserInteraction(
      interaction_start_1, base::TimeTicks(), base::TimeTicks(),
      base::TimeTicks(), interaction_end_1, /*interaction_offset=*/0,
      /*performance_timeline_navigation_id=*/1);
  metrics_sender_->DidObserveUserInteraction(
      interaction_start_2, base::TimeTicks(), base::TimeTicks(),
      base::TimeTicks(), interaction_end_2, /*interaction_offset=*/1,
      /*performance_timeline_navigation_id=*/1);

  metrics_sender_->mock_timer()->Fire();

  ASSERT_EQ(recorder_.updates().size(), 1u);
  const auto& timings = recorder_.updates().back().event_timings;
  ASSERT_EQ(timings.size(), 2u);
  EXPECT_EQ(timings[0]->duration, interaction_duration_1);
  EXPECT_EQ(timings[0]->interaction_id, 0u);
  EXPECT_EQ(timings[1]->duration, interaction_duration_2);
  EXPECT_EQ(timings[1]->interaction_id, 1u);
}

TEST_F(PageTimingMetricsSenderTest, FirstContentfulPaintForcesSend) {
  mojom::PageLoadTiming timing;
  InitPageLoadTimingForTest(&timing);
  timing.paint_timing->first_contentful_paint = base::Seconds(1);

  // Updating when |timing| has FCP will cause the metrics to be sent urgently.
  metrics_sender_->Update(timing.Clone(),
                          PageTimingMetadataRecorder::MonotonicTiming());
  EXPECT_EQ(metrics_sender_->mock_timer()->GetCurrentDelay(),
            base::Milliseconds(0));
  metrics_sender_->mock_timer()->Fire();

  ASSERT_EQ(recorder_.updates().size(), 1u);
  EXPECT_TRUE(recorder_.updates().back().timing->Equals(timing));
}

TEST_F(PageTimingMetricsSenderTest, LocalFontCacheSubresourceForcesUrgentSend) {
  // First send regular timing so have_sent_ipc_ is true (normal buffer delay).
  mojom::PageLoadTiming timing;
  InitPageLoadTimingForTest(&timing);
  timing.navigation_start = base::Time::FromSecondsSinceUnixEpoch(10);
  metrics_sender_->Update(timing.Clone(),
                          PageTimingMetadataRecorder::MonotonicTiming());
  metrics_sender_->mock_timer()->Fire();
  ASSERT_EQ(recorder_.updates().size(), 1u);

  // Normal subresource load uses standard buffering delay (> 0ms).
  blink::SubresourceLoadMetrics subresource_metrics;
  subresource_metrics.number_of_subresources_loaded = 1;
  metrics_sender_->DidObserveSubresourceLoad(subresource_metrics);
  EXPECT_GT(metrics_sender_->mock_timer()->GetCurrentDelay(),
            base::Milliseconds(0));

  // Local font cache load forces urgent send (0ms delay).
  subresource_metrics.number_of_subresource_loads_from_local_font_cache = 1;
  metrics_sender_->DidObserveSubresourceLoad(subresource_metrics);
  EXPECT_EQ(metrics_sender_->mock_timer()->GetCurrentDelay(),
            base::Milliseconds(0));
  metrics_sender_->mock_timer()->Fire();
  ASSERT_EQ(recorder_.updates().size(), 2u);
  ASSERT_TRUE(recorder_.updates().back().subresource_load_metrics.has_value());
  EXPECT_EQ(*recorder_.updates().back().subresource_load_metrics,
            subresource_metrics);

  // Subsequent normal subresource load returns to standard buffering delay
  // (> 0ms) because number_of_subresource_loads_from_local_font_cache did not
  // increase.
  subresource_metrics.number_of_subresources_loaded = 2;
  metrics_sender_->DidObserveSubresourceLoad(subresource_metrics);
  EXPECT_GT(metrics_sender_->mock_timer()->GetCurrentDelay(),
            base::Milliseconds(0));
  metrics_sender_->mock_timer()->Fire();
  ASSERT_EQ(recorder_.updates().size(), 3u);
  ASSERT_TRUE(recorder_.updates().back().subresource_load_metrics.has_value());
  EXPECT_EQ(*recorder_.updates().back().subresource_load_metrics,
            subresource_metrics);
}

TEST_F(PageTimingMetricsSenderTest,
       CoalesceSoftNavigationCommitAndFirstContentfulPaint) {
  base::UnguessableToken token2 = base::UnguessableToken::Create();
  base::TimeTicks slicing_time2 = base::TimeTicks() + base::Milliseconds(1000);
  metrics_sender_->DidObserveSoftNavigation(
      blink::SoftNavigationMetricsForReporting{
          .performance_timeline_navigation_id = 2,
          .start_time = base::Milliseconds(100),
          .soft_navigation_slicing_time = slicing_time2,
          .navigation_type =
              blink::mojom::NavigationTypeForNavigationApi::kPush,
          .same_document_metrics_token = token2,
      });

  // Buffer a second soft navigation before FCP for the first arrives, ensuring
  // in-place coalescing matches by navigation ID rather than only the last
  // entry.
  base::UnguessableToken token3 = base::UnguessableToken::Create();
  metrics_sender_->DidObserveSoftNavigation(
      blink::SoftNavigationMetricsForReporting{
          .performance_timeline_navigation_id = 3,
          .start_time = base::Milliseconds(200),
          .navigation_type =
              blink::mojom::NavigationTypeForNavigationApi::kTraverse,
          .same_document_metrics_token = token3,
      });

  // FCP for soft navigation 2 arrives while its commit is still buffered.
  metrics_sender_->DidObserveSoftNavigationFirstContentfulPaint(
      2, base::Milliseconds(150));

  ASSERT_TRUE(metrics_sender_->mock_timer()->IsRunning());
  metrics_sender_->mock_timer()->Fire();
  EXPECT_FALSE(metrics_sender_->mock_timer()->IsRunning());

  ASSERT_EQ(recorder_.updates().size(), 1u);
  const auto& first_batch = recorder_.updates()[0].soft_navigation_metrics;
  ASSERT_EQ(first_batch.size(), 2u);

  EXPECT_EQ(first_batch[0]->performance_timeline_navigation_id, 2u);
  ASSERT_TRUE(first_batch[0]->commit);
  EXPECT_EQ(first_batch[0]->commit->start_time, base::Milliseconds(100));
  EXPECT_EQ(first_batch[0]->commit->soft_navigation_slicing_time,
            slicing_time2);
  EXPECT_EQ(first_batch[0]->commit->navigation_type,
            blink::mojom::NavigationTypeForNavigationApi::kPush);
  EXPECT_EQ(first_batch[0]->commit->same_document_metrics_token, token2);
  EXPECT_EQ(first_batch[0]->first_contentful_paint, base::Milliseconds(150));

  EXPECT_EQ(first_batch[1]->performance_timeline_navigation_id, 3u);
  ASSERT_TRUE(first_batch[1]->commit);
  EXPECT_EQ(first_batch[1]->commit->start_time, base::Milliseconds(200));
  EXPECT_EQ(first_batch[1]->commit->navigation_type,
            blink::mojom::NavigationTypeForNavigationApi::kTraverse);
  EXPECT_EQ(first_batch[1]->commit->same_document_metrics_token, token3);
  EXPECT_FALSE(first_batch[1]->first_contentful_paint.has_value());

  // FCP for soft navigation 3 arrives after its commit was already sent, so it
  // is dispatched as a standalone entry in a new batch.
  metrics_sender_->DidObserveSoftNavigationFirstContentfulPaint(
      3, base::Milliseconds(250));
  ASSERT_TRUE(metrics_sender_->mock_timer()->IsRunning());
  metrics_sender_->mock_timer()->Fire();
  EXPECT_FALSE(metrics_sender_->mock_timer()->IsRunning());

  ASSERT_EQ(recorder_.updates().size(), 2u);
  const auto& second_batch = recorder_.updates()[1].soft_navigation_metrics;
  ASSERT_EQ(second_batch.size(), 1u);
  EXPECT_EQ(second_batch[0]->performance_timeline_navigation_id, 3u);
  EXPECT_FALSE(second_batch[0]->commit);
  EXPECT_EQ(second_batch[0]->first_contentful_paint, base::Milliseconds(250));
}

}  // namespace page_load_metrics
