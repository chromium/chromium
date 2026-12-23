// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/browser/reporting/user_security_signals_service.h"

#include <array>
#include <string>

#include "base/run_loop.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/values.h"
#include "components/enterprise/browser/reporting/common_pref_names.h"
#include "components/enterprise/browser/reporting/report_util.h"
#include "components/enterprise/browser/reporting/reporting_features.h"
#include "components/policy/core/common/mock_policy_service.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_namespace.h"
#include "components/policy/core/common/policy_types.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "google_apis/gaia/gaia_constants.h"
#include "google_apis/gaia/gaia_urls.h"
#include "net/cookies/cookie_change_dispatcher.h"
#include "services/network/public/mojom/cookie_manager.mojom.h"
#include "services/network/test/test_cookie_manager.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace enterprise_reporting {

using testing::_;
using testing::Mock;
using testing::Return;

namespace {

constexpr char kReportTriggerMetricName[] =
    "Enterprise.SecurityReport.User.Trigger";
constexpr char kFakePolicyName[] = "TestPolicy";

class MockUserSecuritySignalsServiceDelegate
    : public UserSecuritySignalsService::Delegate {
 public:
  MockUserSecuritySignalsServiceDelegate() = default;
  ~MockUserSecuritySignalsServiceDelegate() override = default;

  MOCK_METHOD(void,
              OnReportEventTriggered,
              (SecurityReportTrigger),
              (override));
  MOCK_METHOD(network::mojom::CookieManager*, GetCookieManager, (), (override));
};

net::CanonicalCookie GetTestCookie(const GURL& url, const std::string& name) {
  std::unique_ptr<net::CanonicalCookie> cookie =
      net::CanonicalCookie::CreateSanitizedCookie(
          url, name, /*value=*/"cookie_value", /*domain=*/"." + url.GetHost(),
          /*path=*/"/", /*creation_time=*/base::Time(),
          /*expiration_time=*/base::Time(), /*last_access_time=*/base::Time(),
          /*secure=*/true, /*http_only=*/false,
          net::CookieSameSite::NO_RESTRICTION, net::COOKIE_PRIORITY_DEFAULT,
          /*partition_key=*/std::nullopt, /*status=*/nullptr);
  return *cookie;
}

}  // namespace

class UserSecuritySignalsServiceTest : public testing::Test {
 protected:
  UserSecuritySignalsServiceTest() {
    testing_prefs_.registry()->RegisterBooleanPref(
        kUserSecuritySignalsReporting, false);
    testing_prefs_.registry()->RegisterBooleanPref(
        kUserSecurityAuthenticatedReporting, false);
  }

  void SetUp() override {
    ON_CALL(delegate_, OnReportEventTriggered(_))
        .WillByDefault(
            [&](SecurityReportTrigger) { service_->OnReportUploaded(); });
    ON_CALL(delegate_, GetCookieManager())
        .WillByDefault(Return(&test_cookie_manager_));
  }

  void SetEnabledPolicy(bool enabled) {
    testing_prefs_.SetBoolean(kUserSecuritySignalsReporting, enabled);
  }

  void SetUseAuthPolicy(bool use_auth) {
    testing_prefs_.SetBoolean(kUserSecurityAuthenticatedReporting, use_auth);
  }

  int ExpectedInitialTimerReportCount() const {
    return base::FeatureList::IsEnabled(kUploadReportOnProfileOpen) ? 0 : 1;
  }

  void CreateAndRunSignalsService(bool expect_reporting_enabled = true,
                                  bool expect_using_cookie = false,
                                  bool expect_remove_observer = true,
                                  bool is_isolated_profile = false) {
    bool can_upload_signals = !is_isolated_profile;

    // Creation of the service with the pref value already enabled will trigger
    // an upload unless kUploadReportOnProfileOpen is enabled or this is an
    // isolated profile waiting for the first sign-in cookie.
    EXPECT_CALL(delegate_, OnReportEventTriggered(_))
        .Times((expect_reporting_enabled && can_upload_signals)
                   ? ExpectedInitialTimerReportCount()
                   : 0);

    EXPECT_CALL(policy_service_, AddObserver)
        .Times((expect_reporting_enabled && can_upload_signals) ? 1 : 0);

    if (expect_remove_observer) {
      EXPECT_CALL(policy_service_, RemoveObserver)
          .Times((expect_reporting_enabled && can_upload_signals) ? 1 : 0);
    }

    if (expect_using_cookie) {
      EXPECT_CALL(delegate_, GetCookieManager());
    }

    service_ = std::make_unique<UserSecuritySignalsService>(
        &testing_prefs_, &delegate_, &policy_service_, is_isolated_profile);
    service_->Start();
    task_environment_.RunUntilIdle();

    ASSERT_EQ(service_->IsSecuritySignalsReportingEnabled(),
              expect_reporting_enabled);
    ASSERT_EQ(service_->ShouldUseCookies(), expect_using_cookie);
  }

  void FastForwardTimeToTrigger() {
    task_environment_.FastForwardBy(
        UserSecuritySignalsService::GetSecurityUploadCadence());
  }

  void FastForwardByHalfTimeToTrigger() {
    // Adding a second to remove rounding errors.
    task_environment_.FastForwardBy(
        UserSecuritySignalsService::GetSecurityUploadCadence() / 2 +
        base::Seconds(1));
  }

  void FastForwardCustomTime(base::TimeDelta time) {
    task_environment_.FastForwardBy(time);
  }

  void TriggerValidCookieInsert() {
    test_cookie_manager_.DispatchCookieChange(net::CookieChangeInfo(
        GetTestCookie(GaiaUrls::GetInstance()->secure_google_url(),
                      GaiaConstants::kGaiaSigninCookieName),
        net::CookieAccessResult(), net::CookieChangeCause::INSERTED));
  }

  void FlushForTesting() {
    if (service_ && service_->cookie_listener_receiver_.is_bound()) {
      service_->cookie_listener_receiver_.FlushForTesting();
    }
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};

  TestingPrefServiceSimple testing_prefs_;
  testing::StrictMock<MockUserSecuritySignalsServiceDelegate> delegate_;
  network::TestCookieManager test_cookie_manager_;
  testing::StrictMock<policy::MockPolicyService> policy_service_;
  base::HistogramTester histogram_tester_;
  std::unique_ptr<UserSecuritySignalsService> service_ = nullptr;
};

TEST_F(UserSecuritySignalsServiceTest, NotStarted) {
  service_ = std::make_unique<UserSecuritySignalsService>(
      &testing_prefs_, &delegate_, &policy_service_);

  EXPECT_FALSE(service_->IsSecuritySignalsReportingEnabled());
  EXPECT_FALSE(service_->ShouldUseCookies());

  SetEnabledPolicy(true);
  SetUseAuthPolicy(true);

  // Pref values should be available even if the service was not started.
  EXPECT_TRUE(service_->IsSecuritySignalsReportingEnabled());
  EXPECT_TRUE(service_->ShouldUseCookies());

  // No trigger should occur even if we fast forward.
  FastForwardTimeToTrigger();
  histogram_tester_.ExpectTotalCount(kReportTriggerMetricName, 0);
}

TEST_F(UserSecuritySignalsServiceTest, PolicyDefault) {
  CreateAndRunSignalsService(/*expect_reporting_enabled=*/false);

  // No trigger should occur even if we fast forward.
  FastForwardTimeToTrigger();
  histogram_tester_.ExpectTotalCount(kReportTriggerMetricName, 0);
}

TEST_F(UserSecuritySignalsServiceTest, PolicyEnabledWithoutCookies) {
  SetEnabledPolicy(true);

  CreateAndRunSignalsService();

  histogram_tester_.ExpectBucketCount(kReportTriggerMetricName,
                                      SecurityReportTrigger::kTimer,
                                      ExpectedInitialTimerReportCount());
}

TEST_F(UserSecuritySignalsServiceTest, PolicyChangeTriggersReport) {
  SetEnabledPolicy(true);
  policy::PolicyNamespace ns(policy::POLICY_DOMAIN_CHROME, std::string());
  policy::PolicyMap previous;
  policy::PolicyMap current;
  current.Set(kFakePolicyName, policy::POLICY_LEVEL_MANDATORY,
              policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_CLOUD,
              base::Value(true), nullptr);

  CreateAndRunSignalsService();

  base::RunLoop run_loop;
  EXPECT_CALL(delegate_,
              OnReportEventTriggered(SecurityReportTrigger::kPolicyChange))
      .WillOnce([&run_loop]() { run_loop.Quit(); });

  service_->OnPolicyUpdated(ns, previous, current);
  run_loop.Run();

  histogram_tester_.ExpectBucketCount(kReportTriggerMetricName,
                                      SecurityReportTrigger::kTimer,
                                      ExpectedInitialTimerReportCount());
  histogram_tester_.ExpectBucketCount(kReportTriggerMetricName,
                                      SecurityReportTrigger::kPolicyChange, 1);
}

TEST_F(UserSecuritySignalsServiceTest,
       PolicyUpdateWithNoPolicyChange_DoesNotTriggerReport) {
  SetEnabledPolicy(true);
  policy::PolicyNamespace ns(policy::POLICY_DOMAIN_CHROME, std::string());
  policy::PolicyMap previous;
  previous.Set(kFakePolicyName, policy::POLICY_LEVEL_MANDATORY,
               policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_CLOUD,
               base::Value(true), nullptr);
  policy::PolicyMap current;
  current.Set(kFakePolicyName, policy::POLICY_LEVEL_MANDATORY,
              policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_CLOUD,
              base::Value(true), nullptr);

  CreateAndRunSignalsService();

  EXPECT_CALL(delegate_,
              OnReportEventTriggered(SecurityReportTrigger::kPolicyChange))
      .Times(0);

  service_->OnPolicyUpdated(ns, previous, current);

  histogram_tester_.ExpectBucketCount(kReportTriggerMetricName,
                                      SecurityReportTrigger::kTimer,
                                      ExpectedInitialTimerReportCount());
}

TEST_F(UserSecuritySignalsServiceTest,
       TogglingSignalsCollectionPolicy_UpdatesPolicyObservation) {
  // Initial start with policy disabled.
  SetEnabledPolicy(false);

  CreateAndRunSignalsService(/*expect_reporting_enabled=*/false,
                             /*expect_using_cookie=*/false);

  testing::Mock::VerifyAndClearExpectations(&policy_service_);
  testing::Mock::VerifyAndClearExpectations(&delegate_);

  // Enabling the policy should add an observer and trigger a report.
  base::RunLoop run_loop;
  EXPECT_CALL(delegate_, OnReportEventTriggered(_))
      .Times(1)
      .WillOnce([&run_loop]() { run_loop.Quit(); });
  EXPECT_CALL(policy_service_, AddObserver).Times(1);
  EXPECT_CALL(policy_service_, RemoveObserver).Times(1);
  SetEnabledPolicy(true);

  service_->Start();
  run_loop.Run();
}

TEST_F(UserSecuritySignalsServiceTest,
       TogglingSignalsCollectionPolicy_DisablingPolicyStopsObservation) {
  SetEnabledPolicy(true);

  CreateAndRunSignalsService(/*expect_reporting_enabled=*/true,
                             /*expect_using_cookie=*/false,
                             /*expect_remove_observer=*/false);

  testing::Mock::VerifyAndClearExpectations(&policy_service_);
  testing::Mock::VerifyAndClearExpectations(&delegate_);

  // Disabling the policy should remove the observer immediately.
  EXPECT_CALL(delegate_, OnReportEventTriggered(_)).Times(0);
  EXPECT_CALL(policy_service_, RemoveObserver).Times(1);
  SetEnabledPolicy(false);

  testing::Mock::VerifyAndClearExpectations(&policy_service_);
  testing::Mock::VerifyAndClearExpectations(&delegate_);
}

TEST_F(UserSecuritySignalsServiceTest, PolicyEnabledWithCookies_FastForwards) {
  SetEnabledPolicy(true);
  SetUseAuthPolicy(true);

  CreateAndRunSignalsService(/*expect_reporting_enabled=*/true,
                             /*expect_using_cookie=*/true);
  Mock::VerifyAndClearExpectations(&delegate_);

  // Fast forwarding should trigger another upload.
  EXPECT_CALL(delegate_, OnReportEventTriggered(SecurityReportTrigger::kTimer))
      .Times(1);
  FastForwardTimeToTrigger();
  Mock::VerifyAndClearExpectations(&delegate_);

  // Fast forwarding again should trigger another upload.
  EXPECT_CALL(delegate_, OnReportEventTriggered(SecurityReportTrigger::kTimer))
      .Times(1);
  FastForwardTimeToTrigger();

  histogram_tester_.ExpectUniqueSample(kReportTriggerMetricName,
                                       SecurityReportTrigger::kTimer,
                                       ExpectedInitialTimerReportCount() + 2);
}

// Test case to simulate when a security signals report is uploaded by a
// different service. For example, Chrome profile reporting can send a full
// report with security signals on its own schedule.
TEST_F(UserSecuritySignalsServiceTest,
       PolicyEnabledWithCookies_ExternalTriggerDelays) {
  SetEnabledPolicy(true);
  SetUseAuthPolicy(true);

  CreateAndRunSignalsService(/*expect_reporting_enabled=*/true,
                             /*expect_using_cookie=*/true);
  Mock::VerifyAndClearExpectations(&delegate_);

  // Signaling that a report was uploaded after waiting a halftime means waiting
  // another halftime should not result in a second report being triggered.
  EXPECT_CALL(delegate_, OnReportEventTriggered(SecurityReportTrigger::kTimer))
      .Times(0);
  FastForwardByHalfTimeToTrigger();
  service_->OnReportUploaded();
  FastForwardByHalfTimeToTrigger();

  histogram_tester_.ExpectBucketCount(kReportTriggerMetricName,
                                      SecurityReportTrigger::kTimer,
                                      ExpectedInitialTimerReportCount());
}

TEST_F(UserSecuritySignalsServiceTest, PolicyBecomesEnabledWithoutCookies) {
  CreateAndRunSignalsService(/*expect_reporting_enabled=*/false);
  EXPECT_FALSE(service_->IsSecuritySignalsReportingEnabled());
  EXPECT_CALL(delegate_, OnReportEventTriggered(SecurityReportTrigger::kTimer))
      .Times(0);

  // No trigger should occur even if we fast forward.
  FastForwardTimeToTrigger();
  Mock::VerifyAndClearExpectations(&delegate_);

  // A report should be triggered when the policy becomes enabled.
  EXPECT_CALL(delegate_, OnReportEventTriggered(SecurityReportTrigger::kTimer))
      .Times(1);
  EXPECT_CALL(policy_service_, AddObserver).Times(1);
  EXPECT_CALL(policy_service_, RemoveObserver).Times(1);
  SetEnabledPolicy(true);
  task_environment_.RunUntilIdle();

  histogram_tester_.ExpectUniqueSample(kReportTriggerMetricName,
                                       SecurityReportTrigger::kTimer, 1);
}

TEST_F(UserSecuritySignalsServiceTest,
       PolicyEnabledWithCookies_NullCookieManager) {
  SetEnabledPolicy(true);
  SetUseAuthPolicy(true);
  EXPECT_CALL(policy_service_, AddObserver).Times(1);
  EXPECT_CALL(policy_service_, RemoveObserver).Times(1);

  // An upload should occur first on service creation unless
  // `kUploadReportOnProfileOpen` is enabled.
  EXPECT_CALL(delegate_, OnReportEventTriggered(SecurityReportTrigger::kTimer))
      .Times(ExpectedInitialTimerReportCount());

  // Having a broken cookie manager should not cause crashes.
  EXPECT_CALL(delegate_, GetCookieManager()).WillOnce(Return(nullptr));

  service_ = std::make_unique<UserSecuritySignalsService>(
      &testing_prefs_, &delegate_, &policy_service_);
  service_->Start();
  task_environment_.RunUntilIdle();

  EXPECT_TRUE(service_->IsSecuritySignalsReportingEnabled());
  EXPECT_TRUE(service_->ShouldUseCookies());

  histogram_tester_.ExpectBucketCount(kReportTriggerMetricName,
                                      SecurityReportTrigger::kTimer,
                                      ExpectedInitialTimerReportCount());
}

TEST_F(UserSecuritySignalsServiceTest,
       PolicyEnabledWithCookies_ValidCookieAdded) {
  SetEnabledPolicy(true);
  SetUseAuthPolicy(true);

  CreateAndRunSignalsService(/*expect_reporting_enabled=*/true,
                             /*expect_using_cookie=*/true);

  EXPECT_CALL(delegate_,
              OnReportEventTriggered(SecurityReportTrigger::kCookieChange))
      .Times(1);

  // Fake that the first-party authentication cookie was inserted for the first
  // time.
  TriggerValidCookieInsert();
  FlushForTesting();

  histogram_tester_.ExpectBucketCount(kReportTriggerMetricName,
                                      SecurityReportTrigger::kTimer,
                                      ExpectedInitialTimerReportCount());
  histogram_tester_.ExpectBucketCount(kReportTriggerMetricName,
                                      SecurityReportTrigger::kCookieChange, 1);
}

TEST_F(UserSecuritySignalsServiceTest,
       PolicyEnabledWithCookies_ValidCookieUpdated) {
  SetEnabledPolicy(true);
  SetUseAuthPolicy(true);

  CreateAndRunSignalsService(/*expect_reporting_enabled=*/true,
                             /*expect_using_cookie=*/true);

  EXPECT_CALL(delegate_,
              OnReportEventTriggered(SecurityReportTrigger::kCookieChange))
      .Times(1);

  // Fake that the first-party authentication cookie was updated. When there
  // already is an existing cookie, this triggers two events:
  // - An overwrite with the old cookie,
  // - A insert with the new cookie.
  test_cookie_manager_.DispatchCookieChange(net::CookieChangeInfo(
      GetTestCookie(GaiaUrls::GetInstance()->secure_google_url(),
                    GaiaConstants::kGaiaSigninCookieName),
      net::CookieAccessResult(), net::CookieChangeCause::OVERWRITE));

  TriggerValidCookieInsert();
  FlushForTesting();

  histogram_tester_.ExpectBucketCount(kReportTriggerMetricName,
                                      SecurityReportTrigger::kTimer,
                                      ExpectedInitialTimerReportCount());
  histogram_tester_.ExpectBucketCount(kReportTriggerMetricName,
                                      SecurityReportTrigger::kCookieChange, 1);
}

TEST_F(UserSecuritySignalsServiceTest,
       PolicyEnabledWithCookies_DifferentCookieEvents) {
  SetEnabledPolicy(true);
  SetUseAuthPolicy(true);

  CreateAndRunSignalsService(/*expect_reporting_enabled=*/true,
                             /*expect_using_cookie=*/true);

  // Fake that various cookie change events were triggered, none with "INSERT" /
  // "INSERTED_NO_VALUE_CHANGE_OVERWRITE". This means no additional report
  // should be triggered.
  const auto kCases = std::to_array<net::CookieChangeCause>({
      net::CookieChangeCause::EXPLICIT,
      net::CookieChangeCause::UNKNOWN_DELETION,
      net::CookieChangeCause::OVERWRITE,
      net::CookieChangeCause::EXPIRED,
      net::CookieChangeCause::EVICTED,
      net::CookieChangeCause::EXPIRED_OVERWRITE,
      net::CookieChangeCause::INSERTED_NO_CHANGE_OVERWRITE,
  });
  for (const auto& cause : kCases) {
    test_cookie_manager_.DispatchCookieChange(net::CookieChangeInfo(
        GetTestCookie(GaiaUrls::GetInstance()->secure_google_url(),
                      GaiaConstants::kGaiaSigninCookieName),
        net::CookieAccessResult(), cause));
  }

  // Fake an insert event for unrelated cookies.
  test_cookie_manager_.DispatchCookieChange(net::CookieChangeInfo(
      GetTestCookie(GaiaUrls::GetInstance()->secure_google_url(),
                    "OTHER_1P_COOKIE"),
      net::CookieAccessResult(), net::CookieChangeCause::INSERTED));
  test_cookie_manager_.DispatchCookieChange(net::CookieChangeInfo(
      GetTestCookie(GURL("https://example.com"),
                    GaiaConstants::kGaiaSigninCookieName),
      net::CookieAccessResult(), net::CookieChangeCause::INSERTED));

  FlushForTesting();

  histogram_tester_.ExpectBucketCount(kReportTriggerMetricName,
                                      SecurityReportTrigger::kTimer,
                                      ExpectedInitialTimerReportCount());
  histogram_tester_.ExpectBucketCount(kReportTriggerMetricName,
                                      SecurityReportTrigger::kCookieChange, 2);
}

TEST_F(UserSecuritySignalsServiceTest,
       DelayedAuthPolicy_AffectsCookieWatching) {
  SetEnabledPolicy(true);
  SetUseAuthPolicy(false);

  CreateAndRunSignalsService();

  // Auth policy is not enabled, so this should not trigger any report.
  TriggerValidCookieInsert();
  FlushForTesting();

  // Turning the policy on, which will trigger a report when the cookie changes.
  EXPECT_CALL(delegate_, GetCookieManager());
  SetUseAuthPolicy(true);
  EXPECT_CALL(delegate_,
              OnReportEventTriggered(SecurityReportTrigger::kCookieChange))
      .Times(1);
  TriggerValidCookieInsert();
  FlushForTesting();

  // Turn it back off, should again not trigger an update.
  SetUseAuthPolicy(false);
  TriggerValidCookieInsert();
  FlushForTesting();

  histogram_tester_.ExpectBucketCount(kReportTriggerMetricName,
                                      SecurityReportTrigger::kTimer,
                                      ExpectedInitialTimerReportCount());
  histogram_tester_.ExpectBucketCount(kReportTriggerMetricName,
                                      SecurityReportTrigger::kCookieChange, 1);
}

// Test that verifies the default upload cadence. Every other cadence test in
// this file is expressed relative to `GetSecurityUploadCadence()`, so they pass
// for any default value; this test pins the absolute value that the CEP iOS
// signal sharing design doc (go/cep-se-ios-signals-sharing-dd) specifies.
TEST_F(UserSecuritySignalsServiceTest, DefaultCadenceIsFourHours) {
  EXPECT_EQ(base::Hours(4),
            UserSecuritySignalsService::GetSecurityUploadCadence());

  SetEnabledPolicy(true);

  CreateAndRunSignalsService();
  Mock::VerifyAndClearExpectations(&delegate_);

  // No report should be triggered just before the four hour mark.
  EXPECT_CALL(delegate_, OnReportEventTriggered(_)).Times(0);
  FastForwardCustomTime(base::Hours(4) - base::Minutes(1));
  Mock::VerifyAndClearExpectations(&delegate_);

  // Exactly one report should be triggered once four hours have elapsed.
  EXPECT_CALL(delegate_, OnReportEventTriggered(SecurityReportTrigger::kTimer))
      .Times(1);
  FastForwardCustomTime(base::Minutes(1));

  histogram_tester_.ExpectUniqueSample(kReportTriggerMetricName,
                                       SecurityReportTrigger::kTimer,
                                       ExpectedInitialTimerReportCount() + 1);
}

TEST_F(UserSecuritySignalsServiceTest, ObserverSafety) {
  SetEnabledPolicy(true);
  CreateAndRunSignalsService(true, false, /*expect_remove_observer=*/false);
  Mock::VerifyAndClearExpectations(&policy_service_);

  EXPECT_CALL(policy_service_, AddObserver).Times(0);
  service_->StartPolicyObservation();
  service_->StartPolicyObservation();
  Mock::VerifyAndClearExpectations(&policy_service_);

  // The first call to StopPolicyObservation() should remove the observer.
  EXPECT_CALL(policy_service_, RemoveObserver).Times(1);
  service_->StopPolicyObservation();
  Mock::VerifyAndClearExpectations(&policy_service_);

  // More calls to StopPolicyObservation() should not remove the observer.
  EXPECT_CALL(policy_service_, RemoveObserver).Times(0);
  service_->StopPolicyObservation();
  service_->StopPolicyObservation();
  Mock::VerifyAndClearExpectations(&policy_service_);
}

TEST_F(UserSecuritySignalsServiceTest,
       StartupReportSkippedWhenProfileOpenReportEnabled) {
  base::test::ScopedFeatureList scoped_feature_list(kUploadReportOnProfileOpen);
  SetEnabledPolicy(true);

  // When `kUploadReportOnProfileOpen` is enabled, initialization does not
  // trigger an upload because `ReportScheduler` handles the profile-open
  // report.
  CreateAndRunSignalsService(/*expect_reporting_enabled=*/true);

  histogram_tester_.ExpectTotalCount(kReportTriggerMetricName, 0);

  // When timer expires, an upload is triggered as expected.
  EXPECT_CALL(delegate_, OnReportEventTriggered(SecurityReportTrigger::kTimer));
  FastForwardTimeToTrigger();

  histogram_tester_.ExpectUniqueSample(kReportTriggerMetricName,
                                       SecurityReportTrigger::kTimer, 1);
}

TEST_F(UserSecuritySignalsServiceTest,
       StartupReportSentWhenProfileOpenReportDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kUploadReportOnProfileOpen);
  SetEnabledPolicy(true);

  // When `kUploadReportOnProfileOpen` is disabled, initialization triggers
  // a startup timer report.
  CreateAndRunSignalsService(/*expect_reporting_enabled=*/true);

  histogram_tester_.ExpectUniqueSample(kReportTriggerMetricName,
                                       SecurityReportTrigger::kTimer, 1);
}

TEST_F(UserSecuritySignalsServiceTest,
       IsolatedMode_NoReportUntilFirstCookieAdded) {
  SetEnabledPolicy(true);
  SetUseAuthPolicy(true);

  CreateAndRunSignalsService(/*expect_reporting_enabled=*/true,
                             /*expect_using_cookie=*/true,
                             /*expect_remove_observer=*/false,
                             /*is_isolated_profile=*/true);

  // No report should be triggered before the first sign-in cookie is inserted,
  // even if OnReportUploaded() is called externally (e.g. manual upload).
  service_->OnReportUploaded();
  FastForwardTimeToTrigger();
  histogram_tester_.ExpectTotalCount(kReportTriggerMetricName, 0);

  // First sign-in cookie triggers a report and starts policy/timer observation.
  EXPECT_CALL(policy_service_, AddObserver).Times(1);
  EXPECT_CALL(policy_service_, RemoveObserver).Times(1);
  EXPECT_CALL(delegate_,
              OnReportEventTriggered(SecurityReportTrigger::kCookieChange));
  TriggerValidCookieInsert();
  FlushForTesting();

  EXPECT_CALL(delegate_, OnReportEventTriggered(SecurityReportTrigger::kTimer));
  FastForwardTimeToTrigger();

  histogram_tester_.ExpectBucketCount(kReportTriggerMetricName,
                                      SecurityReportTrigger::kCookieChange, 1);
  histogram_tester_.ExpectBucketCount(kReportTriggerMetricName,
                                      SecurityReportTrigger::kTimer, 1);
}

TEST_F(UserSecuritySignalsServiceTest,
       DestroyedBeforePostedTriggerTaskRuns_DoesNotNotifyDelegate) {
  auto delegate = std::make_unique<
      testing::StrictMock<MockUserSecuritySignalsServiceDelegate>>();
  EXPECT_CALL(*delegate, OnReportEventTriggered(_)).Times(0);
  EXPECT_CALL(policy_service_, AddObserver).Times(1);
  EXPECT_CALL(policy_service_, RemoveObserver).Times(1);

  auto service = std::make_unique<UserSecuritySignalsService>(
      &testing_prefs_, delegate.get(), &policy_service_);
  service->Start();

  // Enabling the policy posts a trigger task to the current sequence.
  SetEnabledPolicy(true);
  histogram_tester_.ExpectUniqueSample(kReportTriggerMetricName,
                                       SecurityReportTrigger::kTimer, 1);

  // Destroy the service and its delegate before the posted task executes,
  // mirroring `ReportScheduler` teardown during a blocked or aborted sign-in.
  service.reset();
  delegate.reset();

  task_environment_.RunUntilIdle();
}

TEST_F(UserSecuritySignalsServiceTest,
       CookieChangeGenerationIncrementsOnlyOnInsert) {
  SetEnabledPolicy(true);
  SetUseAuthPolicy(true);

  CreateAndRunSignalsService(/*expect_reporting_enabled=*/true,
                             /*expect_using_cookie=*/true);
  Mock::VerifyAndClearExpectations(&delegate_);
  EXPECT_EQ(service_->cookie_change_generation(), 0u);

  // Timer triggers do not advance the generation.
  EXPECT_CALL(delegate_, OnReportEventTriggered(SecurityReportTrigger::kTimer))
      .Times(1);
  FastForwardTimeToTrigger();
  EXPECT_EQ(service_->cookie_change_generation(), 0u);

  // Policy updates do not advance the generation.
  policy::PolicyNamespace ns(policy::POLICY_DOMAIN_CHROME, std::string());
  policy::PolicyMap previous;
  policy::PolicyMap current;
  current.Set(kFakePolicyName, policy::POLICY_LEVEL_MANDATORY,
              policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_CLOUD,
              base::Value(true), nullptr);
  base::RunLoop policy_run_loop;
  EXPECT_CALL(delegate_,
              OnReportEventTriggered(SecurityReportTrigger::kPolicyChange))
      .WillOnce([&policy_run_loop]() { policy_run_loop.Quit(); });
  service_->OnPolicyUpdated(ns, previous, current);
  policy_run_loop.Run();
  EXPECT_EQ(service_->cookie_change_generation(), 0u);

  // Non-INSERTED cookie events do not advance the generation.
  constexpr auto kNonInsertCauses = std::to_array<net::CookieChangeCause>({
      net::CookieChangeCause::EXPLICIT,
      net::CookieChangeCause::OVERWRITE,
      net::CookieChangeCause::INSERTED_NO_CHANGE_OVERWRITE,
  });
  for (net::CookieChangeCause cause : kNonInsertCauses) {
    test_cookie_manager_.DispatchCookieChange(net::CookieChangeInfo(
        GetTestCookie(GaiaUrls::GetInstance()->secure_google_url(),
                      GaiaConstants::kGaiaSigninCookieName),
        net::CookieAccessResult(), cause));
  }
  FlushForTesting();
  EXPECT_EQ(service_->cookie_change_generation(), 0u);

  // Each INSERTED event increments the generation monotonically.
  base::RunLoop cookie_run_loop;
  EXPECT_CALL(delegate_,
              OnReportEventTriggered(SecurityReportTrigger::kCookieChange))
      .WillOnce(Return())
      .WillOnce([&cookie_run_loop]() { cookie_run_loop.Quit(); });
  TriggerValidCookieInsert();
  FlushForTesting();
  EXPECT_EQ(service_->cookie_change_generation(), 1u);

  TriggerValidCookieInsert();
  FlushForTesting();
  EXPECT_EQ(service_->cookie_change_generation(), 2u);
  cookie_run_loop.Run();
}

}  // namespace enterprise_reporting
