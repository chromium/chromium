// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/initial_webui/initial_webui_metrics_service.h"

#include "base/strings/strcat.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/time/time.h"
#include "chrome/browser/ui/initial_webui/initial_webui_metrics_recorder.h"
#include "chrome/browser/ui/initial_webui/initial_webui_metrics_service_factory.h"
#include "chrome/test/base/testing_profile.h"
#include "components/startup_metric_utils/browser/startup_metric_utils.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

const base::TimeDelta kTestLatency = base::Milliseconds(100);

}  // namespace

class WaapUIMetricsServiceTest : public testing::Test {
 public:
  WaapUIMetricsServiceTest() = default;
  ~WaapUIMetricsServiceTest() override = default;

  void SetUp() override {
    startup_metric_utils::GetBrowser().ResetSessionForTesting();
    WaapUIMetricsService::ResetForTesting();
  }

  void TearDown() override { WaapUIMetricsService::ResetForTesting(); }

 protected:
  base::HistogramTester* histogram_tester() { return &histogram_tester_; }
  TestingProfile* profile() { return &profile_; }

 private:
  content::BrowserTaskEnvironment task_environment_;
  base::HistogramTester histogram_tester_;
  TestingProfile profile_;
};

#if !BUILDFLAG(IS_CHROMEOS)
// Tests that the OnFirstPaint method records a histogram on the first call,
// and does not record it again on subsequent calls.
TEST_F(WaapUIMetricsServiceTest, OnFirstPaint) {
  WaapUIMetricsService* service =
      WaapUIMetricsServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(service);

  const base::TimeTicks paint_time = base::TimeTicks::Now();
  service->OnFirstPaint(paint_time);

  // For tests, startup temperature is undetermined.
  histogram_tester()->ExpectTotalCount(
      "InitialWebUI.Startup.ReloadButton.FirstPaint", 1);

  // Call a second time to ensure it's not recorded again.
  service->OnFirstPaint(paint_time);
  histogram_tester()->ExpectTotalCount(
      "InitialWebUI.Startup.ReloadButton.FirstPaint", 1);
}

// Tests that the OnBrowserWindowFirstPresentation method records a histogram
// and marks the startup browser window first paint as recorded.
TEST_F(WaapUIMetricsServiceTest, OnBrowserWindowFirstPresentation) {
  WaapUIMetricsService* service =
      WaapUIMetricsServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(service);
  EXPECT_FALSE(
      WaapUIMetricsService::IsStartupBrowserWindowFirstPaintRecorded());

  service->OnBrowserWindowFirstPresentation(base::TimeTicks::Now());

  histogram_tester()->ExpectTotalCount(
      "InitialWebUI.Startup.BrowserWindow.FirstPaint", 1);
  EXPECT_TRUE(WaapUIMetricsService::IsStartupBrowserWindowFirstPaintRecorded());
}

// Tests that the OnFirstContentfulPaint method records a histogram on the
// first call, and does not record it again on subsequent calls.
TEST_F(WaapUIMetricsServiceTest, OnFirstContentfulPaint) {
  WaapUIMetricsService* service =
      WaapUIMetricsServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(service);

  const base::TimeTicks paint_time = base::TimeTicks::Now();
  service->OnFirstContentfulPaint(paint_time);

  // For tests, startup temperature is undetermined.
  histogram_tester()->ExpectTotalCount(
      "InitialWebUI.Startup.ReloadButton.FirstContentfulPaint", 1);

  // Call a second time to ensure it's not recorded again.
  service->OnFirstContentfulPaint(paint_time);
  histogram_tester()->ExpectTotalCount(
      "InitialWebUI.Startup.ReloadButton.FirstContentfulPaint", 1);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

// Tests that the OnReloadButtonInput method records a histogram.
TEST_F(WaapUIMetricsServiceTest, OnReloadButtonInput) {
  WaapUIMetricsService* service =
      WaapUIMetricsServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(service);

  base::HistogramTester histogram_tester;
  service->OnReloadButtonInput(
      WaapUIMetricsRecorder::ReloadButtonInputType::kMouseRelease);
  histogram_tester.ExpectBucketCount(
      "InitialWebUI.ReloadButton.InputCount",
      WaapUIMetricsRecorder::ReloadButtonInputType::kMouseRelease, 1);

  service->OnReloadButtonInput(
      WaapUIMetricsRecorder::ReloadButtonInputType::kKeyPress);
  histogram_tester.ExpectBucketCount(
      "InitialWebUI.ReloadButton.InputCount",
      WaapUIMetricsRecorder::ReloadButtonInputType::kKeyPress, 1);

  histogram_tester.ExpectTotalCount("InitialWebUI.ReloadButton.InputCount", 2);
}

TEST_F(WaapUIMetricsServiceTest, RecordReloadButtonInteractionToReload) {
  WaapUIMetricsService* service =
      WaapUIMetricsServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(service);

  base::HistogramTester histogram_tester;

  const auto start_ticks = base::TimeTicks::Now();
  const base::TimeDelta latency = base::Milliseconds(50);

  // Test WebUI mouse release
  service->RecordReloadButtonInteractionToReload(
      start_ticks, start_ticks + latency,
      WaapUIMetricsRecorder::ReloadButtonInputType::kMouseRelease);

  histogram_tester.ExpectUniqueTimeSample(
      "InitialWebUI.ReloadButton.InteractionToReload.MouseRelease", latency, 1);
  histogram_tester.ExpectUniqueTimeSample(
      "InitialWebUI.ReloadButton.InteractionToReload", latency, 1);

  // Test Views key press
  service->RecordReloadButtonInteractionToReload(
      start_ticks, start_ticks + latency,
      WaapUIMetricsRecorder::ReloadButtonInputType::kKeyPress);

  histogram_tester.ExpectUniqueTimeSample(
      "InitialWebUI.ReloadButton.InteractionToReload.KeyPress", latency, 1);
  histogram_tester.ExpectUniqueTimeSample(
      "InitialWebUI.ReloadButton.InteractionToReload", latency, 2);
}

TEST_F(WaapUIMetricsServiceTest, OnNewWindowBrowserWindowFirstPaint) {
  WaapUIMetricsService* service =
      WaapUIMetricsServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(service);

  base::HistogramTester histogram_tester;
  const auto start_ticks = base::TimeTicks::Now();

  // Test SessionRestore. Its trigger time is ignored.
  service->OnNewWindowBrowserWindowFirstPresentation(
      waap::NewWindowCreationSource::kSessionRestore,
      /*with_existing_window=*/false, start_ticks, start_ticks + kTestLatency,
      start_ticks - base::Milliseconds(40));

  histogram_tester.ExpectUniqueTimeSample(
      "InitialWebUI.NewWindow.AllSources.WithoutExistingWindow.BrowserWindow."
      "FirstPaint.FromConstructor3",
      kTestLatency, 1);
  histogram_tester.ExpectUniqueTimeSample(
      "InitialWebUI.NewWindow.SessionRestore.WithoutExistingWindow."
      "BrowserWindow.FirstPaint.FromConstructor3",
      kTestLatency, 1);

  // SessionRestoreFallback also ignores its trigger time.
  service->OnNewWindowBrowserWindowFirstPresentation(
      waap::NewWindowCreationSource::kSessionRestoreFallback,
      /*with_existing_window=*/false, start_ticks, start_ticks + kTestLatency,
      start_ticks - base::Milliseconds(40));
  for (std::string_view source :
       {"AllSources", "SessionRestore", "SessionRestoreFallback"}) {
    histogram_tester.ExpectTotalCount(
        base::StrCat({"InitialWebUI.NewWindow.", source,
                      ".WithoutExistingWindow.BrowserWindow.FirstPaint."
                      "FromTrigger3"}),
        0);
  }
}

TEST_F(WaapUIMetricsServiceTest,
       OnNewWindowBrowserWindowFirstPaintWithTrigger) {
  WaapUIMetricsService* service =
      WaapUIMetricsServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(service);

  base::HistogramTester histogram_tester;
  constexpr base::TimeDelta kTriggerLead = base::Milliseconds(40);
  const base::TimeTicks start_ticks =
      base::TimeTicks::Now() + base::Milliseconds(200);
  service->OnNewWindowBrowserWindowFirstPresentation(
      waap::NewWindowCreationSource::kNewEmptyWindow,
      /*with_existing_window=*/true, start_ticks, start_ticks + kTestLatency,
      start_ticks - kTriggerLead);

  for (std::string_view source : {"AllSources", "NewEmptyWindow"}) {
    const std::string prefix =
        base::StrCat({"InitialWebUI.NewWindow.", source,
                      ".WithExistingWindow.BrowserWindow.FirstPaint."});
    histogram_tester.ExpectUniqueTimeSample(
        base::StrCat({prefix, "FromConstructor3"}), kTestLatency, 1);
    histogram_tester.ExpectUniqueTimeSample(
        base::StrCat({prefix, "FromTrigger3"}), kTestLatency + kTriggerLead, 1);
  }
}

TEST_F(WaapUIMetricsServiceTest,
       OnNewWindowBrowserWindowFirstPaintSkipsTriggerAfterCreation) {
  WaapUIMetricsService* service =
      WaapUIMetricsServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(service);

  base::HistogramTester histogram_tester;
  const base::TimeTicks start_ticks = base::TimeTicks::Now();
  service->OnNewWindowBrowserWindowFirstPresentation(
      waap::NewWindowCreationSource::kNewEmptyWindow,
      /*with_existing_window=*/false, start_ticks, start_ticks + kTestLatency,
      start_ticks + base::Milliseconds(10));

  histogram_tester.ExpectUniqueTimeSample(
      "InitialWebUI.NewWindow.AllSources.WithoutExistingWindow.BrowserWindow."
      "FirstPaint.FromConstructor3",
      kTestLatency, 1);
  for (std::string_view source : {"AllSources", "NewEmptyWindow"}) {
    histogram_tester.ExpectTotalCount(
        base::StrCat({"InitialWebUI.NewWindow.", source,
                      ".WithoutExistingWindow.BrowserWindow.FirstPaint."
                      "FromTrigger3"}),
        0);
  }
}

TEST_F(WaapUIMetricsServiceTest, OnNewWindowReloadButtonFirstPaint) {
  WaapUIMetricsService* service =
      WaapUIMetricsServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(service);

  const auto start_ticks = base::TimeTicks::Now();

  // Every source should record both the aggregated metric and the metric
  // sliced by its `CreationSource` variant.
  const struct {
    waap::NewWindowCreationSource source;
    const char* variant;
  } kTestCases[] = {
      {waap::NewWindowCreationSource::kNewEmptyWindow, "NewEmptyWindow"},
      {waap::NewWindowCreationSource::kMoveTabsToNewWindow,
       "MoveTabsToNewWindow"},
      {waap::NewWindowCreationSource::kLaunch, "Launch"},
      {waap::NewWindowCreationSource::kDragToNewWindow, "DragToNewWindow"},
      {waap::NewWindowCreationSource::kSessionRestore, "SessionRestore"},
      {waap::NewWindowCreationSource::kSessionRestoreFallback,
       "SessionRestoreFallback"},
      {waap::NewWindowCreationSource::kNavigation, "Navigation"},
      {waap::NewWindowCreationSource::kExtension, "Extension"},
  };
  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(test_case.variant);
    base::HistogramTester histogram_tester;

    service->OnNewWindowReloadButtonFirstPaint(
        test_case.source, /*with_existing_window=*/false, start_ticks,
        start_ticks + kTestLatency);

    histogram_tester.ExpectUniqueTimeSample(
        "InitialWebUI.NewWindow.AllSources.WithoutExistingWindow.ReloadButton."
        "FirstPaint.FromConstructor3",
        kTestLatency, 1);
    histogram_tester.ExpectUniqueTimeSample(
        base::StrCat({"InitialWebUI.NewWindow.", test_case.variant,
                      ".WithoutExistingWindow.ReloadButton.FirstPaint."
                      "FromConstructor3"}),
        kTestLatency, 1);
  }
}

TEST_F(WaapUIMetricsServiceTest, OnNewWindowReloadButtonFirstContentfulPaint) {
  WaapUIMetricsService* service =
      WaapUIMetricsServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(service);

  base::HistogramTester histogram_tester;
  const auto start_ticks = base::TimeTicks::Now();

  // Test NewEmptyWindow
  service->OnNewWindowReloadButtonFirstContentfulPaint(
      waap::NewWindowCreationSource::kNewEmptyWindow,
      /*with_existing_window=*/false, start_ticks, start_ticks + kTestLatency);

  histogram_tester.ExpectUniqueTimeSample(
      "InitialWebUI.NewWindow.AllSources.WithoutExistingWindow.ReloadButton."
      "FirstContentfulPaint.FromConstructor3",
      kTestLatency, 1);
  histogram_tester.ExpectUniqueTimeSample(
      "InitialWebUI.NewWindow.NewEmptyWindow.WithoutExistingWindow."
      "ReloadButton.FirstContentfulPaint.FromConstructor3",
      kTestLatency, 1);
}

TEST_F(WaapUIMetricsServiceTest, OnCreatedCounts) {
  WaapUIMetricsService* service =
      WaapUIMetricsServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(service);

  base::HistogramTester histogram_tester;

  service->OnBrowserWindowCreated();
  histogram_tester.ExpectBucketCount("InitialWebUI.View.Creation", 0, 1);

  service->OnReloadButtonCreated();
  histogram_tester.ExpectBucketCount("InitialWebUI.View.Creation", 1, 1);
}

TEST_F(WaapUIMetricsServiceTest, TestCreationSourceSkipsNewWindowMetrics) {
  WaapUIMetricsService* service =
      WaapUIMetricsServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(service);

  base::HistogramTester histogram_tester;
  const auto start_ticks = base::TimeTicks::Now();

  service->OnNewWindowBrowserWindowFirstPresentation(
      waap::NewWindowCreationSource::kTest,
      /*with_existing_window=*/false, start_ticks, start_ticks + kTestLatency);
  service->OnNewWindowReloadButtonFirstPaint(
      waap::NewWindowCreationSource::kTest,
      /*with_existing_window=*/false, start_ticks, start_ticks + kTestLatency);
  service->OnNewWindowReloadButtonFirstContentfulPaint(
      waap::NewWindowCreationSource::kTest,
      /*with_existing_window=*/false, start_ticks, start_ticks + kTestLatency);
  service->OnNewWindowBrowserWindowToReloadButtonFirstPaintGap(
      waap::NewWindowCreationSource::kTest,
      /*with_existing_window=*/false, start_ticks, start_ticks + kTestLatency);
  service->OnNewWindowBrowserWindowShowRequestedToFirstPaint(
      waap::NewWindowCreationSource::kTest,
      /*with_existing_window=*/false, start_ticks, start_ticks + kTestLatency);
  service->OnNewWindowBrowserWindowClosedBeforeFirstPaint(
      waap::NewWindowCreationSource::kTest,
      /*with_existing_window=*/false, start_ticks, start_ticks + kTestLatency);

  EXPECT_TRUE(
      histogram_tester.GetTotalCountsForPrefix("InitialWebUI.NewWindow.")
          .empty());
}
