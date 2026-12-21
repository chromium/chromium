// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/reporting/enterprise_critical_action_observer.h"

#include <memory>
#include <optional>

#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "chrome/browser/critical_actions/critical_action_factory.h"
#include "chrome/browser/enterprise/connectors/reporting/enterprise_critical_action_observer_factory.h"
#include "chrome/test/base/testing_profile.h"
#include "components/critical_actions/core/browser/critical_action_service.h"
#include "components/critical_actions/core/browser/critical_action_types.h"
#include "components/critical_actions/core/browser/features.h"
#include "components/enterprise/connectors/core/features.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace enterprise_connectors {

namespace {

using critical_actions::ActionSource;
using critical_actions::ActionType;
using critical_actions::CriticalActionEntry;
using critical_actions::CriticalActionFactory;
using critical_actions::CriticalActionService;
using Outcome = EnterpriseCriticalActionReportingOutcome;

CriticalActionEntry CreateEntry(ActionType action_type,
                                ActionSource action_source) {
  CriticalActionEntry entry;
  entry.critical_action_id = base::Uuid::GenerateRandomV4().AsLowercaseString();
  entry.timestamp = base::Time::Now();
  entry.action_type = action_type;
  entry.action_source = action_source;
  return entry;
}

// Sets `kEnterpriseCriticalActionReporting` and `kCriticalActionHistory` for
// as long as it is alive.
class ScopedFeatures {
 public:
  ScopedFeatures(bool reporting_enabled, bool critical_action_history_enabled) {
    feature_list_.InitWithFeatureStates(
        {{kEnterpriseCriticalActionReporting, reporting_enabled},
         {critical_actions::features::kCriticalActionHistory,
          critical_action_history_enabled}});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

}  // namespace

class EnterpriseCriticalActionObserverTest : public testing::Test {
 protected:
  explicit EnterpriseCriticalActionObserverTest(
      bool reporting_enabled = true,
      bool critical_action_history_enabled = true)
      : features_(reporting_enabled, critical_action_history_enabled) {}

  // Declared before `task_environment_`, so that the features are set before
  // any thread can read them.
  ScopedFeatures features_;
  content::BrowserTaskEnvironment task_environment_;
  base::HistogramTester histogram_tester_;
};

class EnterpriseCriticalActionObserverReportingDisabledTest
    : public EnterpriseCriticalActionObserverTest {
 protected:
  EnterpriseCriticalActionObserverReportingDisabledTest()
      : EnterpriseCriticalActionObserverTest(/*reporting_enabled=*/false) {}
};

class EnterpriseCriticalActionObserverHistoryDisabledTest
    : public EnterpriseCriticalActionObserverTest {
 protected:
  EnterpriseCriticalActionObserverHistoryDisabledTest()
      : EnterpriseCriticalActionObserverTest(
            /*reporting_enabled=*/true,
            /*critical_action_history_enabled=*/false) {}
};

TEST_F(EnterpriseCriticalActionObserverReportingDisabledTest,
       FactoryReturnsNoService) {
  std::unique_ptr<TestingProfile> profile = TestingProfile::Builder().Build();

  EXPECT_FALSE(
      EnterpriseCriticalActionObserverFactory::GetForProfile(profile.get()));
}

// Without Critical Action History there is nothing to observe, so the service
// is not created.
TEST_F(EnterpriseCriticalActionObserverHistoryDisabledTest,
       FactoryReturnsNoService) {
  std::unique_ptr<TestingProfile> profile = TestingProfile::Builder().Build();

  EXPECT_FALSE(
      EnterpriseCriticalActionObserverFactory::GetForProfile(profile.get()));
}

TEST_F(EnterpriseCriticalActionObserverTest,
       MatchesPasswordManagerActionFromActor) {
  EnterpriseCriticalActionObserver observer(
      /*critical_action_service=*/nullptr);

  observer.OnCriticalActionSubmitted(
      CreateEntry(ActionType::kGooglePasswordManager, ActionSource::kActor),
      /*navigation_id=*/std::nullopt);

  histogram_tester_.ExpectUniqueSample(kCriticalActionReportingOutcomeHistogram,
                                       Outcome::kMatched, 1);
}

// The password manager logs the same action as the actor. Its entry is
// ignored, so that the action is counted once.
TEST_F(EnterpriseCriticalActionObserverTest,
       IgnoresPasswordManagerActionFromPasswordManager) {
  EnterpriseCriticalActionObserver observer(
      /*critical_action_service=*/nullptr);

  observer.OnCriticalActionSubmitted(
      CreateEntry(ActionType::kGooglePasswordManager,
                  ActionSource::kPasswordManager),
      /*navigation_id=*/std::nullopt);

  histogram_tester_.ExpectUniqueSample(kCriticalActionReportingOutcomeHistogram,
                                       Outcome::kIgnoredActionSource, 1);
}

TEST_F(EnterpriseCriticalActionObserverTest, IgnoresOtherActionTypes) {
  EnterpriseCriticalActionObserver observer(
      /*critical_action_service=*/nullptr);

  observer.OnCriticalActionSubmitted(
      CreateEntry(ActionType::kDownload, ActionSource::kActor),
      /*navigation_id=*/std::nullopt);

  histogram_tester_.ExpectUniqueSample(kCriticalActionReportingOutcomeHistogram,
                                       Outcome::kIgnoredActionType, 1);
}

// The service is created with the profile and observes the profile's
// `CriticalActionService`.
TEST_F(EnterpriseCriticalActionObserverTest,
       ObservesProfileCriticalActionService) {
  std::unique_ptr<TestingProfile> profile = TestingProfile::Builder().Build();
  CriticalActionService* critical_action_service =
      CriticalActionFactory::GetForProfile(profile.get());
  ASSERT_TRUE(critical_action_service);

  // `EnterpriseCriticalActionObserverFactory::GetForProfile()` has not been
  // called at this point, so this only works if the service was created with
  // the profile.
  critical_action_service->AddCriticalAction(
      CreateEntry(ActionType::kGooglePasswordManager, ActionSource::kActor));

  histogram_tester_.ExpectUniqueSample(kCriticalActionReportingOutcomeHistogram,
                                       Outcome::kMatched, 1);
  EnterpriseCriticalActionObserver* observer =
      EnterpriseCriticalActionObserverFactory::GetForProfile(profile.get());
  ASSERT_TRUE(observer);
  EXPECT_TRUE(observer->IsObservingForTesting());
}

TEST_F(EnterpriseCriticalActionObserverTest, StopsObservingOnShutdown) {
  std::unique_ptr<TestingProfile> profile = TestingProfile::Builder().Build();
  CriticalActionService* critical_action_service =
      CriticalActionFactory::GetForProfile(profile.get());
  ASSERT_TRUE(critical_action_service);
  EnterpriseCriticalActionObserver* observer =
      EnterpriseCriticalActionObserverFactory::GetForProfile(profile.get());
  ASSERT_TRUE(observer);
  ASSERT_TRUE(observer->IsObservingForTesting());

  // The profile calls `Shutdown()` again when it is destroyed.
  observer->Shutdown();

  EXPECT_FALSE(observer->IsObservingForTesting());
  critical_action_service->AddCriticalAction(
      CreateEntry(ActionType::kGooglePasswordManager, ActionSource::kActor));
  histogram_tester_.ExpectTotalCount(kCriticalActionReportingOutcomeHistogram,
                                     0);
}

TEST_F(EnterpriseCriticalActionObserverTest, NoServiceForIncognitoProfile) {
  std::unique_ptr<TestingProfile> profile = TestingProfile::Builder().Build();

  EXPECT_TRUE(
      EnterpriseCriticalActionObserverFactory::GetForProfile(profile.get()));
  EXPECT_FALSE(EnterpriseCriticalActionObserverFactory::GetForProfile(
      profile->GetPrimaryOTRProfile(/*create_if_needed=*/true)));
}

}  // namespace enterprise_connectors
