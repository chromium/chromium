// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/browser/reporting/browser_histogram/browser_histogram_event_controller.h"

#include <cstdint>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/metrics/histogram_base.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_samples.h"
#include "base/metrics/metrics_hashes.h"
#include "base/metrics/statistics_recorder.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "components/enterprise/browser/reporting/reporting_features.h"
#include "components/enterprise/common/proto/synced_from_google3/chrome_reporting_entity.pb.h"
#include "components/policy/core/common/cloud/cloud_policy_client.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/metrics_proto/histogram_event.pb.h"

namespace enterprise_reporting {

namespace {

enum class TestSampleEnum {
  kZero = 0,
  kOne = 1,
  kTwo = 2,
  kMaxValue = kTwo,
};

void ExpectSamplesEqual(const base::HistogramSamples& actual,
                        const base::HistogramSamples& expected) {
  EXPECT_EQ(actual.TotalCount(), expected.TotalCount());
  EXPECT_EQ(actual.sum(), expected.sum());

  std::unique_ptr<base::SampleCountIterator> actual_it = actual.Iterator();
  std::unique_ptr<base::SampleCountIterator> expected_it = expected.Iterator();
  while (!actual_it->Done() && !expected_it->Done()) {
    base::HistogramBase::Sample32 actual_min = 0;
    int64_t actual_max = 0;
    base::HistogramBase::Count32 actual_count = 0;
    actual_it->Get(&actual_min, &actual_max, &actual_count);

    base::HistogramBase::Sample32 expected_min = 0;
    int64_t expected_max = 0;
    base::HistogramBase::Count32 expected_count = 0;
    expected_it->Get(&expected_min, &expected_max, &expected_count);

    EXPECT_EQ(actual_min, expected_min);
    EXPECT_EQ(actual_max, expected_max);
    EXPECT_EQ(actual_count, expected_count);

    actual_it->Next();
    expected_it->Next();
  }
  EXPECT_TRUE(actual_it->Done());
  EXPECT_TRUE(expected_it->Done());
}

}  // namespace

class BrowserHistogramEventControllerTest : public testing::Test {
 protected:
  BrowserHistogramEventController::UploadCallback MakeCaptureCallback() {
    return base::BindRepeating(
        [](std::vector<::chrome::cros::reporting::proto::Event>* events,
           ::chrome::cros::reporting::proto::Event event,
           BrowserHistogramEventController::UploadDoneCallback done_callback) {
          events->push_back(std::move(event));
          std::move(done_callback)
              .Run(
                  policy::CloudPolicyClient::Result(policy::DM_STATUS_SUCCESS));
        },
        &captured_events_);
  }

  std::unique_ptr<base::StatisticsRecorder> statistics_recorder_ =
      base::StatisticsRecorder::CreateTemporaryForTesting();
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  std::vector<::chrome::cros::reporting::proto::Event> captured_events_;
};

TEST_F(BrowserHistogramEventControllerTest,
       InactiveControllerIgnoresSamplesAndDeactivatingClearsState) {
  static constexpr std::string_view kAllowlist[] = {
      "Enterprise.Test.BrowserHistogram.ActiveToggle",
  };

  BrowserHistogramEventController controller(MakeCaptureCallback(), kAllowlist);
  EXPECT_FALSE(controller.IsActive());

  base::UmaHistogramBoolean(kAllowlist[0], true);
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(controller.HasPendingHistograms());
  EXPECT_EQ(controller.PendingHistogramCountForTesting(), 0u);

  controller.SetActive(true);
  EXPECT_TRUE(controller.IsActive());

  base::UmaHistogramBoolean(kAllowlist[0], true);
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(controller.HasPendingHistograms());
  EXPECT_EQ(controller.PendingHistogramCountForTesting(), 1u);

  controller.SetActive(false);
  EXPECT_FALSE(controller.IsActive());
  EXPECT_FALSE(controller.HasPendingHistograms());
  EXPECT_EQ(controller.PendingHistogramCountForTesting(), 0u);

  task_environment_.FastForwardBy(
      kChromeEnterpriseUMAMetricsUploadInterval.Get() * 2);
  EXPECT_TRUE(captured_events_.empty());
}

TEST_F(BrowserHistogramEventControllerTest,
       AccumulatesAndEncodesExponentialLinearSparseAndIgnoresNonAllowlisted) {
  static constexpr std::string_view kAllowlist[] = {
      "Enterprise.Test.BrowserHistogram.Boolean",
      "Enterprise.Test.BrowserHistogram.Enum",
      "Enterprise.Test.BrowserHistogram.Sparse",
      "Enterprise.Test.BrowserHistogram.Times",
  };
  constexpr char kNotAllowlisted[] =
      "Enterprise.Test.BrowserHistogram.NotAllowlisted";

  BrowserHistogramEventController controller(MakeCaptureCallback(), kAllowlist);
  controller.SetActive(true);

  base::UmaHistogramBoolean(kAllowlist[0], false);
  base::UmaHistogramBoolean(kAllowlist[0], true);
  base::UmaHistogramEnumeration(kAllowlist[1], TestSampleEnum::kTwo);
  base::UmaHistogramSparse(kAllowlist[2], 42);
  base::UmaHistogramSparse(kAllowlist[2], 42);
  base::UmaHistogramTimes(kAllowlist[3], base::Milliseconds(25));
  base::UmaHistogramBoolean(kNotAllowlisted, true);

  task_environment_.RunUntilIdle();

  EXPECT_EQ(controller.PendingHistogramCountForTesting(), 4u);
  EXPECT_EQ(controller.GetPendingSamplesForTesting(kNotAllowlisted), nullptr);

  for (std::string_view name : kAllowlist) {
    SCOPED_TRACE(name);
    const base::HistogramSamples* actual =
        controller.GetPendingSamplesForTesting(name);
    ASSERT_NE(actual, nullptr);

    base::HistogramBase* histogram =
        base::StatisticsRecorder::FindHistogram(name);
    ASSERT_NE(histogram, nullptr);
    std::unique_ptr<base::HistogramSamples> expected =
        histogram->SnapshotSamples();
    ASSERT_NE(expected, nullptr);
    ExpectSamplesEqual(*actual, *expected);
  }

  EXPECT_TRUE(controller.Flush());
  ASSERT_EQ(captured_events_.size(), 1u);
  ASSERT_TRUE(captured_events_[0].has_browser_histogram_event());

  const auto& event = captured_events_[0].browser_histogram_event();
  ASSERT_EQ(event.histograms_size(), 4);

  // 0: Boolean (false=0, true=1)
  EXPECT_EQ(event.histograms(0).name_hash(),
            base::HashMetricName(kAllowlist[0]));
  EXPECT_EQ(event.histograms(0).sum(), 1);
  ASSERT_EQ(event.histograms(0).bucket_size(), 2);
  EXPECT_EQ(event.histograms(0).bucket(0).min(), 0);
  EXPECT_EQ(event.histograms(0).bucket(0).count(), 1);
  EXPECT_EQ(event.histograms(0).bucket(1).max(), 2);
  EXPECT_EQ(event.histograms(0).bucket(1).count(), 1);

  // 1: Enum (value 2)
  EXPECT_EQ(event.histograms(1).name_hash(),
            base::HashMetricName(kAllowlist[1]));
  EXPECT_EQ(event.histograms(1).sum(), 2);
  ASSERT_EQ(event.histograms(1).bucket_size(), 1);
  EXPECT_EQ(event.histograms(1).bucket(0).max(), 3);
  EXPECT_EQ(event.histograms(1).bucket(0).count(), 1);

  // 2: Sparse (42 x 2)
  EXPECT_EQ(event.histograms(2).name_hash(),
            base::HashMetricName(kAllowlist[2]));
  EXPECT_EQ(event.histograms(2).sum(), 84);
  ASSERT_EQ(event.histograms(2).bucket_size(), 1);
  EXPECT_EQ(event.histograms(2).bucket(0).max(), 43);
  EXPECT_EQ(event.histograms(2).bucket(0).count(), 2);

  // 3: Times (25ms)
  EXPECT_EQ(event.histograms(3).name_hash(),
            base::HashMetricName(kAllowlist[3]));
  EXPECT_EQ(event.histograms(3).sum(), 25);
  ASSERT_EQ(event.histograms(3).bucket_size(), 1);
  EXPECT_LE(event.histograms(3).bucket(0).min(), 25);
  EXPECT_GT(event.histograms(3).bucket(0).max(), 25);
  EXPECT_EQ(event.histograms(3).bucket(0).count(), 1);
}

TEST_F(BrowserHistogramEventControllerTest, PeriodicTimerUploadsDeltasOnly) {
  static constexpr std::string_view kAllowlist[] = {
      "Enterprise.Test.BrowserHistogram.Periodic",
  };

  BrowserHistogramEventController controller(MakeCaptureCallback(), kAllowlist);
  controller.SetActive(true);

  base::UmaHistogramSparse(kAllowlist[0], 10);
  task_environment_.RunUntilIdle();

  const base::TimeDelta first_delay =
      task_environment_.NextMainThreadPendingTaskDelay();
  EXPECT_GE(first_delay, kChromeEnterpriseUMAMetricsUploadInterval.Get() * 0.8);
  EXPECT_LE(first_delay, kChromeEnterpriseUMAMetricsUploadInterval.Get() * 1.2);
  task_environment_.FastForwardBy(first_delay);
  ASSERT_EQ(captured_events_.size(), 1u);
  EXPECT_EQ(captured_events_[0].browser_histogram_event().histograms(0).sum(),
            10);

  base::UmaHistogramSparse(kAllowlist[0], 25);
  task_environment_.RunUntilIdle();

  const base::TimeDelta second_delay =
      task_environment_.NextMainThreadPendingTaskDelay();
  EXPECT_GE(second_delay,
            kChromeEnterpriseUMAMetricsUploadInterval.Get() * 0.8);
  EXPECT_LE(second_delay,
            kChromeEnterpriseUMAMetricsUploadInterval.Get() * 1.2);
  task_environment_.FastForwardBy(second_delay);
  ASSERT_EQ(captured_events_.size(), 2u);
  EXPECT_EQ(captured_events_[1].browser_histogram_event().histograms(0).sum(),
            25);

  const base::TimeDelta third_delay =
      task_environment_.NextMainThreadPendingTaskDelay();
  EXPECT_GE(third_delay, kChromeEnterpriseUMAMetricsUploadInterval.Get() * 0.8);
  EXPECT_LE(third_delay, kChromeEnterpriseUMAMetricsUploadInterval.Get() * 1.2);
  task_environment_.FastForwardBy(third_delay);
  EXPECT_EQ(captured_events_.size(), 2u);
}

TEST_F(BrowserHistogramEventControllerTest, DefaultAllowlistConstructor) {
  BrowserHistogramEventController controller(MakeCaptureCallback());
  controller.SetActive(true);

  base::UmaHistogramTimes("SafeBrowsing.RT.GetCache.Time.Enterprise",
                          base::Milliseconds(25));
  task_environment_.RunUntilIdle();

  EXPECT_TRUE(controller.Flush());
  ASSERT_EQ(captured_events_.size(), 1u);
  ASSERT_EQ(captured_events_[0].browser_histogram_event().histograms_size(), 1);
  EXPECT_EQ(
      captured_events_[0].browser_histogram_event().histograms(0).name_hash(),
      base::HashMetricName("SafeBrowsing.RT.GetCache.Time.Enterprise"));
}

TEST_F(BrowserHistogramEventControllerTest,
       ClampsShortUploadIntervalToMinimum) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kChromeEnterpriseUMAMetricsCollection, {{"upload_interval", "5s"}});

  static constexpr std::string_view kAllowlist[] = {
      "Enterprise.Test.BrowserHistogram.ClampedInterval",
  };

  BrowserHistogramEventController controller(MakeCaptureCallback(), kAllowlist);
  controller.SetActive(true);

  base::UmaHistogramSparse(kAllowlist[0], 10);
  task_environment_.RunUntilIdle();

  const base::TimeDelta delay =
      task_environment_.NextMainThreadPendingTaskDelay();
  ASSERT_GE(delay, base::Seconds(24));
  EXPECT_LE(delay, base::Seconds(36));

  task_environment_.FastForwardBy(base::Seconds(5));
  EXPECT_TRUE(captured_events_.empty());

  task_environment_.FastForwardBy(delay - base::Seconds(5));
  ASSERT_EQ(captured_events_.size(), 1u);
}

}  // namespace enterprise_reporting
