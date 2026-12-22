// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstdint>
#include <memory>
#include <string>
#include <utility>

#include "ash/constants/ash_features.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/ash/boca/boca_manager.h"
#include "chrome/browser/ash/boca/boca_manager_factory.h"
#include "chrome/browser/ash/login/test/cryptohome_mixin.h"
#include "chrome/browser/ash/login/test/user_auth_config.h"
#include "chrome/browser/ash/policy/affiliation/affiliation_mixin.h"
#include "chrome/browser/ash/policy/affiliation/affiliation_test_helper.h"
#include "chrome/browser/ash/policy/core/device_policy_cros_browser_test.h"
#include "chrome/browser/ash/policy/core/device_policy_cros_test_helper.h"
#include "chrome/browser/ash/policy/reporting/metrics_reporting/metric_reporting_prefs.h"
#include "chrome/browser/policy/dm_token_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chromeos/ash/components/boca/boca_session_manager.h"
#include "chromeos/ash/components/boca/proto/session.pb.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_helper.h"
#include "chromeos/ash/components/login/session/session_termination_manager.h"
#include "chromeos/dbus/missive/missive_client_test_observer.h"
#include "components/policy/core/common/cloud/dm_token.h"
#include "components/prefs/pref_service.h"
#include "components/reporting/proto/synced/metric_data.pb.h"
#include "components/reporting/proto/synced/record.pb.h"
#include "components/reporting/proto/synced/record_constants.pb.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/cros_system_api/dbus/login_manager/dbus-constants.h"

using ::testing::Eq;
using ::testing::StrEq;

namespace reporting {
namespace {

constexpr char kTestDMToken[] = "token";
constexpr char kSessionId[] = "session-id";
constexpr char kOtherSessionId[] = "other-session-id";
constexpr int64_t kDurationSeconds = 45 * 60;

// Class Tools ends a session on the device once its scheduled time has
// passed, so test sessions start when the test runs.
int64_t StartTimeSeconds() {
  static const int64_t start_time_seconds =
      base::Time::Now().InMillisecondsSinceUnixEpoch() /
      base::Time::kMillisecondsPerSecond;
  return start_time_seconds;
}

void AssertRecordData(Priority priority, const Record& record) {
  EXPECT_THAT(priority, Eq(Priority::SLOW_BATCH));
  ASSERT_TRUE(record.has_destination());
  EXPECT_THAT(record.destination(), Eq(Destination::EVENT_METRIC));
  ASSERT_TRUE(record.has_dm_token());
  EXPECT_THAT(record.dm_token(), StrEq(kTestDMToken));
  ASSERT_TRUE(record.has_source_info());
  EXPECT_THAT(record.source_info().source(), Eq(SourceInfo::ASH));
}

MetricData ParseMetricData(const Record& record) {
  MetricData metric_data;
  EXPECT_TRUE(metric_data.ParseFromString(record.data()));
  return metric_data;
}

void AssertSessionData(const MetricData& metric_data,
                       const std::string& session_id) {
  EXPECT_TRUE(metric_data.has_timestamp_ms());
  ASSERT_TRUE(metric_data.has_telemetry_data());
  ASSERT_TRUE(metric_data.telemetry_data().has_class_tools_session_data());
  const auto& data = metric_data.telemetry_data().class_tools_session_data();
  EXPECT_THAT(data.session_id(), StrEq(session_id));
  EXPECT_THAT(data.session_start_time_ms(), Eq(StartTimeSeconds() * 1000));
  EXPECT_THAT(data.scheduled_duration_ms(), Eq(kDurationSeconds * 1000));
}

// Returns true if the record includes the specified metric event type. False
// otherwise.
bool IsMetricEventOfType(MetricEventType metric_event_type,
                         const Record& record) {
  MetricData record_data;
  return record_data.ParseFromString(record.data()) &&
         record_data.has_event_data() &&
         (record_data.event_data().type() == metric_event_type);
}

// Returns true if the record is a Class Tools session event.
bool IsClassToolsSessionEvent(const Record& record) {
  return IsMetricEventOfType(MetricEventType::CLASS_TOOLS_SESSION_STARTED,
                             record) ||
         IsMetricEventOfType(MetricEventType::CLASS_TOOLS_SESSION_ENDED,
                             record);
}

class ClassToolsSessionEventsObserverBrowserTest
    : public ::policy::DevicePolicyCrosBrowserTest {
 protected:
  ClassToolsSessionEventsObserverBrowserTest() {
    // Make the test user a Class Tools student.
    scoped_feature_list_.InitWithFeatures(
        {::ash::features::kBoca, ::ash::features::kBocaConsumer}, {});
    crypto_home_mixin_.MarkUserAsExisting(affiliation_mixin_.account_id());
    crypto_home_mixin_.ApplyAuthConfig(
        affiliation_mixin_.account_id(),
        ash::test::UserAuthConfig::Create(ash::test::kDefaultAuthSetup));
    ::policy::SetDMTokenForTesting(
        ::policy::DMToken::CreateValidToken(kTestDMToken));
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    ::policy::AffiliationTestHelper::AppendCommandLineSwitchesForLoginManager(
        command_line);
    ::policy::DevicePolicyCrosBrowserTest::SetUpCommandLine(command_line);
  }

  void SetReportingEnabled(bool enabled) {
    profile()->GetPrefs()->SetBoolean(
        ::ash::reporting::kReportClassToolsSessions, enabled);
  }

  // The teacher starts the session with `session_id`.
  void StartSession(const std::string& session_id) {
    SetCurrentSession(session_id, ::boca::Session::ACTIVE);
  }

  // The teacher ends the session with `session_id`.
  void EndSession(const std::string& session_id) {
    SetCurrentSession(session_id, ::boca::Session::PAST);
  }

  Profile* profile() {
    return Profile::FromBrowserContext(
        ::ash::BrowserContextHelper::Get()->GetBrowserContextByAccountId(
            affiliation_mixin_.account_id()));
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  ::policy::DevicePolicyCrosTestHelper test_helper_;
  ::policy::AffiliationMixin affiliation_mixin_{&mixin_host_, &test_helper_};
  ::ash::CryptohomeMixin crypto_home_mixin_{&mixin_host_};

 private:
  void SetCurrentSession(const std::string& session_id,
                         ::boca::Session::SessionState state) {
    auto session = std::make_unique<::boca::Session>();
    session->set_session_id(session_id);
    session->set_session_state(state);
    session->mutable_start_time()->set_seconds(StartTimeSeconds());
    session->mutable_duration()->set_seconds(kDurationSeconds);
    ::ash::BocaManagerFactory::GetForProfile(profile())
        ->GetBocaSessionManager()
        ->UpdateCurrentSession(std::move(session), /*dispatch_event=*/true);
  }
};

IN_PROC_BROWSER_TEST_F(ClassToolsSessionEventsObserverBrowserTest,
                       PRE_ReportSessionStartedAndEnded) {
  ::policy::AffiliationTestHelper::PreLoginUser(
      affiliation_mixin_.account_id());
}

IN_PROC_BROWSER_TEST_F(ClassToolsSessionEventsObserverBrowserTest,
                       ReportSessionStartedAndEnded) {
  ::policy::AffiliationTestHelper::LoginUser(affiliation_mixin_.account_id());
  SetReportingEnabled(true);

  {
    ::chromeos::MissiveClientTestObserver missive_observer(base::BindRepeating(
        &IsMetricEventOfType, MetricEventType::CLASS_TOOLS_SESSION_STARTED));
    StartSession(kSessionId);

    const auto [priority, record] = missive_observer.GetNextEnqueuedRecord();
    AssertRecordData(priority, record);
    AssertSessionData(ParseMetricData(record), kSessionId);
  }

  {
    ::chromeos::MissiveClientTestObserver missive_observer(base::BindRepeating(
        &IsMetricEventOfType, MetricEventType::CLASS_TOOLS_SESSION_ENDED));
    EndSession(kSessionId);

    const auto [priority, record] = missive_observer.GetNextEnqueuedRecord();
    AssertRecordData(priority, record);
    const MetricData metric_data = ParseMetricData(record);
    AssertSessionData(metric_data, kSessionId);
    EXPECT_THAT(
        metric_data.telemetry_data().class_tools_session_data().end_reason(),
        Eq(ClassToolsSessionData::END_REASON_SESSION_ENDED));
  }
}

IN_PROC_BROWSER_TEST_F(ClassToolsSessionEventsObserverBrowserTest,
                       PRE_ReportActiveSessionWhenReportingIsEnabled) {
  ::policy::AffiliationTestHelper::PreLoginUser(
      affiliation_mixin_.account_id());
}

IN_PROC_BROWSER_TEST_F(ClassToolsSessionEventsObserverBrowserTest,
                       ReportActiveSessionWhenReportingIsEnabled) {
  ::policy::AffiliationTestHelper::LoginUser(affiliation_mixin_.account_id());
  // The session starts while reporting is off.
  StartSession(kSessionId);

  ::chromeos::MissiveClientTestObserver missive_observer(base::BindRepeating(
      &IsMetricEventOfType, MetricEventType::CLASS_TOOLS_SESSION_STARTED));
  SetReportingEnabled(true);

  const auto [priority, record] = missive_observer.GetNextEnqueuedRecord();
  AssertRecordData(priority, record);
  AssertSessionData(ParseMetricData(record), kSessionId);
}

IN_PROC_BROWSER_TEST_F(ClassToolsSessionEventsObserverBrowserTest,
                       PRE_DoesNotReportWhenDisabled) {
  ::policy::AffiliationTestHelper::PreLoginUser(
      affiliation_mixin_.account_id());
}

IN_PROC_BROWSER_TEST_F(ClassToolsSessionEventsObserverBrowserTest,
                       DoesNotReportWhenDisabled) {
  ::policy::AffiliationTestHelper::LoginUser(affiliation_mixin_.account_id());
  ::chromeos::MissiveClientTestObserver missive_observer(
      base::BindRepeating(&IsClassToolsSessionEvent));

  // Reporting is off by default, so this session is not reported.
  StartSession(kSessionId);
  EndSession(kSessionId);
  ::content::RunAllTasksUntilIdle();
  EXPECT_FALSE(missive_observer.HasNewEnqueuedRecord());

  // Turning reporting on reports only the next session.
  SetReportingEnabled(true);
  StartSession(kOtherSessionId);

  const auto [priority, record] = missive_observer.GetNextEnqueuedRecord();
  const MetricData metric_data = ParseMetricData(record);
  EXPECT_THAT(metric_data.event_data().type(),
              Eq(MetricEventType::CLASS_TOOLS_SESSION_STARTED));
  AssertSessionData(metric_data, kOtherSessionId);
  ::content::RunAllTasksUntilIdle();
  EXPECT_FALSE(missive_observer.HasNewEnqueuedRecord());
}

IN_PROC_BROWSER_TEST_F(ClassToolsSessionEventsObserverBrowserTest,
                       PRE_ReportSessionEndedOnSignOut) {
  ::policy::AffiliationTestHelper::PreLoginUser(
      affiliation_mixin_.account_id());
}

IN_PROC_BROWSER_TEST_F(ClassToolsSessionEventsObserverBrowserTest,
                       ReportSessionEndedOnSignOut) {
  ::policy::AffiliationTestHelper::LoginUser(affiliation_mixin_.account_id());
  SetReportingEnabled(true);
  {
    ::chromeos::MissiveClientTestObserver missive_observer(base::BindRepeating(
        &IsMetricEventOfType, MetricEventType::CLASS_TOOLS_SESSION_STARTED));
    StartSession(kSessionId);
    missive_observer.GetNextEnqueuedRecord();
  }

  ::chromeos::MissiveClientTestObserver missive_observer(base::BindRepeating(
      &IsMetricEventOfType, MetricEventType::CLASS_TOOLS_SESSION_ENDED));
  ::ash::SessionTerminationManager::Get()->StopSession(
      ::login_manager::SessionStopReason::USER_REQUESTS_SIGNOUT);

  const auto [priority, record] = missive_observer.GetNextEnqueuedRecord();
  AssertRecordData(priority, record);
  const MetricData metric_data = ParseMetricData(record);
  AssertSessionData(metric_data, kSessionId);
  EXPECT_THAT(
      metric_data.telemetry_data().class_tools_session_data().end_reason(),
      Eq(ClassToolsSessionData::END_REASON_USER_SIGNED_OUT));
}

}  // namespace
}  // namespace reporting
