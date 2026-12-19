// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/metrics/statistics_recorder.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/browsing_data/browsing_data_important_sites_util.h"
#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey.h"
#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey_registry.h"
#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey_service.h"
#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey_service_factory.h"
#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey_session.h"
#include "chrome/browser/metrics/critical_user_journeys/features.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/hats/hats_service_factory.h"
#include "chrome/browser/ui/hats/mock_hats_service.h"
#include "chrome/browser/ui/hats/survey_config.h"
#include "chrome/browser/ui/toolbar/app_menu_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/webui/settings/settings_element_ids.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/test/browser_task_environment.h"
#include "pdf/buildflags.h"
#include "printing/buildflags/buildflags.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_test_util.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/interaction/interaction_sequence.h"

namespace metrics {

namespace {
constexpr ui::ElementContext kTestContext =
    ui::ElementContext::CreateFakeContextForTesting(1);
constexpr ui::ElementContext kSecondTestContext =
    ui::ElementContext::CreateFakeContextForTesting(2);
}  // namespace

// Tests the desktop production journeys registered by
// `CriticalUserJourneyRegistry`. Drives them through the
// `CriticalUserJourneyService` that `TestingProfile` creates via
// `CriticalUserJourneyServiceFactory`.
class CriticalUserJourneyProductionJourneysTest : public testing::Test {
 public:
  CriticalUserJourneyProductionJourneysTest() {
    feature_list_.InitAndEnableFeature(kCriticalUserJourneyService);
  }
  ~CriticalUserJourneyProductionJourneysTest() override = default;

  void SetUp() override {
    testing::Test::SetUp();
    HatsServiceFactory::GetInstance()->SetTestingFactory(
        &profile_, base::BindRepeating(&BuildMockHatsService));
    ASSERT_TRUE(CriticalUserJourneyServiceFactory::GetForProfile(&profile_));
  }

  MockHatsService* mock_hats() {
    return static_cast<MockHatsService*>(HatsServiceFactory::GetForProfile(
        &profile_, /*create_if_necessary=*/true));
  }

  void NotifyCustomEvent(ui::TrackedElement* element,
                         ui::CustomElementEventType event_type) {
    ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(element,
                                                                  event_type);
  }

  [[nodiscard]] base::test::TestFuture<SurveyStringData> ExpectSurveyLaunch(
      std::string_view trigger) {
    base::test::TestFuture<SurveyStringData> survey_future;
    EXPECT_CALL(*mock_hats(),
                LaunchSurvey(std::string(trigger), testing::_, testing::_,
                             testing::_, testing::_, testing::_, testing::_))
        .WillOnce([on_launch = survey_future.GetCallback()](
                      const std::string&, base::OnceClosure success_cb,
                      base::OnceClosure, const SurveyBitsData&,
                      const SurveyStringData& psd,
                      const std::optional<std::string>&,
                      const HatsService::SurveyOptions&) mutable {
          std::move(success_cb).Run();
          std::move(on_launch).Run(psd);
          return HatsService::LaunchError::kNone;
        });
    return survey_future;
  }

  void ExpectNoSurveyLaunch() {
    EXPECT_CALL(*mock_hats(), LaunchSurvey).Times(0);
  }

  template <typename Action>
  void RunAndWaitForHistogram(std::string_view histogram_name,
                              Action&& action) {
    base::StatisticsRecorder::HistogramWaiter waiter(histogram_name);
    std::forward<Action>(action)();
    waiter.Wait();
  }

  // `kShown` journey triggers enter `InteractionSequence::WithInitialElement()`
  // asynchronously, so wait for Step 0's `StepReached` sample before advancing
  // `MOCK_TIME` or dispatching follow-up events (`kActivated` triggers record
  // Step 0 synchronously in `CriticalUserJourneySession::BuildSequence()`).
  void ShowAndWaitForStep(ui::test::TestElement& element,
                          std::string_view step_reached_histogram) {
    RunAndWaitForHistogram(step_reached_histogram, [&] { element.Show(); });
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingProfile profile_;
};

TEST_F(CriticalUserJourneyProductionJourneysTest,
       SettingsGlowupJourneysHaveDistinctNamesAndOneBasedSteps) {
  CriticalUserJourneyRegistry registry;
  RegisterPlatformCriticalUserJourneys(registry);

  std::vector<std::string> settings_journey_names;
  for (const auto& journey : registry.journeys()) {
    const std::string name(journey->name());
    if (name.starts_with("Settings")) {
      settings_journey_names.push_back(name);
      ASSERT_FALSE(journey->steps().empty());
      int expected_metric_id = 1;
      for (const auto& step : journey->steps()) {
        if (step->type == ui::InteractionSequence::StepType::kSubsequence) {
          EXPECT_FALSE(step->branches.empty());
          for (const auto& branch : step->branches) {
            ASSERT_FALSE(branch->steps().empty());
            for (const auto& branch_step : branch->steps()) {
              EXPECT_EQ(branch_step->type,
                        ui::InteractionSequence::StepType::kCustomEvent);
              EXPECT_EQ(branch_step->metric_id, expected_metric_id++)
                  << "Journey " << name
                  << " branch step must have sequential 1-based metric_id";
            }
          }
        } else {
          EXPECT_EQ(step->type,
                    ui::InteractionSequence::StepType::kCustomEvent);
          EXPECT_EQ(step->metric_id, expected_metric_id++)
              << "Journey " << name
              << " step must have sequential 1-based metric_id";
        }
      }
    }
  }

  EXPECT_THAT(settings_journey_names,
              testing::UnorderedElementsAre("SettingsNavIAJourney",
                                            "SettingsSuperchargedSearchJourney",
                                            "SettingsSearchEngineJourney",
                                            "SettingsSitesDashboardJourney",
                                            "SettingsClearBrowsingDataJourney",
                                            "SettingsAppearanceThemesJourney"));
}

TEST_F(CriticalUserJourneyProductionJourneysTest,
       SettingsSearchEngineJourneyCompletesOnEitherBranch) {
  // `TestingProfile` already creates and initializes a
  // `CriticalUserJourneyService` via `CriticalUserJourneyServiceFactory`.
  ASSERT_TRUE(CriticalUserJourneyServiceFactory::GetForProfile(&profile_));

  base::HistogramTester histograms;
  ui::test::TestElement test_element(kBrowserViewElementId, kTestContext);
  test_element.Show();

  // Branch 1: Navigate to search engine settings, then change default engine.
  ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(
      &test_element, settings::kSearchEngineNavClickedEventId);
  base::RunLoop().RunUntilIdle();
  ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(
      &test_element, settings::kDefaultSearchEngineChangedEventId);
  base::RunLoop().RunUntilIdle();

  // Branch 2: Navigate to search engine settings, then toggle search shortcuts.
  ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(
      &test_element, settings::kSearchEngineNavClickedEventId);
  base::RunLoop().RunUntilIdle();
  ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(
      &test_element, settings::kSearchShortcutsToggledEventId);
  base::RunLoop().RunUntilIdle();

  histograms.ExpectUniqueSample(
      "CriticalUserJourney.SettingsSearchEngineJourney.Result",
      CriticalUserJourneySession::JourneyResult::kCompleted, 2);
  histograms.ExpectBucketCount(
      "CriticalUserJourney.SettingsSearchEngineJourney.StepReached", 1, 2);
  histograms.ExpectBucketCount(
      "CriticalUserJourney.SettingsSearchEngineJourney.StepReached", 2, 1);
  histograms.ExpectBucketCount(
      "CriticalUserJourney.SettingsSearchEngineJourney.StepReached", 3, 1);
}

TEST_F(CriticalUserJourneyProductionJourneysTest,
       TabSearchJourneyStartsOnBubbleShownAndIgnoresToggleButton) {
  base::HistogramTester histograms;
  ui::test::TestElement browser_view(kBrowserViewElementId, kTestContext);
  browser_view.Show();
  ui::test::TestElement button(kTabSearchButtonElementId, kTestContext);
  button.Show();

  // Clicking the toggle button alone (e.g., to close Tab Search) must not
  // start a phantom journey.
  button.Activate();
  histograms.ExpectTotalCount("CriticalUserJourney.TabSearchJourney.Result", 0);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.TabSearchJourney.StepReached", 0);

  // Showing the Tab Search bubble starts the journey without completing it.
  ui::test::TestElement bubble(kTabSearchBubbleElementId, kTestContext);
  ShowAndWaitForStep(bubble,
                     "CriticalUserJourney.TabSearchJourney.StepReached");

  histograms.ExpectUniqueSample(
      "CriticalUserJourney.TabSearchJourney.StepReached",
      static_cast<int>(TabSearchJourneySteps::kTabSearchBubbleShown), 1);
  histograms.ExpectTotalCount("CriticalUserJourney.TabSearchJourney.Result", 0);

  // Taking an action completes the journey and launches HaTS.
  auto survey_future = ExpectSurveyLaunch(kHatsSurveyTriggerTabSearchJourney);
  NotifyCustomEvent(&browser_view, kTabSearchActionTakenEventId);
  SurveyStringData captured_psd = survey_future.Take();

  histograms.ExpectBucketCount(
      "CriticalUserJourney.TabSearchJourney.StepReached",
      static_cast<int>(TabSearchJourneySteps::kTabSearchActionTaken), 1);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.TabSearchJourney.Step2ToStep3Duration", 1);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.TabSearchJourney.OverallDuration", 1);
  histograms.ExpectUniqueSample(
      "CriticalUserJourney.TabSearchJourney.Result",
      CriticalUserJourneySession::JourneyResult::kCompleted, 1);
  EXPECT_EQ(captured_psd[kCujJourneyOutcomeKey], kCujJourneyOutcomeCompleted);
  EXPECT_EQ(captured_psd[kCujJourneyNameKey], "TabSearchJourney");
}

TEST_F(CriticalUserJourneyProductionJourneysTest,
       TabSearchJourneyNoActionBelowMinDwellSuppressesHats) {
  ExpectNoSurveyLaunch();

  base::HistogramTester histograms;
  ui::test::TestElement browser_view(kBrowserViewElementId, kTestContext);
  browser_view.Show();
  ui::test::TestElement bubble(kTabSearchBubbleElementId, kTestContext);
  ShowAndWaitForStep(bubble,
                     "CriticalUserJourney.TabSearchJourney.StepReached");

  task_environment_.FastForwardBy(base::Seconds(1));
  RunAndWaitForHistogram("CriticalUserJourney.TabSearchJourney.Result", [&] {
    bubble.Hide();
    NotifyCustomEvent(&browser_view, kTabSearchClosedNoActionEventId);
  });

  histograms.ExpectUniqueSample(
      "CriticalUserJourney.TabSearchJourney.Result",
      CriticalUserJourneySession::JourneyResult::kAbandonedBelowDwell, 1);
  histograms.ExpectUniqueSample(
      "CriticalUserJourney.TabSearchJourney.StepAborted",
      static_cast<int>(TabSearchJourneySteps::kDismissTabSearchNoAction), 1);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.TabSearchJourney.Step2ToStep4Duration", 0);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.TabSearchJourney.OverallDuration", 0);
}

TEST_F(CriticalUserJourneyProductionJourneysTest,
       TabSearchJourneyNoActionAtMinDwellAbandonsAndIsolatesWindows) {
  auto survey_future = ExpectSurveyLaunch(kHatsSurveyTriggerTabSearchJourney);

  base::HistogramTester histograms;
  ui::test::TestElement browser_view_1(kBrowserViewElementId, kTestContext);
  browser_view_1.Show();
  ui::test::TestElement browser_view_2(kBrowserViewElementId,
                                       kSecondTestContext);
  browser_view_2.Show();

  ui::test::TestElement bubble(kTabSearchBubbleElementId, kTestContext);
  ShowAndWaitForStep(bubble,
                     "CriticalUserJourney.TabSearchJourney.StepReached");

  task_environment_.FastForwardBy(base::Seconds(1));
  // Events in a different browser window must not complete or abandon this
  // session. Advancing the second half of the 2s dwell flushes any queued
  // InteractionSequence transitions before checking the zero count.
  NotifyCustomEvent(&browser_view_2, kTabSearchActionTakenEventId);
  NotifyCustomEvent(&browser_view_2, kTabSearchClosedNoActionEventId);
  task_environment_.FastForwardBy(base::Seconds(1));
  histograms.ExpectTotalCount("CriticalUserJourney.TabSearchJourney.Result", 0);

  bubble.Hide();
  NotifyCustomEvent(&browser_view_1, kTabSearchClosedNoActionEventId);
  SurveyStringData captured_psd = survey_future.Take();

  histograms.ExpectUniqueSample(
      "CriticalUserJourney.TabSearchJourney.Result",
      CriticalUserJourneySession::JourneyResult::kAbandoned, 1);
  histograms.ExpectBucketCount(
      "CriticalUserJourney.TabSearchJourney.StepReached",
      static_cast<int>(TabSearchJourneySteps::kDismissTabSearchNoAction), 1);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.TabSearchJourney.Step2ToStep4Duration", 1);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.TabSearchJourney.OverallDuration", 0);
  EXPECT_EQ(captured_psd[kCujJourneyOutcomeKey], kCujJourneyOutcomeAbandoned);
  EXPECT_EQ(captured_psd[kCujJourneyNameKey], "TabSearchJourney");
}

TEST_F(CriticalUserJourneyProductionJourneysTest,
       TabSearchJourneyReshownBubbleStartsFreshSession) {
  ui::test::TestElement browser_view(kBrowserViewElementId, kTestContext);
  browser_view.Show();
  ui::test::TestElement bubble(kTabSearchBubbleElementId, kTestContext);

  // First show hides after 1.5s without an action or no-action close event.
  // Re-showing 0.5s later silently preempts it and resets the dwell timer, so
  // closing 1s later (3s after the first show) still falls below the 2s
  // minimum dwell.
  {
    base::HistogramTester histograms;
    ExpectNoSurveyLaunch();

    ShowAndWaitForStep(bubble,
                       "CriticalUserJourney.TabSearchJourney.StepReached");
    task_environment_.FastForwardBy(base::Milliseconds(1500));
    bubble.Hide();
    task_environment_.FastForwardBy(base::Milliseconds(500));
    histograms.ExpectTotalCount("CriticalUserJourney.TabSearchJourney.Result",
                                0);

    ShowAndWaitForStep(bubble,
                       "CriticalUserJourney.TabSearchJourney.StepReached");
    task_environment_.FastForwardBy(base::Seconds(1));
    RunAndWaitForHistogram("CriticalUserJourney.TabSearchJourney.Result", [&] {
      bubble.Hide();
      NotifyCustomEvent(&browser_view, kTabSearchClosedNoActionEventId);
    });
    testing::Mock::VerifyAndClearExpectations(mock_hats());

    histograms.ExpectUniqueSample(
        "CriticalUserJourney.TabSearchJourney.Result",
        CriticalUserJourneySession::JourneyResult::kAbandonedBelowDwell, 1);
    histograms.ExpectBucketCount(
        "CriticalUserJourney.TabSearchJourney.StepReached",
        static_cast<int>(TabSearchJourneySteps::kTabSearchBubbleShown), 2);
  }

  // Showing the bubble again starts a fresh session that can complete cleanly.
  {
    base::HistogramTester histograms;
    auto survey_future = ExpectSurveyLaunch(kHatsSurveyTriggerTabSearchJourney);

    ShowAndWaitForStep(bubble,
                       "CriticalUserJourney.TabSearchJourney.StepReached");
    NotifyCustomEvent(&browser_view, kTabSearchActionTakenEventId);
    SurveyStringData captured_psd = survey_future.Take();

    histograms.ExpectBucketCount(
        "CriticalUserJourney.TabSearchJourney.StepReached",
        static_cast<int>(TabSearchJourneySteps::kTabSearchBubbleShown), 1);
    histograms.ExpectBucketCount(
        "CriticalUserJourney.TabSearchJourney.StepReached",
        static_cast<int>(TabSearchJourneySteps::kTabSearchActionTaken), 1);
    histograms.ExpectUniqueSample(
        "CriticalUserJourney.TabSearchJourney.Result",
        CriticalUserJourneySession::JourneyResult::kCompleted, 1);
    EXPECT_EQ(captured_psd[kCujJourneyOutcomeKey], kCujJourneyOutcomeCompleted);
    EXPECT_EQ(captured_psd[kCujJourneyNameKey], "TabSearchJourney");
  }
}

TEST_F(CriticalUserJourneyProductionJourneysTest,
       PinExtensionJourneyStartsOnMenuShownAndIgnoresToggleButton) {
  base::HistogramTester histograms;
  ui::test::TestElement browser_view(kBrowserViewElementId, kTestContext);
  browser_view.Show();
  ui::test::TestElement button(kExtensionsMenuButtonElementId, kTestContext);
  button.Show();

  // Clicking the toggle button alone (e.g., to close the menu) must not start
  // a phantom journey.
  button.Activate();
  histograms.ExpectTotalCount(
      "CriticalUserJourney.PinExtensionJourney.StepReached", 0);

  // Showing the extensions menu bubble starts the journey, and pinning an
  // extension completes it.
  ui::test::TestElement bubble(kExtensionsMenuBubbleElementId, kTestContext);
  ShowAndWaitForStep(bubble,
                     "CriticalUserJourney.PinExtensionJourney.StepReached");
  auto survey_future =
      ExpectSurveyLaunch(kHatsSurveyTriggerPinExtensionJourney);
  NotifyCustomEvent(&browser_view, kExtensionsMenuPinExtensionsEventId);
  SurveyStringData captured_psd = survey_future.Take();

  histograms.ExpectBucketCount(
      "CriticalUserJourney.PinExtensionJourney.StepReached",
      static_cast<int>(PinExtensionJourneySteps::kExtensionsMenuShown), 1);
  histograms.ExpectBucketCount(
      "CriticalUserJourney.PinExtensionJourney.StepReached",
      static_cast<int>(PinExtensionJourneySteps::kPinExtensionsViaMenuItem), 1);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.PinExtensionJourney.Step5ToStep2Duration", 1);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.PinExtensionJourney.OverallDuration", 1);
  histograms.ExpectUniqueSample(
      "CriticalUserJourney.PinExtensionJourney.Result",
      CriticalUserJourneySession::JourneyResult::kCompleted, 1);
  EXPECT_EQ(captured_psd[kCujJourneyOutcomeKey], kCujJourneyOutcomeCompleted);
  EXPECT_EQ(captured_psd[kCujJourneyNameKey], "PinExtensionJourney");
}

TEST_F(CriticalUserJourneyProductionJourneysTest,
       PinExtensionJourneyDismissalBelowMinDwellSuppressesHats) {
  ExpectNoSurveyLaunch();

  base::HistogramTester histograms;
  ui::test::TestElement browser_view(kBrowserViewElementId, kTestContext);
  browser_view.Show();
  ui::test::TestElement bubble(kExtensionsMenuBubbleElementId, kTestContext);
  ShowAndWaitForStep(bubble,
                     "CriticalUserJourney.PinExtensionJourney.StepReached");

  task_environment_.FastForwardBy(base::Seconds(1));
  RunAndWaitForHistogram("CriticalUserJourney.PinExtensionJourney.Result", [&] {
    bubble.Hide();
    NotifyCustomEvent(&browser_view, kExtensionsMenuDismissedEventId);
  });

  histograms.ExpectUniqueSample(
      "CriticalUserJourney.PinExtensionJourney.Result",
      CriticalUserJourneySession::JourneyResult::kAbandonedBelowDwell, 1);
  histograms.ExpectUniqueSample(
      "CriticalUserJourney.PinExtensionJourney.StepAborted",
      static_cast<int>(PinExtensionJourneySteps::kDismissExtensionsMenu), 1);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.PinExtensionJourney.Step5ToStep4Duration", 0);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.PinExtensionJourney.OverallDuration", 0);
}

TEST_F(CriticalUserJourneyProductionJourneysTest,
       PinExtensionJourneyDismissalAtMinDwellAbandonsAndIsolatesWindows) {
  auto survey_future =
      ExpectSurveyLaunch(kHatsSurveyTriggerPinExtensionJourney);

  base::HistogramTester histograms;
  ui::test::TestElement browser_view_1(kBrowserViewElementId, kTestContext);
  browser_view_1.Show();
  ui::test::TestElement browser_view_2(kBrowserViewElementId,
                                       kSecondTestContext);
  browser_view_2.Show();

  ui::test::TestElement bubble(kExtensionsMenuBubbleElementId, kTestContext);
  ShowAndWaitForStep(bubble,
                     "CriticalUserJourney.PinExtensionJourney.StepReached");

  task_environment_.FastForwardBy(base::Seconds(1));
  // Events in a different browser window must not end this session. Advancing
  // the second half of the 2s dwell flushes any queued InteractionSequence
  // transitions before checking the zero count.
  NotifyCustomEvent(&browser_view_2, kExtensionsMenuPinExtensionsEventId);
  NotifyCustomEvent(&browser_view_2, kExtensionsSidePanelPinExtensionsEventId);
  NotifyCustomEvent(&browser_view_2, kExtensionsMenuDismissedEventId);
  task_environment_.FastForwardBy(base::Seconds(1));
  histograms.ExpectTotalCount("CriticalUserJourney.PinExtensionJourney.Result",
                              0);

  bubble.Hide();
  NotifyCustomEvent(&browser_view_1, kExtensionsMenuDismissedEventId);
  SurveyStringData captured_psd = survey_future.Take();

  histograms.ExpectUniqueSample(
      "CriticalUserJourney.PinExtensionJourney.Result",
      CriticalUserJourneySession::JourneyResult::kAbandoned, 1);
  histograms.ExpectBucketCount(
      "CriticalUserJourney.PinExtensionJourney.StepReached",
      static_cast<int>(PinExtensionJourneySteps::kDismissExtensionsMenu), 1);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.PinExtensionJourney.Step5ToStep4Duration", 1);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.PinExtensionJourney.OverallDuration", 0);
  EXPECT_EQ(captured_psd[kCujJourneyOutcomeKey], kCujJourneyOutcomeAbandoned);
  EXPECT_EQ(captured_psd[kCujJourneyNameKey], "PinExtensionJourney");
}

TEST_F(CriticalUserJourneyProductionJourneysTest,
       PinExtensionJourneySidePanelPinCompletesAfterMenuHides) {
  // When the menu closes to open an extension side panel (without emitting
  // `kExtensionsMenuDismissedEventId`), hiding the menu bubble must not abort
  // the session before the side panel pin button completes it.
  auto survey_future =
      ExpectSurveyLaunch(kHatsSurveyTriggerPinExtensionJourney);

  base::HistogramTester histograms;
  ui::test::TestElement browser_view(kBrowserViewElementId, kTestContext);
  browser_view.Show();
  ui::test::TestElement bubble(kExtensionsMenuBubbleElementId, kTestContext);
  ShowAndWaitForStep(bubble,
                     "CriticalUserJourney.PinExtensionJourney.StepReached");

  bubble.Hide();
  task_environment_.FastForwardBy(base::Seconds(3));
  NotifyCustomEvent(&browser_view, kExtensionsSidePanelPinExtensionsEventId);
  SurveyStringData completed_psd = survey_future.Take();

  histograms.ExpectUniqueSample(
      "CriticalUserJourney.PinExtensionJourney.Result",
      CriticalUserJourneySession::JourneyResult::kCompleted, 1);
  histograms.ExpectBucketCount(
      "CriticalUserJourney.PinExtensionJourney.StepReached",
      static_cast<int>(
          PinExtensionJourneySteps::kPinExtensionsViaSidePanelPinButton),
      1);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.PinExtensionJourney.Step5ToStep3Duration", 1);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.PinExtensionJourney.OverallDuration", 1);
  EXPECT_EQ(completed_psd[kCujJourneyOutcomeKey], kCujJourneyOutcomeCompleted);
  EXPECT_EQ(completed_psd[kCujJourneyNameKey], "PinExtensionJourney");
}

TEST_F(CriticalUserJourneyProductionJourneysTest,
       SplitViewJourneyOutcomesAndHatsEntryPoints) {
  ASSERT_TRUE(CriticalUserJourneyServiceFactory::GetForProfile(&profile_));
  auto* mock_hats = static_cast<MockHatsService*>(
      HatsServiceFactory::GetForProfile(&profile_, true));

  std::vector<SurveyStringData> captured_psds;
  base::OnceClosure on_survey_launched;
  EXPECT_CALL(*mock_hats, LaunchSurvey(kHatsSurveyTriggerSplitViewJourney,
                                       testing::_, testing::_, testing::_,
                                       testing::_, testing::_, testing::_))
      .Times(3)
      .WillRepeatedly([&](const std::string&, base::OnceClosure success_cb,
                          base::OnceClosure, const SurveyBitsData&,
                          const SurveyStringData& psd,
                          const std::optional<std::string>&,
                          const HatsService::SurveyOptions&) {
        captured_psds.push_back(psd);
        std::move(success_cb).Run();
        if (on_survey_launched) {
          std::move(on_survey_launched).Run();
        }
        return HatsService::LaunchError::kNone;
      });

  base::HistogramTester histograms;
  ui::test::TestElement browser_view_1(kBrowserViewElementId, kTestContext);
  browser_view_1.Show();
  ui::test::TestElement browser_view_2(
      kBrowserViewElementId,
      ui::ElementContext::CreateFakeContextForTesting(2));
  browser_view_2.Show();

  auto run_journey =
      [&](ui::TrackedElement* start_el, ui::CustomElementEventType start_event,
          ui::TrackedElement* end_el, ui::CustomElementEventType end_event) {
        base::RunLoop run_loop;
        on_survey_launched = run_loop.QuitClosure();
        ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(
            start_el, start_event);
        ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(
            end_el, end_event);
        run_loop.Run();
      };

  // Tab Context Menu -> cross-window sustained comparison (`kCompleted`).
  run_journey(&browser_view_1, kSplitViewEnteredViaTabContextMenuCustomEventId,
              &browser_view_2, kSplitViewSustainedComparisonCustomEventId);

  // Toolbar -> unpopulated NTP exit (`kAbandoned`).
  run_journey(&browser_view_1, kSplitViewEnteredViaToolbarCustomEventId,
              &browser_view_1, kSplitViewExitedOnNtpCustomEventId);

  // Drag Link -> quick reversal before 15s (`kAbandoned`).
  run_journey(&browser_view_1, kSplitViewEnteredViaDragLinkCustomEventId,
              &browser_view_1, kSplitViewExitedEarlyCustomEventId);

  ASSERT_EQ(captured_psds.size(), 3u);
  EXPECT_EQ(captured_psds[0][kCujEntryStepKey], "tab context menu");
  EXPECT_EQ(captured_psds[0][kCujJourneyOutcomeKey],
            kCujJourneyOutcomeCompleted);
  EXPECT_EQ(captured_psds[1][kCujEntryStepKey], "toolbar button");
  EXPECT_EQ(captured_psds[1][kCujJourneyOutcomeKey],
            kCujJourneyOutcomeAbandoned);
  EXPECT_EQ(captured_psds[2][kCujEntryStepKey], "drag link");
  EXPECT_EQ(captured_psds[2][kCujJourneyOutcomeKey],
            kCujJourneyOutcomeAbandoned);

  histograms.ExpectBucketCount(
      "CriticalUserJourney.SplitViewJourney.Result",
      CriticalUserJourneySession::JourneyResult::kCompleted, 1);
  histograms.ExpectBucketCount(
      "CriticalUserJourney.SplitViewJourney.Result",
      CriticalUserJourneySession::JourneyResult::kAbandoned, 2);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.SplitViewJourney.OverallDuration", 1);
}

class CriticalUserJourneyChroMenuSearchTest : public testing::Test {
 public:
  CriticalUserJourneyChroMenuSearchTest() {
    feature_list_.InitWithFeatures(
        {kCriticalUserJourneyService, kChroMenuSearchJourney,
         features::kAppMenuGlowUp, features::kChroMenuSearch},
        {});
  }

  void SetUp() override {
    testing::Test::SetUp();
    profile_ = std::make_unique<TestingProfile>();
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
};

TEST_F(CriticalUserJourneyChroMenuSearchTest, Completes) {
  ASSERT_TRUE(CriticalUserJourneyServiceFactory::GetForProfile(profile_.get()));

  base::HistogramTester histograms;
  ui::test::TestElement search_field(kAppMenuSearchFieldElementId,
                                     kTestContext);
  search_field.Show();
  base::RunLoop().RunUntilIdle();

  ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(
      &search_field, kAppMenuSearchQueryEnteredEventId);
  base::RunLoop().RunUntilIdle();

  ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(
      &search_field, kAppMenuSearchResultClickedEventId);
  base::RunLoop().RunUntilIdle();

  histograms.ExpectUniqueSample(
      "CriticalUserJourney.ChroMenuSearchJourney.Result",
      CriticalUserJourneySession::JourneyResult::kCompleted, 1);
  histograms.ExpectBucketCount(
      "CriticalUserJourney.ChroMenuSearchJourney.StepReached",
      static_cast<int>(ChroMenuSearchJourneySteps::kAppMenuOpened), 1);
  histograms.ExpectBucketCount(
      "CriticalUserJourney.ChroMenuSearchJourney.StepReached",
      static_cast<int>(ChroMenuSearchJourneySteps::kSearchQueryEntered), 1);
  histograms.ExpectBucketCount(
      "CriticalUserJourney.ChroMenuSearchJourney.StepReached",
      static_cast<int>(ChroMenuSearchJourneySteps::kSearchResultClicked), 1);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.ChroMenuSearchJourney.Step1ToStep2Duration", 1);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.ChroMenuSearchJourney.Step2ToStep3Duration", 1);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.ChroMenuSearchJourney.OverallDuration", 1);
}

TEST_F(CriticalUserJourneyChroMenuSearchTest, AbortsOnDismiss) {
  ASSERT_TRUE(CriticalUserJourneyServiceFactory::GetForProfile(profile_.get()));

  base::HistogramTester histograms;
  ui::test::TestElement search_field(kAppMenuSearchFieldElementId,
                                     kTestContext);
  search_field.Show();
  base::RunLoop().RunUntilIdle();

  search_field.Hide();
  base::RunLoop().RunUntilIdle();

  histograms.ExpectUniqueSample(
      "CriticalUserJourney.ChroMenuSearchJourney.Result",
      CriticalUserJourneySession::JourneyResult::kAborted, 1);
  histograms.ExpectUniqueSample(
      "CriticalUserJourney.ChroMenuSearchJourney.StepReached",
      static_cast<int>(ChroMenuSearchJourneySteps::kAppMenuOpened), 1);
  histograms.ExpectUniqueSample(
      "CriticalUserJourney.ChroMenuSearchJourney.StepAborted",
      static_cast<int>(ChroMenuSearchJourneySteps::kAppMenuOpened), 1);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.ChroMenuSearchJourney.OverallDuration", 0);
}

TEST_F(CriticalUserJourneyProductionJourneysTest,
       ShareUrlJourneyCompletesOnAllEntryPoints) {
  ASSERT_TRUE(CriticalUserJourneyServiceFactory::GetForProfile(&profile_));

  base::HistogramTester histograms;
  ui::test::TestElement test_element(kBrowserViewElementId, kTestContext);
  test_element.Show();

  auto* framework_delegate = ui::ElementTracker::GetFrameworkDelegate();
  framework_delegate->NotifyCustomEvent(&test_element,
                                        kOmniboxUrlCopiedEventId);
  framework_delegate->NotifyCustomEvent(&test_element, kUrlCopiedEventId);
  framework_delegate->NotifyCustomEvent(&test_element,
                                        kSendTabToSelfSentEventId);
  framework_delegate->NotifyCustomEvent(&test_element, kQrCodeSharedEventId);

  histograms.ExpectUniqueSample(
      "CriticalUserJourney.ShareUrlJourney.Result",
      CriticalUserJourneySession::JourneyResult::kCompleted, 4);
  histograms.ExpectBucketCount(
      "CriticalUserJourney.ShareUrlJourney.StepReached",
      static_cast<int>(ShareUrlJourneySteps::kOmniboxUrlCopied), 1);
  histograms.ExpectBucketCount(
      "CriticalUserJourney.ShareUrlJourney.StepReached",
      static_cast<int>(ShareUrlJourneySteps::kUrlCopied), 1);
  histograms.ExpectBucketCount(
      "CriticalUserJourney.ShareUrlJourney.StepReached",
      static_cast<int>(ShareUrlJourneySteps::kSendTabToSelfSent), 1);
  histograms.ExpectBucketCount(
      "CriticalUserJourney.ShareUrlJourney.StepReached",
      static_cast<int>(ShareUrlJourneySteps::kQrCodeShared), 1);
}

TEST_F(CriticalUserJourneyProductionJourneysTest,
       ShareUrlJourneyEntryPointsUsePlainEnglishStrings) {
  CriticalUserJourneyRegistry registry;
  RegisterPlatformCriticalUserJourneys(registry);

  const CriticalUserJourney* share_url_journey = nullptr;
  for (const auto& journey : registry.journeys()) {
    if (std::string_view(journey->name()) == kShareUrlJourney.name) {
      share_url_journey = journey.get();
      break;
    }
  }
  ASSERT_NE(share_url_journey, nullptr);
  ASSERT_EQ(share_url_journey->steps().size(), 1u);

  std::vector<std::string> entry_points;
  for (const auto& branch : share_url_journey->steps()[0]->branches) {
    ASSERT_EQ(branch->steps().size(), 1u);
    const std::string& entry_point = branch->steps()[0]->hats_entry_point;
    EXPECT_EQ(entry_point.find('-'), std::string::npos) << entry_point;
    EXPECT_EQ(entry_point.find('_'), std::string::npos) << entry_point;
    entry_points.push_back(entry_point);
  }

  EXPECT_THAT(entry_points,
              testing::UnorderedElementsAre("omnibox", "copy link",
                                            "send to your devices", "qr code"));
}

TEST_F(CriticalUserJourneyProductionJourneysTest,
       ShareUrlJourneyLaunchesHatsSurveyWithEntryPoints) {
  ASSERT_TRUE(CriticalUserJourneyServiceFactory::GetForProfile(&profile_));
  auto* mock_hats = static_cast<MockHatsService*>(
      HatsServiceFactory::GetForProfile(&profile_, true));

  std::vector<SurveyStringData> captured_psds;
  EXPECT_CALL(*mock_hats, LaunchSurvey(kHatsSurveyTriggerShareUrlJourney,
                                       testing::_, testing::_, testing::_,
                                       testing::_, testing::_, testing::_))
      .Times(4)
      .WillRepeatedly([&](const std::string&, base::OnceClosure success_cb,
                          base::OnceClosure, const SurveyBitsData&,
                          const SurveyStringData& psd,
                          const std::optional<std::string>&,
                          const HatsService::SurveyOptions&) {
        captured_psds.push_back(psd);
        std::move(success_cb).Run();
        return HatsService::LaunchError::kNone;
      });

  base::HistogramTester histograms;
  ui::test::TestElement test_element(kBrowserViewElementId, kTestContext);
  test_element.Show();

  auto* framework_delegate = ui::ElementTracker::GetFrameworkDelegate();
  for (ui::CustomElementEventType event :
       {kOmniboxUrlCopiedEventId, kUrlCopiedEventId, kSendTabToSelfSentEventId,
        kQrCodeSharedEventId}) {
    framework_delegate->NotifyCustomEvent(&test_element, event);
  }

  ASSERT_EQ(captured_psds.size(), 4u);
  const std::vector<std::string> expected_entry_points = {
      "omnibox", "copy link", "send to your devices", "qr code"};
  for (size_t i = 0; i < expected_entry_points.size(); ++i) {
    EXPECT_EQ(captured_psds[i][kCujJourneyNameKey], "ShareUrlJourney");
    EXPECT_EQ(captured_psds[i][kCujJourneyOutcomeKey],
              kCujJourneyOutcomeCompleted);
    EXPECT_EQ(captured_psds[i][kCujEntryStepKey], expected_entry_points[i]);
    EXPECT_FALSE(captured_psds[i][kCujJourneyDurationKey].empty());
  }

  const std::string hats_event_histogram =
      "CriticalUserJourney.ShareUrlJourney.HaTSSurveyEvent";
  histograms.ExpectBucketCount(
      hats_event_histogram,
      static_cast<int>(
          CriticalUserJourneyService::CriticalUserJourneyHaTSEvent::kTriggered),
      4);
  histograms.ExpectBucketCount(
      hats_event_histogram,
      static_cast<int>(
          CriticalUserJourneyService::CriticalUserJourneyHaTSEvent::kShown),
      4);
}

TEST(CriticalUserJourneyShareUrlSurveyConfigTest,
     RegistersExpectedTriggerIdAndPsdWhenEnabled) {
  hats::SurveyConfigs default_configs;
  hats::GetActiveSurveyConfigs(default_configs);
  EXPECT_FALSE(default_configs.contains(kHatsSurveyTriggerShareUrlJourney));

  base::test::ScopedFeatureList feature_list(
      kHappinessTrackingSurveysForShareUrlJourney);
  hats::SurveyConfigs active_configs;
  hats::GetActiveSurveyConfigs(active_configs);
  auto it = active_configs.find(kHatsSurveyTriggerShareUrlJourney);
  ASSERT_NE(it, active_configs.end());
  EXPECT_EQ(it->second.trigger_id, "gEAQsbU910ugnJ3q1cK0UaoRjpYW");
  EXPECT_TRUE(it->second.product_specific_bits_data_fields.empty());
  EXPECT_THAT(it->second.product_specific_string_data_fields,
              testing::ElementsAre(kCujJourneyOutcomeKey, kCujJourneyNameKey,
                                   kCujEntryStepKey, kCujJourneyDurationKey));
}

TEST(CriticalUserJourneyShareUrlDisabledTest,
     DoesNotRecordWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({kCriticalUserJourneyService},
                                {kShareUrlJourney});
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  ASSERT_TRUE(CriticalUserJourneyServiceFactory::GetForProfile(&profile));

  base::HistogramTester histograms;
  ui::test::TestElement test_element(kBrowserViewElementId, kTestContext);
  test_element.Show();

  auto* framework_delegate = ui::ElementTracker::GetFrameworkDelegate();
  framework_delegate->NotifyCustomEvent(&test_element,
                                        kOmniboxUrlCopiedEventId);
  framework_delegate->NotifyCustomEvent(&test_element, kUrlCopiedEventId);
  framework_delegate->NotifyCustomEvent(&test_element,
                                        kSendTabToSelfSentEventId);
  framework_delegate->NotifyCustomEvent(&test_element, kQrCodeSharedEventId);

  histograms.ExpectTotalCount("CriticalUserJourney.ShareUrlJourney.Result", 0);
  histograms.ExpectTotalCount("CriticalUserJourney.ShareUrlJourney.StepReached",
                              0);
}

#if BUILDFLAG(ENABLE_PRINT_PREVIEW)
TEST_F(CriticalUserJourneyProductionJourneysTest,
       PrintPreviewJourneyOutcomesAndHatsSurvey) {
  ASSERT_TRUE(CriticalUserJourneyServiceFactory::GetForProfile(&profile_));
  auto* mock_hats = static_cast<MockHatsService*>(
      HatsServiceFactory::GetForProfile(&profile_, true));

  std::vector<SurveyStringData> captured_psds;
  base::OnceClosure on_survey_launched;
  EXPECT_CALL(*mock_hats, LaunchSurvey(kHatsSurveyTriggerPrintPreviewJourney,
                                       testing::_, testing::_, testing::_,
                                       testing::_, testing::_, testing::_))
      .Times(2)
      .WillRepeatedly([&](const std::string&, base::OnceClosure success_cb,
                          base::OnceClosure, const SurveyBitsData&,
                          const SurveyStringData& psd,
                          const std::optional<std::string>&,
                          const HatsService::SurveyOptions&) {
        captured_psds.push_back(psd);
        std::move(success_cb).Run();
        if (on_survey_launched) {
          std::move(on_survey_launched).Run();
        }
        return HatsService::LaunchError::kNone;
      });

  base::HistogramTester histograms;
  ui::test::TestElement browser_view(kBrowserViewElementId, kTestContext);
  browser_view.Show();

  auto run_journey = [&](ui::CustomElementEventType end_event) {
    base::RunLoop run_loop;
    on_survey_launched = run_loop.QuitClosure();
    ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(
        &browser_view, kPrintPreviewOpenedEventId);
    ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(&browser_view,
                                                                  end_event);
    run_loop.Run();
  };

  run_journey(kPrintPreviewPrintInitiatedEventId);
  run_journey(kPrintPreviewFailedEventId);

  ASSERT_EQ(captured_psds.size(), 2u);
  EXPECT_EQ(captured_psds[0][kCujJourneyOutcomeKey],
            kCujJourneyOutcomeCompleted);
  EXPECT_EQ(captured_psds[1][kCujJourneyOutcomeKey],
            kCujJourneyOutcomeAbandoned);

  histograms.ExpectBucketCount(
      "CriticalUserJourney.PrintPreviewJourney.Result",
      CriticalUserJourneySession::JourneyResult::kCompleted, 1);
  histograms.ExpectBucketCount(
      "CriticalUserJourney.PrintPreviewJourney.Result",
      CriticalUserJourneySession::JourneyResult::kAbandoned, 1);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.PrintPreviewJourney.OverallDuration", 1);
}
#endif  // BUILDFLAG(ENABLE_PRINT_PREVIEW)

TEST_F(CriticalUserJourneyProductionJourneysTest,
       ViewDownloadedFileFromAppMenuIgnoresDownloadAndAppMenuOpen) {
  ASSERT_TRUE(CriticalUserJourneyServiceFactory::GetForProfile(&profile_));

  base::HistogramTester histograms;
  ui::test::TestElement browser_element(kBrowserViewElementId, kTestContext);
  browser_element.Show();
  ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(
      &browser_element, kDownloadEndedCustomEventId);

  ui::test::TestElement app_menu_button(kToolbarAppMenuButtonElementId,
                                        kTestContext);
  app_menu_button.Show();
  app_menu_button.Activate();

  histograms.ExpectTotalCount(
      "CriticalUserJourney.ViewDownloadedFileFromAppMenuJourney.StepReached",
      0);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.ViewDownloadedFileFromAppMenuJourney.Result", 0);
}

TEST_F(CriticalUserJourneyProductionJourneysTest,
       ViewDownloadedFileFromAppMenuStartsAtDownloadsMenuItem) {
  ASSERT_TRUE(CriticalUserJourneyServiceFactory::GetForProfile(&profile_));

  auto* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetForProfile(&profile_, true));
  base::RunLoop run_loop;
  SurveyStringData captured_psd;
  EXPECT_CALL(
      *mock_hats_service,
      LaunchSurvey(kHatsSurveyTriggerDownloadJourney, testing::_, testing::_,
                   testing::_, testing::_, testing::_, testing::_))
      .WillOnce(testing::DoAll(
          testing::SaveArg<4>(&captured_psd),
          testing::InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit),
          testing::Return(HatsService::LaunchError::kNone)));

  base::HistogramTester histograms;
  ui::test::TestElement downloads_item(AppMenuModel::kDownloadsMenuItem,
                                       kTestContext);
  downloads_item.Show();
  downloads_item.Activate();
  downloads_item.Hide();

  ui::test::TestElement browser_element(kBrowserViewElementId, kTestContext);
  browser_element.Show();
  ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(
      &browser_element, kDownloadedFileOpenedCustomEventId);
  run_loop.Run();

  EXPECT_THAT(histograms.GetAllSamples(
                  "CriticalUserJourney.ViewDownloadedFileFromAppMenuJourney."
                  "StepReached"),
              testing::ElementsAre(
                  base::Bucket(static_cast<int>(
                                   ViewDownloadedFileFromAppMenuJourneySteps::
                                       kDownloadsMenuItemClicked),
                               1),
                  base::Bucket(static_cast<int>(
                                   ViewDownloadedFileFromAppMenuJourneySteps::
                                       kDownloadedFileClicked),
                               1)));
  histograms.ExpectTotalCount(
      "CriticalUserJourney.ViewDownloadedFileFromAppMenuJourney."
      "Step3ToStep4Duration",
      1);
  histograms.ExpectUniqueSample(
      "CriticalUserJourney.ViewDownloadedFileFromAppMenuJourney.Result",
      CriticalUserJourneySession::JourneyResult::kCompleted, 1);
  EXPECT_EQ(captured_psd[kCujJourneyNameKey],
            "ViewDownloadedFileFromAppMenuJourney");
  EXPECT_EQ(captured_psd[kCujJourneyOutcomeKey], kCujJourneyOutcomeCompleted);
}

TEST_F(CriticalUserJourneyProductionJourneysTest,
       ViewDownloadedFileFromAppMenuDismissalBelowMinDwellSuppressesHats) {
  ExpectNoSurveyLaunch();

  base::HistogramTester histograms;
  ui::test::TestElement browser_element(kBrowserViewElementId, kTestContext);
  browser_element.Show();
  ui::test::TestElement downloads_item(AppMenuModel::kDownloadsMenuItem,
                                       kTestContext);
  downloads_item.Show();
  downloads_item.Activate();
  downloads_item.Hide();

  task_environment_.FastForwardBy(base::Seconds(1));
  RunAndWaitForHistogram(
      "CriticalUserJourney.ViewDownloadedFileFromAppMenuJourney.Result", [&] {
        NotifyCustomEvent(&browser_element, kDownloadsPageClosedNoOpenEventId);
      });

  histograms.ExpectUniqueSample(
      "CriticalUserJourney.ViewDownloadedFileFromAppMenuJourney.Result",
      CriticalUserJourneySession::JourneyResult::kAbandonedBelowDwell, 1);
  histograms.ExpectUniqueSample(
      "CriticalUserJourney.ViewDownloadedFileFromAppMenuJourney.StepAborted",
      static_cast<int>(ViewDownloadedFileFromAppMenuJourneySteps::
                           kCloseDownloadsPageWithoutOpen),
      1);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.ViewDownloadedFileFromAppMenuJourney."
      "Step3ToStep5Duration",
      0);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.ViewDownloadedFileFromAppMenuJourney."
      "OverallDuration",
      0);
}

TEST_F(CriticalUserJourneyProductionJourneysTest,
       ViewDownloadedFileFromAppMenuDismissalAtMinDwellIsolatesWindows) {
  auto survey_future = ExpectSurveyLaunch(kHatsSurveyTriggerDownloadJourney);

  base::HistogramTester histograms;
  ui::test::TestElement browser_element_1(kBrowserViewElementId, kTestContext);
  browser_element_1.Show();
  ui::test::TestElement browser_element_2(kBrowserViewElementId,
                                          kSecondTestContext);
  browser_element_2.Show();

  ui::test::TestElement downloads_item(AppMenuModel::kDownloadsMenuItem,
                                       kTestContext);
  downloads_item.Show();
  downloads_item.Activate();
  downloads_item.Hide();

  task_environment_.FastForwardBy(base::Seconds(1));
  // Events in a different browser window must not end this session. Advancing
  // the second half of the 2s dwell flushes any queued InteractionSequence
  // transitions before checking the zero count.
  NotifyCustomEvent(&browser_element_2, kDownloadedFileOpenedCustomEventId);
  NotifyCustomEvent(&browser_element_2, kDownloadsPageClosedNoOpenEventId);
  task_environment_.FastForwardBy(base::Seconds(1));
  histograms.ExpectTotalCount(
      "CriticalUserJourney.ViewDownloadedFileFromAppMenuJourney.Result", 0);

  NotifyCustomEvent(&browser_element_1, kDownloadsPageClosedNoOpenEventId);
  SurveyStringData captured_psd = survey_future.Take();

  histograms.ExpectUniqueSample(
      "CriticalUserJourney.ViewDownloadedFileFromAppMenuJourney.Result",
      CriticalUserJourneySession::JourneyResult::kAbandoned, 1);
  histograms.ExpectBucketCount(
      "CriticalUserJourney.ViewDownloadedFileFromAppMenuJourney.StepReached",
      static_cast<int>(ViewDownloadedFileFromAppMenuJourneySteps::
                           kCloseDownloadsPageWithoutOpen),
      1);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.ViewDownloadedFileFromAppMenuJourney."
      "Step3ToStep5Duration",
      1);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.ViewDownloadedFileFromAppMenuJourney."
      "OverallDuration",
      0);
  EXPECT_EQ(captured_psd[kCujJourneyOutcomeKey], kCujJourneyOutcomeAbandoned);
  EXPECT_EQ(captured_psd[kCujJourneyNameKey],
            "ViewDownloadedFileFromAppMenuJourney");
}

class CriticalUserJourneyCustomizeChromeTest : public testing::Test {
 public:
  CriticalUserJourneyCustomizeChromeTest() {
    feature_list_.InitWithFeatures(
        {kCriticalUserJourneyService, kCustomizeChromeJourney}, {});
  }

  void SetUp() override {
    testing::Test::SetUp();
    HatsServiceFactory::GetInstance()->SetTestingFactory(
        &profile_, base::BindRepeating(&BuildMockHatsService));
    ASSERT_TRUE(CriticalUserJourneyServiceFactory::GetForProfile(&profile_));
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingProfile profile_;
};

TEST_F(CriticalUserJourneyCustomizeChromeTest, CompletesOnThemeChange) {
  auto* mock_hats = static_cast<MockHatsService*>(
      HatsServiceFactory::GetForProfile(&profile_, true));
  SurveyStringData captured_psd;
  EXPECT_CALL(*mock_hats, LaunchSurvey(kHatsSurveyTriggerCustomizeChromeJourney,
                                       testing::_, testing::_, testing::_,
                                       testing::_, testing::_, testing::_))
      .WillOnce([&captured_psd](const std::string&,
                                base::OnceClosure success_cb, base::OnceClosure,
                                const SurveyBitsData&,
                                const SurveyStringData& psd,
                                const std::optional<std::string>&,
                                const HatsService::SurveyOptions&) {
        captured_psd = psd;
        std::move(success_cb).Run();
        return HatsService::LaunchError::kNone;
      });

  base::HistogramTester histograms;
  ui::test::TestElement browser_view(kBrowserViewElementId, kTestContext);
  browser_view.Show();
  ui::test::TestElement side_panel(kCustomizeChromeSidePanelWebViewElementId,
                                   kTestContext);
  side_panel.Show();
  base::RunLoop().RunUntilIdle();

  ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(
      &browser_view, kBrowserThemeChangedEventId);
  base::RunLoop().RunUntilIdle();

  histograms.ExpectUniqueSample(
      "CriticalUserJourney.CustomizeChromeJourney.Result",
      CriticalUserJourneySession::JourneyResult::kCompleted, 1);
  histograms.ExpectBucketCount(
      "CriticalUserJourney.CustomizeChromeJourney.StepReached",
      static_cast<int>(CustomizeChromeJourneySteps::kSidePanelShown), 1);
  histograms.ExpectBucketCount(
      "CriticalUserJourney.CustomizeChromeJourney.StepReached",
      static_cast<int>(CustomizeChromeJourneySteps::kThemeOrColorSelected), 1);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.CustomizeChromeJourney.Step1ToStep2Duration", 1);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.CustomizeChromeJourney.OverallDuration", 1);
  EXPECT_EQ(captured_psd[kCujJourneyOutcomeKey], kCujJourneyOutcomeCompleted);
  EXPECT_EQ(captured_psd[kCujJourneyNameKey], "CustomizeChromeJourney");
}

TEST_F(CriticalUserJourneyCustomizeChromeTest,
       CompletesOnCustomizationApplied) {
  auto* mock_hats = static_cast<MockHatsService*>(
      HatsServiceFactory::GetForProfile(&profile_, true));
  SurveyStringData captured_psd;
  EXPECT_CALL(*mock_hats, LaunchSurvey(kHatsSurveyTriggerCustomizeChromeJourney,
                                       testing::_, testing::_, testing::_,
                                       testing::_, testing::_, testing::_))
      .WillOnce([&captured_psd](const std::string&,
                                base::OnceClosure success_cb, base::OnceClosure,
                                const SurveyBitsData&,
                                const SurveyStringData& psd,
                                const std::optional<std::string>&,
                                const HatsService::SurveyOptions&) {
        captured_psd = psd;
        std::move(success_cb).Run();
        return HatsService::LaunchError::kNone;
      });

  base::HistogramTester histograms;
  ui::test::TestElement browser_view(kBrowserViewElementId, kTestContext);
  browser_view.Show();
  ui::test::TestElement side_panel(kCustomizeChromeSidePanelWebViewElementId,
                                   kTestContext);
  side_panel.Show();
  base::RunLoop().RunUntilIdle();

  ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(
      &browser_view, kCustomizeChromeCustomizationAppliedEventId);
  base::RunLoop().RunUntilIdle();

  histograms.ExpectUniqueSample(
      "CriticalUserJourney.CustomizeChromeJourney.Result",
      CriticalUserJourneySession::JourneyResult::kCompleted, 1);
  histograms.ExpectBucketCount(
      "CriticalUserJourney.CustomizeChromeJourney.StepReached",
      static_cast<int>(CustomizeChromeJourneySteps::kSidePanelShown), 1);
  histograms.ExpectBucketCount(
      "CriticalUserJourney.CustomizeChromeJourney.StepReached",
      static_cast<int>(CustomizeChromeJourneySteps::kCustomizationApplied), 1);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.CustomizeChromeJourney.Step1ToStep4Duration", 1);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.CustomizeChromeJourney.OverallDuration", 1);
  EXPECT_EQ(captured_psd[kCujJourneyOutcomeKey], kCujJourneyOutcomeCompleted);
  EXPECT_EQ(captured_psd[kCujJourneyNameKey], "CustomizeChromeJourney");
}

TEST_F(CriticalUserJourneyCustomizeChromeTest, DismissalRespectsMinDwell) {
  auto* mock_hats = static_cast<MockHatsService*>(
      HatsServiceFactory::GetForProfile(&profile_, true));

  base::HistogramTester histograms;
  ui::test::TestElement browser_view(kBrowserViewElementId, kTestContext);
  browser_view.Show();

  // Case 1: Closing before the 2s minimum dwell records `kAbandonedBelowDwell`
  // and does not launch HaTS.
  EXPECT_CALL(*mock_hats,
              LaunchSurvey(testing::_, testing::_, testing::_, testing::_,
                           testing::_, testing::_, testing::_))
      .Times(0);
  {
    ui::test::TestElement side_panel(kCustomizeChromeSidePanelWebViewElementId,
                                     kTestContext);
    side_panel.Show();
    base::RunLoop().RunUntilIdle();

    task_environment_.FastForwardBy(base::Seconds(1));
    ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(
        &browser_view, kCustomizeChromeClosedEventId);
    base::RunLoop().RunUntilIdle();
  }
  testing::Mock::VerifyAndClearExpectations(mock_hats);

  histograms.ExpectBucketCount(
      "CriticalUserJourney.CustomizeChromeJourney.Result",
      CriticalUserJourneySession::JourneyResult::kAbandonedBelowDwell, 1);
  histograms.ExpectUniqueSample(
      "CriticalUserJourney.CustomizeChromeJourney.StepAborted",
      static_cast<int>(
          CustomizeChromeJourneySteps::kSidePanelClosedWithoutCustomization),
      1);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.CustomizeChromeJourney.OverallDuration", 0);

  // Case 2: Closing at or after the 2s minimum dwell records `kAbandoned` and
  // launches HaTS with the abandoned outcome PSD.
  SurveyStringData captured_psd;
  EXPECT_CALL(*mock_hats, LaunchSurvey(kHatsSurveyTriggerCustomizeChromeJourney,
                                       testing::_, testing::_, testing::_,
                                       testing::_, testing::_, testing::_))
      .WillOnce([&captured_psd](const std::string&,
                                base::OnceClosure success_cb, base::OnceClosure,
                                const SurveyBitsData&,
                                const SurveyStringData& psd,
                                const std::optional<std::string>&,
                                const HatsService::SurveyOptions&) {
        captured_psd = psd;
        std::move(success_cb).Run();
        return HatsService::LaunchError::kNone;
      });
  {
    ui::test::TestElement side_panel(kCustomizeChromeSidePanelWebViewElementId,
                                     kTestContext);
    side_panel.Show();
    base::RunLoop().RunUntilIdle();

    task_environment_.FastForwardBy(base::Seconds(2));
    ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(
        &browser_view, kCustomizeChromeClosedEventId);
    base::RunLoop().RunUntilIdle();
  }

  histograms.ExpectBucketCount(
      "CriticalUserJourney.CustomizeChromeJourney.Result",
      CriticalUserJourneySession::JourneyResult::kAbandoned, 1);
  histograms.ExpectBucketCount(
      "CriticalUserJourney.CustomizeChromeJourney.StepReached",
      static_cast<int>(
          CustomizeChromeJourneySteps::kSidePanelClosedWithoutCustomization),
      1);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.CustomizeChromeJourney.Step1ToStep3Duration", 1);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.CustomizeChromeJourney.OverallDuration", 0);
  EXPECT_EQ(captured_psd[kCujJourneyOutcomeKey], kCujJourneyOutcomeAbandoned);
  EXPECT_EQ(captured_psd[kCujJourneyNameKey], "CustomizeChromeJourney");
}

TEST_F(CriticalUserJourneyCustomizeChromeTest,
       SurvivesBackgroundHideAndIsolatesWindows) {
  base::HistogramTester histograms;
  ui::test::TestElement browser_view_1(kBrowserViewElementId, kTestContext);
  browser_view_1.Show();
  ui::test::TestElement browser_view_2(
      kBrowserViewElementId,
      ui::ElementContext::CreateFakeContextForTesting(2));
  browser_view_2.Show();

  ui::test::TestElement side_panel(kCustomizeChromeSidePanelWebViewElementId,
                                   kTestContext);
  side_panel.Show();
  base::RunLoop().RunUntilIdle();

  // Simulating a tab switch (`kBackgrounded`): hiding the side panel view
  // without emitting `kCustomizeChromeClosedEventId` must not abort.
  side_panel.Hide();
  base::RunLoop().RunUntilIdle();

  // Events in a different browser window context must not affect this session.
  task_environment_.FastForwardBy(base::Seconds(2));
  ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(
      &browser_view_2, kBrowserThemeChangedEventId);
  ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(
      &browser_view_2, kCustomizeChromeCustomizationAppliedEventId);
  ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(
      &browser_view_2, kCustomizeChromeClosedEventId);
  base::RunLoop().RunUntilIdle();
  histograms.ExpectTotalCount(
      "CriticalUserJourney.CustomizeChromeJourney.Result", 0);

  // Explicit close in the originating window still completes the exit branch.
  ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(
      &browser_view_1, kCustomizeChromeClosedEventId);
  base::RunLoop().RunUntilIdle();

  histograms.ExpectUniqueSample(
      "CriticalUserJourney.CustomizeChromeJourney.Result",
      CriticalUserJourneySession::JourneyResult::kAbandoned, 1);
}

class FocusModeCriticalUserJourneyTest : public testing::Test {
 public:
  static constexpr char kResultHistogram[] =
      "CriticalUserJourney.FocusModeJourney.Result";
  static constexpr char kStepReachedHistogram[] =
      "CriticalUserJourney.FocusModeJourney.StepReached";
  static constexpr char kStepAbortedHistogram[] =
      "CriticalUserJourney.FocusModeJourney.StepAborted";

  FocusModeCriticalUserJourneyTest()
      : feature_list_({kCriticalUserJourneyService, kFocusModeJourney}, {}) {}

  void SetUp() override {
    testing::Test::SetUp();
    HatsServiceFactory::GetInstance()->SetTestingFactory(
        &profile_, base::BindRepeating(&BuildMockHatsService));
    ASSERT_TRUE(CriticalUserJourneyServiceFactory::GetForProfile(&profile_));
  }

  void NotifyEvent(ui::TrackedElement* element,
                   ui::CustomElementEventType event_type) {
    ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(element,
                                                                  event_type);
  }

  MockHatsService* mock_hats() {
    return static_cast<MockHatsService*>(HatsServiceFactory::GetForProfile(
        &profile_, /*create_if_necessary=*/true));
  }

  void ExpectFocusModeSurvey(SurveyStringData* out_psd) {
    EXPECT_CALL(*mock_hats(), LaunchSurvey(kHatsSurveyTriggerFocusModeJourney,
                                           testing::_, testing::_, testing::_,
                                           testing::_, testing::_, testing::_))
        .WillOnce([out_psd](auto, base::OnceClosure ok, auto, auto,
                            const SurveyStringData& psd, auto, auto) {
          *out_psd = psd;
          std::move(ok).Run();
          return HatsService::LaunchError::kNone;
        });
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingProfile profile_;
};

TEST_F(FocusModeCriticalUserJourneyTest,
       CompletedSessionsEmitExpectedHistogramsAndPsd) {
  ui::test::TestElement browser_view(kBrowserViewElementId, kTestContext);
  browser_view.Show();

  // A 65-minute session completes cleanly (well below the 24-hour timeout).
  {
    base::HistogramTester histograms;
    SurveyStringData psd;
    ExpectFocusModeSurvey(&psd);

    NotifyEvent(&browser_view, kFocusModeEnteredGroupViaEditorBubbleEventId);
    task_environment_.FastForwardBy(base::Minutes(65));
    NotifyEvent(&browser_view, kFocusModeCompletedEventId);
    task_environment_.FastForwardBy(base::TimeDelta());

    histograms.ExpectUniqueSample(
        kResultHistogram, CriticalUserJourneySession::JourneyResult::kCompleted,
        1);
    histograms.ExpectBucketCount(
        kStepReachedHistogram,
        static_cast<int>(FocusModeJourneySteps::kEnteredGroupViaEditorBubble),
        1);
    histograms.ExpectBucketCount(
        kStepReachedHistogram,
        static_cast<int>(FocusModeJourneySteps::kCompleted), 1);
    histograms.ExpectTotalCount(
        "CriticalUserJourney.FocusModeJourney.Step2ToStep6Duration", 1);
    EXPECT_EQ(psd[kCujJourneyOutcomeKey], kCujJourneyOutcomeCompleted);
    EXPECT_EQ(psd[kCujEntryStepKey], "group editor bubble");
    EXPECT_EQ(psd[kCujJourneyDurationKey], ">60s");
    testing::Mock::VerifyAndClearExpectations(mock_hats());
  }

  // Completing a non-group multi-tab session records the expected PSD label.
  {
    base::HistogramTester histograms;
    SurveyStringData psd;
    ExpectFocusModeSurvey(&psd);

    NotifyEvent(&browser_view, kFocusModeEnteredMultiTabEventId);
    task_environment_.FastForwardBy(base::Seconds(5));
    NotifyEvent(&browser_view, kFocusModeCompletedEventId);
    task_environment_.FastForwardBy(base::TimeDelta());

    histograms.ExpectUniqueSample(
        kResultHistogram, CriticalUserJourneySession::JourneyResult::kCompleted,
        1);
    histograms.ExpectBucketCount(
        kStepReachedHistogram,
        static_cast<int>(FocusModeJourneySteps::kEnteredMultiTab), 1);
    histograms.ExpectBucketCount(
        kStepReachedHistogram,
        static_cast<int>(FocusModeJourneySteps::kCompleted), 1);
    histograms.ExpectTotalCount(
        "CriticalUserJourney.FocusModeJourney.Step5ToStep6Duration", 1);
    EXPECT_EQ(psd[kCujJourneyOutcomeKey], kCujJourneyOutcomeCompleted);
    EXPECT_EQ(psd[kCujEntryStepKey], "non group multi tab context menu");
    testing::Mock::VerifyAndClearExpectations(mock_hats());
  }
}

TEST_F(FocusModeCriticalUserJourneyTest,
       ExitBranchesRespectDwellGateAnd24HourTimeout) {
  ui::test::TestElement browser_view(kBrowserViewElementId, kTestContext);
  browser_view.Show();

  // Early exit below 2s ends with kAbandonedBelowDwell and suppresses HaTS.
  {
    base::HistogramTester histograms;
    EXPECT_CALL(*mock_hats(), LaunchSurvey).Times(0);

    NotifyEvent(&browser_view, kFocusModeEnteredGroupViaEditorBubbleEventId);
    task_environment_.FastForwardBy(base::Seconds(1));
    NotifyEvent(&browser_view, kFocusModeExitedEarlyEventId);
    task_environment_.FastForwardBy(base::TimeDelta());

    histograms.ExpectUniqueSample(
        kResultHistogram,
        CriticalUserJourneySession::JourneyResult::kAbandonedBelowDwell, 1);
    histograms.ExpectUniqueSample(
        kStepAbortedHistogram,
        static_cast<int>(FocusModeJourneySteps::kExitedEarly), 1);
    testing::Mock::VerifyAndClearExpectations(mock_hats());
  }

  // Early exit at >= 2s records kAbandoned and launches HaTS with the editor
  // bubble PSD label.
  {
    base::HistogramTester histograms;
    SurveyStringData psd;
    ExpectFocusModeSurvey(&psd);

    NotifyEvent(&browser_view, kFocusModeEnteredGroupViaEditorBubbleEventId);
    task_environment_.FastForwardBy(base::Seconds(10));
    NotifyEvent(&browser_view, kFocusModeExitedEarlyEventId);
    task_environment_.FastForwardBy(base::TimeDelta());

    histograms.ExpectUniqueSample(
        kResultHistogram, CriticalUserJourneySession::JourneyResult::kAbandoned,
        1);
    histograms.ExpectBucketCount(
        kStepReachedHistogram,
        static_cast<int>(FocusModeJourneySteps::kExitedEarly), 1);
    histograms.ExpectTotalCount(
        "CriticalUserJourney.FocusModeJourney.Step2ToStep8Duration", 1);
    EXPECT_EQ(psd[kCujJourneyOutcomeKey], kCujJourneyOutcomeAbandoned);
    EXPECT_EQ(psd[kCujEntryStepKey], "group editor bubble");
    testing::Mock::VerifyAndClearExpectations(mock_hats());
  }

  // Involuntary exit at >= 2s records kAbandoned and launches HaTS with the
  // saved-group menu PSD label.
  {
    base::HistogramTester histograms;
    SurveyStringData psd;
    ExpectFocusModeSurvey(&psd);

    NotifyEvent(&browser_view, kFocusModeEnteredGroupViaSavedGroupMenuEventId);
    task_environment_.FastForwardBy(base::Seconds(45));
    NotifyEvent(&browser_view, kFocusModeExitedInvoluntarilyEventId);
    task_environment_.FastForwardBy(base::TimeDelta());

    histograms.ExpectUniqueSample(
        kResultHistogram, CriticalUserJourneySession::JourneyResult::kAbandoned,
        1);
    histograms.ExpectBucketCount(
        kStepReachedHistogram,
        static_cast<int>(FocusModeJourneySteps::kExitedInvoluntarily), 1);
    histograms.ExpectTotalCount(
        "CriticalUserJourney.FocusModeJourney.Step3ToStep7Duration", 1);
    EXPECT_EQ(psd[kCujJourneyOutcomeKey], kCujJourneyOutcomeAbandoned);
    EXPECT_EQ(psd[kCujEntryStepKey], "group saved group menu");
    testing::Mock::VerifyAndClearExpectations(mock_hats());
  }

  // Involuntary exit on a single-tab non-group session records kAbandoned with
  // the single-tab non-group PSD label.
  {
    base::HistogramTester histograms;
    SurveyStringData psd;
    ExpectFocusModeSurvey(&psd);

    NotifyEvent(&browser_view, kFocusModeEnteredSingleTabEventId);
    task_environment_.FastForwardBy(base::Seconds(5));
    NotifyEvent(&browser_view, kFocusModeExitedInvoluntarilyEventId);
    task_environment_.FastForwardBy(base::TimeDelta());

    histograms.ExpectUniqueSample(
        kResultHistogram, CriticalUserJourneySession::JourneyResult::kAbandoned,
        1);
    histograms.ExpectBucketCount(
        kStepReachedHistogram,
        static_cast<int>(FocusModeJourneySteps::kExitedInvoluntarily), 1);
    EXPECT_EQ(psd[kCujEntryStepKey], "non group single tab context menu");
    EXPECT_EQ(psd[kCujJourneyOutcomeKey], kCujJourneyOutcomeAbandoned);
    testing::Mock::VerifyAndClearExpectations(mock_hats());
  }

  // Reaching the exact 24-hour step timeout records kTimeout without HaTS.
  {
    base::HistogramTester histograms;
    EXPECT_CALL(*mock_hats(), LaunchSurvey).Times(0);

    NotifyEvent(&browser_view, kFocusModeEnteredGroupViaTabContextMenuEventId);
    task_environment_.FastForwardBy(base::Hours(24) - base::Seconds(1));
    histograms.ExpectTotalCount(kResultHistogram, 0);
    task_environment_.FastForwardBy(base::Seconds(1));

    histograms.ExpectUniqueSample(
        kResultHistogram, CriticalUserJourneySession::JourneyResult::kTimeout,
        1);
    histograms.ExpectUniqueSample(
        kStepAbortedHistogram,
        static_cast<int>(FocusModeJourneySteps::kEnteredGroupViaTabContextMenu),
        1);
    testing::Mock::VerifyAndClearExpectations(mock_hats());
  }
}

TEST_F(CriticalUserJourneyProductionJourneysTest,
       ClearBrowsingHistoryJourneyStartsOnDialogOpenNotAppMenu) {
  ASSERT_TRUE(CriticalUserJourneyServiceFactory::GetForProfile(&profile_));

  base::HistogramTester histograms;
  constexpr char kStepReached[] =
      "CriticalUserJourney.ClearBrowsingHistoryJourney.StepReached";
  constexpr char kResult[] =
      "CriticalUserJourney.ClearBrowsingHistoryJourney.Result";

  // Activating the App Menu button without opening Delete Browsing Data must
  // not start or abort the journey.
  ui::test::TestElement app_menu(kToolbarAppMenuButtonElementId, kTestContext);
  app_menu.Show();
  app_menu.Activate();
  app_menu.Hide();
  task_environment_.FastForwardBy(base::Milliseconds(1));
  histograms.ExpectTotalCount(kStepReached, 0);
  histograms.ExpectTotalCount(kResult, 0);

  ui::test::TestElement browser_view(kBrowserViewElementId, kTestContext);
  browser_view.Show();
  auto fire_event = [&](ui::CustomElementEventType event) {
    ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(&browser_view,
                                                                  event);
    task_environment_.FastForwardBy(base::Milliseconds(1));
  };

  // Opening the dialog and deleting history completes the journey.
  fire_event(
      browsing_data_important_sites_util::kShowClearBrowsingDataDialogEventId);
  fire_event(
      browsing_data_important_sites_util::kClearBrowsingDataHistoryEventId);

  // Dismissing the dialog after the 2s dwell threshold exits as abandoned.
  fire_event(
      browsing_data_important_sites_util::kShowClearBrowsingDataDialogEventId);
  task_environment_.FastForwardBy(base::Seconds(3));
  fire_event(browsing_data_important_sites_util::
                 kDismissClearBrowsingDataDialogEventId);

  // Dismissing before 2s records below-dwell abandonment.
  fire_event(
      browsing_data_important_sites_util::kShowClearBrowsingDataDialogEventId);
  fire_event(browsing_data_important_sites_util::
                 kDismissClearBrowsingDataDialogEventId);

  histograms.ExpectBucketCount(kStepReached, 1, 0);
  histograms.ExpectBucketCount(kStepReached, 2, 0);
  histograms.ExpectBucketCount(
      kStepReached,
      static_cast<int>(ClearBrowsingHistoryJourneySteps::
                           kShowClearBrowsingDataSettingsDialog),
      3);
  histograms.ExpectBucketCount(
      kStepReached,
      static_cast<int>(
          ClearBrowsingHistoryJourneySteps::kClearBrowsingDataHistoryEvent),
      1);
  histograms.ExpectBucketCount(
      kStepReached,
      static_cast<int>(
          ClearBrowsingHistoryJourneySteps::kDismissClearBrowsingDataDialog),
      1);
  histograms.ExpectBucketCount(
      kResult, CriticalUserJourneySession::JourneyResult::kCompleted, 1);
  histograms.ExpectBucketCount(
      kResult, CriticalUserJourneySession::JourneyResult::kAbandoned, 1);
  histograms.ExpectBucketCount(
      kResult, CriticalUserJourneySession::JourneyResult::kAbandonedBelowDwell,
      1);
}

TEST_F(CriticalUserJourneyProductionJourneysTest,
       PickUpJourneyEntryPointsCompleteAndQuickBounceExits) {
  ASSERT_TRUE(CriticalUserJourneyServiceFactory::GetForProfile(&profile_));
  auto* mock_hats = static_cast<MockHatsService*>(
      HatsServiceFactory::GetForProfile(&profile_, true));

  SurveyStringData captured_psd;
  base::OnceClosure on_survey_launched;
  EXPECT_CALL(*mock_hats, LaunchSurvey(kHatsSurveyTriggerPickUpJourney,
                                       testing::_, testing::_, testing::_,
                                       testing::_, testing::_, testing::_))
      .Times(9)
      .WillRepeatedly([&](auto, base::OnceClosure ok, auto, auto,
                          const SurveyStringData& psd, auto, auto) {
        captured_psd = psd;
        std::move(ok).Run();
        if (on_survey_launched) {
          std::move(on_survey_launched).Run();
        }
        return HatsService::LaunchError::kNone;
      });

  ui::test::TestElement browser_view(kBrowserViewElementId, kTestContext);
  browser_view.Show();
  auto* delegate = ui::ElementTracker::GetFrameworkDelegate();
  auto run_journey = [&](ui::CustomElementEventType start_event,
                         ui::CustomElementEventType end_event) {
    base::RunLoop run_loop;
    on_survey_launched = run_loop.QuitClosure();
    delegate->NotifyCustomEvent(&browser_view, start_event);
    delegate->NotifyCustomEvent(&browser_view, end_event);
    run_loop.Run();
  };

  constexpr char kResult[] = "CriticalUserJourney.PickUpJourney.Result";
  constexpr char kStepReached[] =
      "CriticalUserJourney.PickUpJourney.StepReached";

  struct EntryCase {
    ui::CustomElementEventType event;
    PickUpJourneySteps step;
    const char* entry_point;
  };
  const EntryCase kCases[] = {
      {kPickUpEnteredViaBookmarkEventId,
       PickUpJourneySteps::kEnteredViaBookmark, "bookmark"},
      {kPickUpEnteredViaHistoryEventId, PickUpJourneySteps::kEnteredViaHistory,
       "history"},
      {kPickUpEnteredViaNtpShortcutEventId,
       PickUpJourneySteps::kEnteredViaNtpShortcut, "new tab shortcut"},
      {kPickUpEnteredViaOmniboxHistoryEventId,
       PickUpJourneySteps::kEnteredViaOmniboxHistory, "omnibox history"},
      {kPickUpEnteredViaReopenClosedTabEventId,
       PickUpJourneySteps::kEnteredViaReopenClosedTab, "reopen closed tab"},
      {kPickUpEnteredViaRecentTabsEventId,
       PickUpJourneySteps::kEnteredViaRecentTabs, "recent tabs"},
      {kPickUpEnteredViaTabSearchEventId,
       PickUpJourneySteps::kEnteredViaTabSearch, "tab search"},
      {kPickUpEnteredViaSavedTabGroupEventId,
       PickUpJourneySteps::kEnteredViaSavedTabGroup, "saved tab group"},
  };

  for (const auto& entry : kCases) {
    SCOPED_TRACE(entry.entry_point);
    base::HistogramTester histograms;
    run_journey(entry.event, kPickUpCompletedEventId);

    histograms.ExpectUniqueSample(
        kResult, CriticalUserJourneySession::JourneyResult::kCompleted, 1);
    histograms.ExpectBucketCount(kStepReached, static_cast<int>(entry.step), 1);
    histograms.ExpectBucketCount(
        kStepReached, static_cast<int>(PickUpJourneySteps::kCompleted), 1);
    histograms.ExpectTotalCount(
        base::StringPrintf(
            "CriticalUserJourney.PickUpJourney.Step%dToStep9Duration",
            static_cast<int>(entry.step)),
        1);
    EXPECT_EQ(captured_psd[kCujJourneyNameKey], "PickUpJourney");
    EXPECT_EQ(captured_psd[kCujJourneyOutcomeKey], kCujJourneyOutcomeCompleted);
    EXPECT_EQ(captured_psd[kCujEntryStepKey], entry.entry_point);
    EXPECT_FALSE(captured_psd[kCujJourneyDurationKey].empty());
  }

  {
    base::HistogramTester histograms;
    run_journey(kPickUpEnteredViaHistoryEventId,
                kPickUpExitedQuickBounceEventId);

    histograms.ExpectUniqueSample(
        kResult, CriticalUserJourneySession::JourneyResult::kAbandoned, 1);
    histograms.ExpectBucketCount(
        kStepReached, static_cast<int>(PickUpJourneySteps::kExitedQuickBounce),
        1);
    histograms.ExpectTotalCount(
        "CriticalUserJourney.PickUpJourney.Step2ToStep10Duration", 1);
    EXPECT_EQ(captured_psd[kCujJourneyOutcomeKey], kCujJourneyOutcomeAbandoned);
    EXPECT_EQ(captured_psd[kCujEntryStepKey], "history");
  }
}

TEST(CriticalUserJourneyPickUpSurveyConfigTest,
     RegistersExpectedTriggerIdAndPsdWhenEnabled) {
  hats::SurveyConfigs default_configs;
  hats::GetActiveSurveyConfigs(default_configs);
  EXPECT_FALSE(default_configs.contains(kHatsSurveyTriggerPickUpJourney));

  base::test::ScopedFeatureList feature_list(
      kHappinessTrackingSurveysForPickUpJourney);
  hats::SurveyConfigs active_configs;
  hats::GetActiveSurveyConfigs(active_configs);
  auto it = active_configs.find(kHatsSurveyTriggerPickUpJourney);
  ASSERT_NE(it, active_configs.end());
  EXPECT_EQ(it->second.trigger_id, "tVsCZ2mLS0ugnJ3q1cK0RT87iGKb");
  EXPECT_TRUE(it->second.product_specific_bits_data_fields.empty());
  EXPECT_THAT(it->second.product_specific_string_data_fields,
              testing::ElementsAre(kCujJourneyOutcomeKey, kCujJourneyNameKey,
                                   kCujEntryStepKey, kCujJourneyDurationKey));
}

#if BUILDFLAG(ENABLE_PDF)
class CriticalUserJourneyEditPdfTest : public testing::Test {
 public:
  CriticalUserJourneyEditPdfTest() {
    feature_list_.InitWithFeatures(
        {kCriticalUserJourneyService, kEditPdfJourney}, {});
  }

  void SetUp() override {
    testing::Test::SetUp();
    HatsServiceFactory::GetInstance()->SetTestingFactory(
        &profile_, base::BindRepeating(&BuildMockHatsService));
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingProfile profile_;
};

TEST_F(CriticalUserJourneyEditPdfTest, OutcomesDwellTimeoutAndHatsPsd) {
  ASSERT_TRUE(CriticalUserJourneyServiceFactory::GetForProfile(&profile_));
  auto* mock_hats = static_cast<MockHatsService*>(
      HatsServiceFactory::GetForProfile(&profile_, true));

  std::vector<SurveyStringData> psds;
  EXPECT_CALL(*mock_hats, LaunchSurvey(kHatsSurveyTriggerEditPdfJourney,
                                       testing::_, testing::_, testing::_,
                                       testing::_, testing::_, testing::_))
      .Times(4)
      .WillRepeatedly([&](const std::string&, base::OnceClosure success_cb,
                          base::OnceClosure, const SurveyBitsData&,
                          const SurveyStringData& psd,
                          const std::optional<std::string>&,
                          const HatsService::SurveyOptions&) {
        psds.push_back(psd);
        std::move(success_cb).Run();
        return HatsService::LaunchError::kNone;
      });

  base::HistogramTester histograms;
  ui::test::TestElement view1(kBrowserViewElementId, kTestContext);
  ui::test::TestElement view2(
      kBrowserViewElementId,
      ui::ElementContext::CreateFakeContextForTesting(2));
  view1.Show();
  view2.Show();

  auto run = [&](ui::TrackedElement* start_el, ui::CustomElementEventType start,
                 base::TimeDelta dwell, ui::TrackedElement* end_el,
                 ui::CustomElementEventType end) {
    ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(start_el,
                                                                  start);
    if (!dwell.is_zero()) {
      task_environment_.FastForwardBy(dwell);
    }
    ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(end_el, end);
    task_environment_.FastForwardBy(base::TimeDelta());
  };

  // Draw -> Save and Text -> Print across windows (`ContextMode::kAny`).
  run(&view1, kEditPdfEnteredDrawModeEventId, base::Seconds(5), &view2,
      kEditPdfSavedEventId);
  run(&view1, kEditPdfEnteredTextModeEventId, base::Seconds(5), &view2,
      kEditPdfPrintedEventId);

  // Dirty exit (0s min_dwell) -> kAbandoned + HaTS; clean exit <2s ->
  // kAbandonedBelowDwell (no HaTS); clean exit >=2s -> kAbandoned + HaTS.
  run(&view1, kEditPdfEnteredDrawModeEventId, base::TimeDelta(), &view1,
      kEditPdfExitedDirtyEventId);
  run(&view1, kEditPdfEnteredTextModeEventId, base::Seconds(1), &view1,
      kEditPdfExitedCleanEventId);
  run(&view1, kEditPdfEnteredTextModeEventId, base::Seconds(2), &view2,
      kEditPdfExitedCleanEventId);

  // 30-minute timeout fires without HaTS.
  ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(
      &view1, kEditPdfEnteredDrawModeEventId);
  task_environment_.FastForwardBy(base::Minutes(30));

  ASSERT_EQ(psds.size(), 4u);
  EXPECT_EQ(psds[0][kCujEntryStepKey], "draw button");
  EXPECT_EQ(psds[0][kCujJourneyOutcomeKey], kCujJourneyOutcomeCompleted);
  EXPECT_EQ(psds[1][kCujEntryStepKey], "text button");
  EXPECT_EQ(psds[1][kCujJourneyOutcomeKey], kCujJourneyOutcomeCompleted);
  EXPECT_EQ(psds[2][kCujEntryStepKey], "draw button");
  EXPECT_EQ(psds[2][kCujJourneyOutcomeKey], kCujJourneyOutcomeAbandoned);
  EXPECT_EQ(psds[3][kCujEntryStepKey], "text button");
  EXPECT_EQ(psds[3][kCujJourneyOutcomeKey], kCujJourneyOutcomeAbandoned);

  histograms.ExpectBucketCount(
      "CriticalUserJourney.EditPdfJourney.Result",
      CriticalUserJourneySession::JourneyResult::kCompleted, 2);
  histograms.ExpectBucketCount(
      "CriticalUserJourney.EditPdfJourney.Result",
      CriticalUserJourneySession::JourneyResult::kAbandoned, 2);
  histograms.ExpectBucketCount(
      "CriticalUserJourney.EditPdfJourney.Result",
      CriticalUserJourneySession::JourneyResult::kAbandonedBelowDwell, 1);
  histograms.ExpectBucketCount(
      "CriticalUserJourney.EditPdfJourney.Result",
      CriticalUserJourneySession::JourneyResult::kTimeout, 1);
  histograms.ExpectTotalCount(
      "CriticalUserJourney.EditPdfJourney.OverallDuration", 2);
}
#endif  // BUILDFLAG(ENABLE_PDF)

TEST_F(CriticalUserJourneyProductionJourneysTest,
       SearchJourneyEntryPointsCompleteAcrossContexts) {
  ASSERT_TRUE(CriticalUserJourneyServiceFactory::GetForProfile(&profile_));
  auto* mock_hats = static_cast<MockHatsService*>(
      HatsServiceFactory::GetForProfile(&profile_, true));

  SurveyStringData captured_psd;
  base::OnceClosure on_survey_launched;
  EXPECT_CALL(*mock_hats, LaunchSurvey(kHatsSurveyTriggerSearchJourney,
                                       testing::_, testing::_, testing::_,
                                       testing::_, testing::_, testing::_))
      .Times(2)
      .WillRepeatedly([&](auto, base::OnceClosure ok, auto, auto,
                          const SurveyStringData& psd, auto, auto) {
        captured_psd = psd;
        std::move(ok).Run();
        if (on_survey_launched) {
          std::move(on_survey_launched).Run();
        }
        return HatsService::LaunchError::kNone;
      });

  constexpr ui::ElementContext kSecondContext =
      ui::ElementContext::CreateFakeContextForTesting(2);
  ui::test::TestElement source_browser(kBrowserViewElementId, kTestContext);
  source_browser.Show();
  ui::test::TestElement target_browser(kBrowserViewElementId, kSecondContext);
  target_browser.Show();

  auto* delegate = ui::ElementTracker::GetFrameworkDelegate();
  struct EntryCase {
    ui::CustomElementEventType event;
    SearchJourneySteps step;
    const char* entry_point;
    const raw_ref<ui::test::TestElement> completion_element;
  };
  const EntryCase kCases[] = {
      {kSearchInitiatedFromOmniboxEventId,
       SearchJourneySteps::kInitiatedFromOmnibox, "omnibox",
       raw_ref(target_browser)},
      {kSearchInitiatedFromNtpSearchboxEventId,
       SearchJourneySteps::kInitiatedFromNtpSearchbox, "new tab searchbox",
       raw_ref(source_browser)},
  };

  constexpr char kResult[] = "CriticalUserJourney.SearchJourney.Result";
  constexpr char kStepReached[] =
      "CriticalUserJourney.SearchJourney.StepReached";
  constexpr char kHatsEvent[] =
      "CriticalUserJourney.SearchJourney.HaTSSurveyEvent";

  for (const auto& entry : kCases) {
    SCOPED_TRACE(entry.entry_point);
    base::HistogramTester histograms;
    base::RunLoop run_loop;
    on_survey_launched = run_loop.QuitClosure();
    delegate->NotifyCustomEvent(&source_browser, entry.event);
    delegate->NotifyCustomEvent(&entry.completion_element.get(),
                                kSearchResultsLoadedEventId);
    run_loop.Run();

    histograms.ExpectUniqueSample(
        kResult, CriticalUserJourneySession::JourneyResult::kCompleted, 1);
    histograms.ExpectBucketCount(kStepReached, static_cast<int>(entry.step), 1);
    histograms.ExpectBucketCount(
        kStepReached, static_cast<int>(SearchJourneySteps::kResultsLoaded), 1);
    histograms.ExpectTotalCount(
        base::StringPrintf(
            "CriticalUserJourney.SearchJourney.Step%dToStep3Duration",
            static_cast<int>(entry.step)),
        1);
    histograms.ExpectTotalCount(
        "CriticalUserJourney.SearchJourney.OverallDuration", 1);
    histograms.ExpectBucketCount(
        kHatsEvent,
        CriticalUserJourneyService::CriticalUserJourneyHaTSEvent::kTriggered,
        1);
    histograms.ExpectBucketCount(
        kHatsEvent,
        CriticalUserJourneyService::CriticalUserJourneyHaTSEvent::kShown, 1);
    EXPECT_EQ(captured_psd[kCujJourneyNameKey], "SearchJourney");
    EXPECT_EQ(captured_psd[kCujJourneyOutcomeKey], kCujJourneyOutcomeCompleted);
    EXPECT_EQ(captured_psd[kCujEntryStepKey], entry.entry_point);
    EXPECT_FALSE(captured_psd[kCujJourneyDurationKey].empty());
    EXPECT_EQ(captured_psd.size(), 4u);
  }
}

TEST(CriticalUserJourneySearchSurveyConfigTest,
     RegistersExpectedTriggerIdAndPsdWhenEnabled) {
  hats::SurveyConfigs default_configs;
  hats::GetActiveSurveyConfigs(default_configs);
  EXPECT_FALSE(default_configs.contains(kHatsSurveyTriggerSearchJourney));

  base::test::ScopedFeatureList feature_list(
      kHappinessTrackingSurveysForSearchJourney);
  hats::SurveyConfigs active_configs;
  hats::GetActiveSurveyConfigs(active_configs);
  auto it = active_configs.find(kHatsSurveyTriggerSearchJourney);
  ASSERT_NE(it, active_configs.end());
  EXPECT_EQ(it->second.trigger_id, "BKy8JpnJ50ugnJ3q1cK0YpTiy7AG");
  EXPECT_TRUE(it->second.product_specific_bits_data_fields.empty());
  EXPECT_THAT(it->second.product_specific_string_data_fields,
              testing::ElementsAre(kCujJourneyOutcomeKey, kCujJourneyNameKey,
                                   kCujEntryStepKey, kCujJourneyDurationKey));
}

}  // namespace metrics
