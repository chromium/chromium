// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/actor/renderer/renderer_page_stability_metrics.h"

#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "components/actor/core/page_stability_metrics_common.h"
#include "components/page_content_annotations/core/page_stability_state.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace actor {

namespace {

using page_content_annotations::PageStabilityState;

class RendererPageStabilityMetricsTest : public testing::Test {
 protected:
  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::HistogramTester histogram_tester_;
};

TEST_F(RendererPageStabilityMetricsTest,
       ZeroStartDelayDoesNotRecordDelayMetrics) {
  RendererPageStabilityMetrics metrics;
  metrics.Start();
  metrics.WillMoveToState(PageStabilityState::kMonitorStartDelay);
  metrics.OnStartDelay(base::TimeDelta());
  metrics.WillMoveToState(PageStabilityState::kWaitForNavigation);
  metrics.WillMoveToState(PageStabilityState::kStartMonitoring);

  task_environment_.FastForwardBy(base::Milliseconds(250));
  metrics.OnPaintStabilityReached();
  metrics.WillMoveToState(PageStabilityState::kMonitorCompleted);
  metrics.WillMoveToState(PageStabilityState::kInvokeCallback);
  metrics.WillMoveToState(PageStabilityState::kDone);

  histogram_tester_.ExpectTotalCount(
      kActorRendererPageStabilityExitedStartDelayOnFirstPaintMetricName, 0);
  histogram_tester_.ExpectUniqueTimeSample(
      kActorRendererPageStabilityTimeFromMonitoringToPaintStabilityMetricName,
      base::Milliseconds(250), 1);
  histogram_tester_.ExpectUniqueTimeSample(
      kActorRendererPageStabilityTotalTimeToPaintStabilityMetricName,
      base::Milliseconds(250), 1);
}

TEST_F(RendererPageStabilityMetricsTest, PositiveStartDelayFullWait) {
  RendererPageStabilityMetrics metrics;
  metrics.Start();
  metrics.WillMoveToState(PageStabilityState::kMonitorStartDelay);
  metrics.OnStartDelay(base::Seconds(1));

  task_environment_.FastForwardBy(base::Seconds(1));
  metrics.WillMoveToState(PageStabilityState::kWaitForNavigation);
  metrics.WillMoveToState(PageStabilityState::kStartMonitoring);

  task_environment_.FastForwardBy(base::Milliseconds(400));
  metrics.OnPaintStabilityReached();
  metrics.WillMoveToState(PageStabilityState::kMonitorCompleted);
  metrics.WillMoveToState(PageStabilityState::kInvokeCallback);
  metrics.WillMoveToState(PageStabilityState::kDone);

  histogram_tester_.ExpectUniqueSample(
      kActorRendererPageStabilityExitedStartDelayOnFirstPaintMetricName, false,
      1);
  histogram_tester_.ExpectUniqueTimeSample(
      kActorRendererPageStabilityTimeFromMonitoringToPaintStabilityMetricName,
      base::Milliseconds(400), 1);
  histogram_tester_.ExpectUniqueTimeSample(
      kActorRendererPageStabilityTotalTimeToPaintStabilityMetricName,
      base::Milliseconds(1400), 1);
  histogram_tester_.ExpectUniqueTimeSample(
      kActorRendererPageStabilityTotalTimeToStableMetricName,
      base::Milliseconds(1400), 1);
  histogram_tester_.ExpectUniqueTimeSample(
      kActorRendererPageStabilityTimeFromMonitoringToStableMetricName,
      base::Milliseconds(400), 1);
}

TEST_F(RendererPageStabilityMetricsTest, PositiveStartDelayExitedEarly) {
  RendererPageStabilityMetrics metrics;
  metrics.Start();
  metrics.WillMoveToState(PageStabilityState::kMonitorStartDelay);
  metrics.OnStartDelay(base::Seconds(1));

  // Simulate first paint exiting start delay early at 200ms.
  task_environment_.FastForwardBy(base::Milliseconds(200));
  metrics.OnInteractionContentfulPaint();
  metrics.WillMoveToState(PageStabilityState::kWaitForNavigation);
  metrics.WillMoveToState(PageStabilityState::kStartMonitoring);

  // Subsequent paint timeout completes 1000ms after first paint (t = 1200ms).
  task_environment_.FastForwardBy(base::Seconds(1));
  metrics.OnPaintStabilityReached();
  metrics.WillMoveToState(PageStabilityState::kMonitorCompleted);
  metrics.WillMoveToState(PageStabilityState::kInvokeCallback);
  metrics.WillMoveToState(PageStabilityState::kDone);

  histogram_tester_.ExpectUniqueSample(
      kActorRendererPageStabilityExitedStartDelayOnFirstPaintMetricName, true,
      1);
  histogram_tester_.ExpectUniqueTimeSample(
      kActorRendererPageStabilityTimeFromMonitoringToPaintStabilityMetricName,
      base::Seconds(1), 1);
  histogram_tester_.ExpectUniqueTimeSample(
      kActorRendererPageStabilityTotalTimeToPaintStabilityMetricName,
      base::Milliseconds(1200), 1);
  histogram_tester_.ExpectUniqueTimeSample(
      kActorRendererPageStabilityTotalTimeToStableMetricName,
      base::Milliseconds(1200), 1);
}

TEST_F(RendererPageStabilityMetricsTest,
       PositiveStartDelayAbortedDoesNotRecordDelayMetrics) {
  for (PageStabilityState abort_state :
       {PageStabilityState::kTimeout, PageStabilityState::kRenderFrameGoingAway,
        PageStabilityState::kMojoDisconnected}) {
    base::HistogramTester local_histogram_tester;
    RendererPageStabilityMetrics metrics;
    metrics.Start();
    metrics.WillMoveToState(PageStabilityState::kMonitorStartDelay);
    metrics.OnStartDelay(base::Seconds(1));

    task_environment_.FastForwardBy(base::Milliseconds(300));
    metrics.WillMoveToState(abort_state);
    if (abort_state != PageStabilityState::kMojoDisconnected) {
      metrics.WillMoveToState(PageStabilityState::kInvokeCallback);
    }
    metrics.WillMoveToState(PageStabilityState::kDone);

    local_histogram_tester.ExpectTotalCount(
        kActorRendererPageStabilityExitedStartDelayOnFirstPaintMetricName, 0);
    local_histogram_tester.ExpectTotalCount(
        kActorRendererPageStabilityTotalTimeToPaintStabilityMetricName, 0);
  }
}

}  // namespace

}  // namespace actor
