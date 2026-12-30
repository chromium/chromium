// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/reporting/enterprise_critical_action_observer.h"

#include <cstdint>
#include <memory>
#include <optional>

#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_keyed_service_fake.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/critical_actions/critical_action_factory.h"
#include "chrome/browser/enterprise/connectors/reporting/critical_action_url_resolver.h"
#include "chrome/browser/enterprise/connectors/reporting/enterprise_critical_action_observer_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/task_id.h"
#include "components/critical_actions/core/browser/critical_action_service.h"
#include "components/critical_actions/core/browser/critical_action_types.h"
#include "components/critical_actions/core/browser/features.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/keyed_service/core/keyed_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace enterprise_connectors {

namespace {

using critical_actions::ActionSource;
using critical_actions::ActionType;
using critical_actions::CriticalActionEntry;
using critical_actions::CriticalActionFactory;
using critical_actions::CriticalActionService;
using FederatedLoginSource = EnterpriseCriticalActionFederatedLoginSource;
using Outcome = EnterpriseCriticalActionReportingOutcome;

// The prefix of the federated-login histograms that are recorded for each
// source.
constexpr char kFederatedLoginUrlResolutionHistogramPrefix[] =
    "Enterprise.CriticalActionReporting.FederatedLogin.UrlResolution.";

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

// The tests below build their own observer and notify it directly. The profile
// already has an observer of the same `CriticalActionService`, created by the
// factory, so an action added to the service would be recorded twice.
TEST_F(EnterpriseCriticalActionObserverTest,
       MatchesPasswordManagerActionFromActor) {
  TestingProfile profile;
  CriticalActionService* critical_action_service =
      CriticalActionFactory::GetForProfile(&profile);
  ASSERT_TRUE(critical_action_service);
  EnterpriseCriticalActionObserver observer(&profile, critical_action_service);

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
  TestingProfile profile;
  CriticalActionService* critical_action_service =
      CriticalActionFactory::GetForProfile(&profile);
  ASSERT_TRUE(critical_action_service);
  EnterpriseCriticalActionObserver observer(&profile, critical_action_service);

  observer.OnCriticalActionSubmitted(
      CreateEntry(ActionType::kGooglePasswordManager,
                  ActionSource::kPasswordManager),
      /*navigation_id=*/std::nullopt);

  histogram_tester_.ExpectUniqueSample(kCriticalActionReportingOutcomeHistogram,
                                       Outcome::kIgnoredActionSource, 1);
}

TEST_F(EnterpriseCriticalActionObserverTest, IgnoresOtherActionTypes) {
  TestingProfile profile;
  CriticalActionService* critical_action_service =
      CriticalActionFactory::GetForProfile(&profile);
  ASSERT_TRUE(critical_action_service);
  EnterpriseCriticalActionObserver observer(&profile, critical_action_service);

  observer.OnCriticalActionSubmitted(
      CreateEntry(ActionType::kDownload, ActionSource::kActor),
      /*navigation_id=*/std::nullopt);

  histogram_tester_.ExpectUniqueSample(kCriticalActionReportingOutcomeHistogram,
                                       Outcome::kIgnoredActionType, 1);
}

// The URL is resolved only for the entries that would be reported.
TEST_F(EnterpriseCriticalActionObserverTest,
       ObserverRecordsUrlResolutionForMatchedEntriesOnly) {
  TestingProfile profile;
  CriticalActionService* critical_action_service =
      CriticalActionFactory::GetForProfile(&profile);
  ASSERT_TRUE(critical_action_service);
  EnterpriseCriticalActionObserver observer(&profile, critical_action_service);

  observer.OnCriticalActionSubmitted(
      CreateEntry(ActionType::kGooglePasswordManager,
                  ActionSource::kPasswordManager),
      /*navigation_id=*/std::nullopt);
  observer.OnCriticalActionSubmitted(
      CreateEntry(ActionType::kDownload, ActionSource::kActor),
      /*navigation_id=*/std::nullopt);
  histogram_tester_.ExpectTotalCount(kCriticalActionUrlResolutionHistogram, 0);

  observer.OnCriticalActionSubmitted(
      CreateEntry(ActionType::kGooglePasswordManager, ActionSource::kActor),
      /*navigation_id=*/std::nullopt);

  // The matched entry has no actor task ID.
  histogram_tester_.ExpectUniqueSample(kCriticalActionUrlResolutionHistogram,
                                       CriticalActionUrlResolution::kNoTaskId,
                                       1);
}

// The observer resolves the URL with the actor service of its profile and
// with the navigation ID it is notified with.
TEST_F(EnterpriseCriticalActionObserverTest,
       ResolvesUrlWithActorServiceOfProfile) {
  content::RenderViewHostTestEnabler rvh_test_enabler;
  TestingProfile profile;
  actor::ActorKeyedServiceFactory::GetInstance()->SetTestingFactory(
      &profile, base::BindRepeating([](content::BrowserContext* context)
                                        -> std::unique_ptr<KeyedService> {
        return std::make_unique<actor::ActorKeyedServiceFake>(
            Profile::FromBrowserContext(context));
      }));
  auto* actor_service = static_cast<actor::ActorKeyedServiceFake*>(
      actor::ActorKeyedService::Get(&profile));
  const actor::TaskId task_id = actor_service->CreateTaskForTesting();

  // Give the task a tab that shows a page.
  content::WebContents::CreateParams params(&profile);
  // A task keeps the `WebContents` of its surfaces awake. That must not take a
  // real wake lock in a unit test.
  params.enable_wake_locks = false;
  std::unique_ptr<content::WebContents> web_contents = base::WrapUnique(
      content::WebContentsTester::CreateTestWebContents(params));
  content::WebContentsTester::For(web_contents.get())
      ->NavigateAndCommit(GURL("https://example.com/login"));
  actor::TestTabState tab_state(web_contents.get());
  actor::AddTabToTask(tab_state.tab, *actor_service->GetTask(task_id));

  CriticalActionService* critical_action_service =
      CriticalActionFactory::GetForProfile(&profile);
  ASSERT_TRUE(critical_action_service);
  EnterpriseCriticalActionObserver observer(&profile, critical_action_service);
  CriticalActionEntry entry =
      CreateEntry(ActionType::kGooglePasswordManager, ActionSource::kActor);
  entry.actor_task_id = base::NumberToString(task_id.value());
  observer.OnCriticalActionSubmitted(
      entry, web_contents->GetPrimaryMainFrame()->GetNavigationId());

  histogram_tester_.ExpectUniqueSample(kCriticalActionUrlResolutionHistogram,
                                       CriticalActionUrlResolution::kResolved,
                                       1);
}

// A federated login is not reported, so its outcome stays "ignored action
// type". It is measured instead: counted under its source, with the URL
// resolution recorded in the histogram of that source only.
TEST_F(EnterpriseCriticalActionObserverTest, MeasuresFederatedLoginFromActor) {
  TestingProfile profile;
  CriticalActionService* critical_action_service =
      CriticalActionFactory::GetForProfile(&profile);
  ASSERT_TRUE(critical_action_service);
  EnterpriseCriticalActionObserver observer(&profile, critical_action_service);

  observer.OnCriticalActionSubmitted(
      CreateEntry(ActionType::kFederatedLogin, ActionSource::kActor),
      /*navigation_id=*/std::nullopt);

  histogram_tester_.ExpectUniqueSample(
      kCriticalActionFederatedLoginSourceHistogram,
      FederatedLoginSource::kActor, 1);
  // The entry has no actor task ID.
  histogram_tester_.ExpectUniqueSample(
      kCriticalActionFederatedLoginUrlResolutionActorHistogram,
      CriticalActionUrlResolution::kNoTaskId, 1);
  EXPECT_EQ(1, histogram_tester_.GetTotalCountForPrefix(
                   kFederatedLoginUrlResolutionHistogramPrefix));
  histogram_tester_.ExpectUniqueSample(kCriticalActionReportingOutcomeHistogram,
                                       Outcome::kIgnoredActionType, 1);
  histogram_tester_.ExpectTotalCount(kCriticalActionUrlResolutionHistogram, 0);
}

// Unlike for a password manager action, the entry of the password manager is
// not dropped: which source to report is what the measurement is for.
TEST_F(EnterpriseCriticalActionObserverTest,
       MeasuresFederatedLoginFromPasswordManager) {
  TestingProfile profile;
  CriticalActionService* critical_action_service =
      CriticalActionFactory::GetForProfile(&profile);
  ASSERT_TRUE(critical_action_service);
  EnterpriseCriticalActionObserver observer(&profile, critical_action_service);

  observer.OnCriticalActionSubmitted(
      CreateEntry(ActionType::kFederatedLogin, ActionSource::kPasswordManager),
      /*navigation_id=*/std::nullopt);

  histogram_tester_.ExpectUniqueSample(
      kCriticalActionFederatedLoginSourceHistogram,
      FederatedLoginSource::kPasswordManager, 1);
  // The entry has no actor task ID.
  histogram_tester_.ExpectUniqueSample(
      kCriticalActionFederatedLoginUrlResolutionPasswordManagerHistogram,
      CriticalActionUrlResolution::kNoTaskId, 1);
  EXPECT_EQ(1, histogram_tester_.GetTotalCountForPrefix(
                   kFederatedLoginUrlResolutionHistogramPrefix));
  histogram_tester_.ExpectUniqueSample(kCriticalActionReportingOutcomeHistogram,
                                       Outcome::kIgnoredActionType, 1);
  histogram_tester_.ExpectTotalCount(kCriticalActionUrlResolutionHistogram, 0);
}

// No other source logs federated logins today. If one does, its entries are
// counted too.
TEST_F(EnterpriseCriticalActionObserverTest,
       MeasuresFederatedLoginFromOtherSources) {
  TestingProfile profile;
  CriticalActionService* critical_action_service =
      CriticalActionFactory::GetForProfile(&profile);
  ASSERT_TRUE(critical_action_service);
  EnterpriseCriticalActionObserver observer(&profile, critical_action_service);

  observer.OnCriticalActionSubmitted(
      CreateEntry(ActionType::kFederatedLogin, ActionSource::kAutofill),
      /*navigation_id=*/std::nullopt);
  observer.OnCriticalActionSubmitted(
      CreateEntry(ActionType::kFederatedLogin, ActionSource::kUnknown),
      /*navigation_id=*/std::nullopt);

  histogram_tester_.ExpectUniqueSample(
      kCriticalActionFederatedLoginSourceHistogram,
      FederatedLoginSource::kOther, 2);
  // The entries have no actor task ID.
  histogram_tester_.ExpectUniqueSample(
      kCriticalActionFederatedLoginUrlResolutionOtherHistogram,
      CriticalActionUrlResolution::kNoTaskId, 2);
  EXPECT_EQ(2, histogram_tester_.GetTotalCountForPrefix(
                   kFederatedLoginUrlResolutionHistogramPrefix));
}

// The URL of a federated login is resolved like the URL of a reported action:
// with the actor service of the profile and the navigation ID of the entry.
TEST_F(EnterpriseCriticalActionObserverTest,
       ResolvesUrlOfFederatedLoginFromEachSource) {
  content::RenderViewHostTestEnabler rvh_test_enabler;
  TestingProfile profile;
  actor::ActorKeyedServiceFactory::GetInstance()->SetTestingFactory(
      &profile, base::BindRepeating([](content::BrowserContext* context)
                                        -> std::unique_ptr<KeyedService> {
        return std::make_unique<actor::ActorKeyedServiceFake>(
            Profile::FromBrowserContext(context));
      }));
  auto* actor_service = static_cast<actor::ActorKeyedServiceFake*>(
      actor::ActorKeyedService::Get(&profile));
  const actor::TaskId task_id = actor_service->CreateTaskForTesting();

  // Give the task a tab that shows a page.
  content::WebContents::CreateParams params(&profile);
  // A task keeps the `WebContents` of its surfaces awake. That must not take a
  // real wake lock in a unit test.
  params.enable_wake_locks = false;
  std::unique_ptr<content::WebContents> web_contents = base::WrapUnique(
      content::WebContentsTester::CreateTestWebContents(params));
  content::WebContentsTester::For(web_contents.get())
      ->NavigateAndCommit(GURL("https://example.com/login"));
  actor::TestTabState tab_state(web_contents.get());
  actor::AddTabToTask(tab_state.tab, *actor_service->GetTask(task_id));

  CriticalActionService* critical_action_service =
      CriticalActionFactory::GetForProfile(&profile);
  ASSERT_TRUE(critical_action_service);
  EnterpriseCriticalActionObserver observer(&profile, critical_action_service);
  for (ActionSource action_source :
       {ActionSource::kActor, ActionSource::kPasswordManager}) {
    CriticalActionEntry entry =
        CreateEntry(ActionType::kFederatedLogin, action_source);
    entry.actor_task_id = base::NumberToString(task_id.value());
    observer.OnCriticalActionSubmitted(
        entry, web_contents->GetPrimaryMainFrame()->GetNavigationId());
  }

  histogram_tester_.ExpectUniqueSample(
      kCriticalActionFederatedLoginUrlResolutionActorHistogram,
      CriticalActionUrlResolution::kResolved, 1);
  histogram_tester_.ExpectUniqueSample(
      kCriticalActionFederatedLoginUrlResolutionPasswordManagerHistogram,
      CriticalActionUrlResolution::kResolved, 1);
}

// Only federated logins are measured this way.
TEST_F(EnterpriseCriticalActionObserverTest, MeasuresOnlyFederatedLogins) {
  TestingProfile profile;
  CriticalActionService* critical_action_service =
      CriticalActionFactory::GetForProfile(&profile);
  ASSERT_TRUE(critical_action_service);
  EnterpriseCriticalActionObserver observer(&profile, critical_action_service);

  observer.OnCriticalActionSubmitted(
      CreateEntry(ActionType::kDownload, ActionSource::kActor),
      /*navigation_id=*/std::nullopt);
  observer.OnCriticalActionSubmitted(
      CreateEntry(ActionType::kGooglePasswordManager, ActionSource::kActor),
      /*navigation_id=*/std::nullopt);
  observer.OnCriticalActionSubmitted(
      CreateEntry(ActionType::kGooglePasswordManager,
                  ActionSource::kPasswordManager),
      /*navigation_id=*/std::nullopt);

  // The prefix of all histograms that are recorded only for federated logins.
  static constexpr char kFederatedLoginHistogramPrefix[] =
      "Enterprise.CriticalActionReporting.FederatedLogin.";
  EXPECT_EQ(0, histogram_tester_.GetTotalCountForPrefix(
                   kFederatedLoginHistogramPrefix));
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
