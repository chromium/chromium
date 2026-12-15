// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey_service.h"

#include <memory>
#include <string>

#include "base/feature.h"
#include "base/functional/bind.h"
#include "base/strings/strcat.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey.h"
#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey_registry.h"
#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey_service_factory.h"
#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey_session.h"
#include "chrome/browser/metrics/critical_user_journeys/features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/test/interaction/interactive_android_test.h"
#include "components/keyed_service/core/keyed_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/browser_test.h"
#include "ui/base/interaction/element_tracker_android.h"
#include "ui/base/interaction/interaction_sequence.h"

namespace metrics {

namespace {

BASE_FEATURE(kTestJourney, base::FEATURE_ENABLED_BY_DEFAULT);

const std::string GetMetricJourneyPrefix(const base::Feature& feature) {
  return base::StrCat({"CriticalUserJourney.", feature.name});
}

class TestCriticalUserJourneyService : public CriticalUserJourneyService {
 public:
  explicit TestCriticalUserJourneyService(Profile* profile)
      : CriticalUserJourneyService(profile) {}

 protected:
  void RegisterJourneys(CriticalUserJourneyRegistry* registry) override {
    registry->AddJourney(
        CriticalUserJourney::Builder(&kTestJourney)
            .AddStep(kToolbarBackButtonElementId,
                     ui::InteractionSequence::StepType::kActivated, 1)
            .Build());
  }
};

}  // namespace

class CriticalUserJourneyServiceAndroidBrowsertest
    : public InteractiveAndroidTest {
 public:
  CriticalUserJourneyServiceAndroidBrowsertest() {
    feature_list_.InitAndEnableFeature(kCriticalUserJourneyService);
  }
  ~CriticalUserJourneyServiceAndroidBrowsertest() override = default;

  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    AndroidBrowserTest::SetUpBrowserContextKeyedServices(context);
    CriticalUserJourneyServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
          auto service = std::make_unique<TestCriticalUserJourneyService>(
              Profile::FromBrowserContext(context));
          service->Initialize();
          return service;
        }));
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(CriticalUserJourneyServiceAndroidBrowsertest,
                       JourneyCompletion) {
  // This element may be hidden or disabled in some configurations; force it to
  // be interactable for the benefit of the proof-of-concept test.
  auto force_visibility =
      ui::ElementTrackerAndroid::GetInstance()
          ->ForceElementVisibilityForTesting(kToolbarBackButtonElementId);

  base::HistogramTester histograms;

  const std::string step_reached =
      base::StrCat({GetMetricJourneyPrefix(kTestJourney), ".StepReached"});
  const std::string result =
      base::StrCat({GetMetricJourneyPrefix(kTestJourney), ".Result"});

  RunTestSequence(
      // Step 1: Click Back Button.
      PressButton(kToolbarBackButtonElementId),
      PollUntil(
          [&]() {
            return histograms.GetBucketCount(
                       result,
                       CriticalUserJourneySession::JourneyResult::kCompleted) >
                   0;
          },
          "Check that completion histogram gets recorded."),
      Do([&]() {
        histograms.ExpectBucketCount(step_reached, 1, 1);
        histograms.ExpectUniqueSample(
            result, CriticalUserJourneySession::JourneyResult::kCompleted, 1);
      }));
}

}  // namespace metrics
