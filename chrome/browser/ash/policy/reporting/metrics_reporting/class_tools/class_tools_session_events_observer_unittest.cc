// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/policy/reporting/metrics_reporting/class_tools/class_tools_session_events_observer.h"

#include <cstdint>
#include <memory>
#include <string>
#include <utility>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "chromeos/ash/components/boca/boca_session_manager.h"
#include "chromeos/ash/components/boca/proto/roster.pb.h"
#include "chromeos/ash/components/boca/proto/session.pb.h"
#include "components/account_id/account_id.h"
#include "components/prefs/testing_pref_service.h"
#include "components/reporting/proto/synced/metric_data.pb.h"
#include "components/session_manager/test/user_session_test_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using ::testing::Eq;
using ::testing::NiceMock;
using ::testing::Return;

namespace reporting {
namespace {

constexpr char kTestEmail[] = "student@test.com";
constexpr char kSessionId[] = "session-id";
constexpr char kOtherSessionId[] = "other-session-id";
constexpr int64_t kStartTimeSeconds = 1700000000;
constexpr int32_t kStartTimeNanos = 250000000;
constexpr int64_t kDurationSeconds = 45 * 60;

class MockBocaSessionManager : public ::ash::boca::BocaSessionManager {
 public:
  MockBocaSessionManager()
      : BocaSessionManager(/*session_client_impl=*/nullptr,
                           /*pref_service=*/nullptr,
                           AccountId::FromUserEmail(kTestEmail),
                           /*identity_manager=*/nullptr,
                           /*is_producer=*/false) {}
  ~MockBocaSessionManager() override = default;

  MOCK_METHOD(::boca::Session*, GetCurrentSession, (), (override));
  MOCK_METHOD(const ::boca::Session*, GetPreviousSession, (), (override));

  // Notifies observers the way the real Boca session manager does once it has
  // updated its current session.
  void NotifySessionStarted(const std::string& session_id) {
    for (auto& observer : observers()) {
      observer.OnSessionStarted(session_id, ::boca::UserIdentity());
    }
  }

  void NotifySessionEnded(const std::string& session_id) {
    for (auto& observer : observers()) {
      observer.OnSessionEnded(session_id);
    }
  }
};

// Hands the observer a Boca session manager when the test decides it's ready.
class FakeDelegate : public ClassToolsSessionEventsObserver::Delegate {
 public:
  void GetBocaSessionManagerWhenReady(
      BocaSessionManagerCallback callback) override {
    ++get_boca_session_manager_calls_;
    pending_callback_ = std::move(callback);
  }

  void SetOnProfileWillBeDestroyedCallback(
      base::OnceClosure callback) override {
    on_profile_will_be_destroyed_ = std::move(callback);
  }

  void SetOnSignOutCallback(base::OnceClosure callback) override {
    on_sign_out_ = std::move(callback);
  }

  void MakeReady(::ash::boca::BocaSessionManager* boca_session_manager) {
    ASSERT_TRUE(pending_callback_);
    std::move(pending_callback_).Run(boca_session_manager);
  }

  void DestroyProfile() { std::move(on_profile_will_be_destroyed_).Run(); }

  void SignOut() { std::move(on_sign_out_).Run(); }

  int get_boca_session_manager_calls() const {
    return get_boca_session_manager_calls_;
  }

 private:
  BocaSessionManagerCallback pending_callback_;
  base::OnceClosure on_profile_will_be_destroyed_;
  base::OnceClosure on_sign_out_;
  int get_boca_session_manager_calls_ = 0;
};

::boca::Session CreateSession(const std::string& session_id,
                              ::boca::Session::SessionState state) {
  ::boca::Session session;
  session.set_session_id(session_id);
  session.set_session_state(state);
  session.mutable_start_time()->set_seconds(kStartTimeSeconds);
  session.mutable_start_time()->set_nanos(kStartTimeNanos);
  session.mutable_duration()->set_seconds(kDurationSeconds);
  return session;
}

class ClassToolsSessionEventsObserverTest : public ::testing::Test {
 protected:
  void SetUp() override {
    ::ash::test::UserSessionTestEnvironment::RegisterLocalStatePrefs(
        local_state_.registry());
    user_session_test_environment_ =
        std::make_unique<::ash::test::UserSessionTestEnvironment>(
            &local_state_);
    boca_session_manager_ =
        std::make_unique<NiceMock<MockBocaSessionManager>>();

    auto delegate = std::make_unique<FakeDelegate>();
    delegate_ = delegate.get();
    observer_ =
        ClassToolsSessionEventsObserver::CreateForTesting(std::move(delegate));
    observer_->SetOnEventObservedCallback(future_.GetRepeatingCallback());
  }

  void TearDown() override {
    delegate_ = nullptr;
    observer_.reset();
    boca_session_manager_.reset();
    user_session_test_environment_.reset();
  }

  void EnableReportingAndMakeReady() {
    observer_->SetReportingEnabled(true);
    delegate_->MakeReady(boca_session_manager_.get());
  }

  static void ExpectSessionEvent(
      const MetricData& metric_data,
      MetricEventType expected_type,
      const std::string& expected_session_id,
      ClassToolsSessionData::EndReason expected_end_reason =
          ClassToolsSessionData::END_REASON_UNSPECIFIED) {
    EXPECT_THAT(metric_data.event_data().type(), Eq(expected_type));
    ASSERT_TRUE(metric_data.has_telemetry_data());
    ASSERT_TRUE(metric_data.telemetry_data().has_class_tools_session_data());
    const auto& data = metric_data.telemetry_data().class_tools_session_data();
    EXPECT_THAT(data.session_id(), Eq(expected_session_id));
    EXPECT_THAT(data.session_start_time_ms(),
                Eq(kStartTimeSeconds * 1000 + kStartTimeNanos / 1000000));
    EXPECT_THAT(data.scheduled_duration_ms(), Eq(kDurationSeconds * 1000));
    EXPECT_THAT(data.has_end_reason(),
                Eq(expected_end_reason !=
                   ClassToolsSessionData::END_REASON_UNSPECIFIED));
    EXPECT_THAT(data.end_reason(), Eq(expected_end_reason));
  }

  base::test::SingleThreadTaskEnvironment task_environment_;
  TestingPrefServiceSimple local_state_;
  std::unique_ptr<::ash::test::UserSessionTestEnvironment>
      user_session_test_environment_;
  std::unique_ptr<NiceMock<MockBocaSessionManager>> boca_session_manager_;
  raw_ptr<FakeDelegate> delegate_;
  std::unique_ptr<ClassToolsSessionEventsObserver> observer_;
  base::test::TestFuture<MetricData> future_;
};

TEST_F(ClassToolsSessionEventsObserverTest, DoesNotLookUpClassToolsByDefault) {
  EXPECT_THAT(delegate_->get_boca_session_manager_calls(), Eq(0));
}

TEST_F(ClassToolsSessionEventsObserverTest, ReportsSessionStarted) {
  EnableReportingAndMakeReady();
  ::boca::Session session = CreateSession(kSessionId, ::boca::Session::ACTIVE);
  ON_CALL(*boca_session_manager_, GetCurrentSession())
      .WillByDefault(Return(&session));

  boca_session_manager_->NotifySessionStarted(kSessionId);

  ExpectSessionEvent(future_.Take(),
                     MetricEventType::CLASS_TOOLS_SESSION_STARTED, kSessionId);
}

TEST_F(ClassToolsSessionEventsObserverTest, ReportsSessionEnded) {
  EnableReportingAndMakeReady();
  ::boca::Session session = CreateSession(kSessionId, ::boca::Session::PAST);
  ON_CALL(*boca_session_manager_, GetPreviousSession())
      .WillByDefault(Return(&session));

  boca_session_manager_->NotifySessionEnded(kSessionId);

  ExpectSessionEvent(future_.Take(), MetricEventType::CLASS_TOOLS_SESSION_ENDED,
                     kSessionId,
                     ClassToolsSessionData::END_REASON_SESSION_ENDED);
}

TEST_F(ClassToolsSessionEventsObserverTest,
       ReportsAlreadyActiveSessionWhenObservingStarts) {
  ::boca::Session session = CreateSession(kSessionId, ::boca::Session::ACTIVE);
  ON_CALL(*boca_session_manager_, GetCurrentSession())
      .WillByDefault(Return(&session));

  EnableReportingAndMakeReady();

  ExpectSessionEvent(future_.Take(),
                     MetricEventType::CLASS_TOOLS_SESSION_STARTED, kSessionId);
}

TEST_F(ClassToolsSessionEventsObserverTest,
       DoesNotReportInactiveSessionWhenObservingStarts) {
  ::boca::Session session =
      CreateSession(kSessionId, ::boca::Session::PLANNING);
  ON_CALL(*boca_session_manager_, GetCurrentSession())
      .WillByDefault(Return(&session));

  EnableReportingAndMakeReady();

  EXPECT_FALSE(future_.IsReady());
}

TEST_F(ClassToolsSessionEventsObserverTest,
       DoesNotReportStartedSessionThatIsNotCurrent) {
  EnableReportingAndMakeReady();
  ::boca::Session other_session =
      CreateSession(kOtherSessionId, ::boca::Session::ACTIVE);
  ON_CALL(*boca_session_manager_, GetCurrentSession())
      .WillByDefault(Return(&other_session));

  observer_->OnSessionStarted(kSessionId, ::boca::UserIdentity());

  EXPECT_FALSE(future_.IsReady());
}

TEST_F(ClassToolsSessionEventsObserverTest,
       DoesNotReportEndedSessionThatIsNotPrevious) {
  EnableReportingAndMakeReady();
  ::boca::Session other_session =
      CreateSession(kOtherSessionId, ::boca::Session::PAST);
  ON_CALL(*boca_session_manager_, GetPreviousSession())
      .WillByDefault(Return(&other_session));

  observer_->OnSessionEnded(kSessionId);

  EXPECT_FALSE(future_.IsReady());
}

TEST_F(ClassToolsSessionEventsObserverTest, StopsObservingWhenDisabled) {
  EnableReportingAndMakeReady();
  ::boca::Session session = CreateSession(kSessionId, ::boca::Session::ACTIVE);
  ON_CALL(*boca_session_manager_, GetCurrentSession())
      .WillByDefault(Return(&session));

  observer_->SetReportingEnabled(false);
  boca_session_manager_->NotifySessionStarted(kSessionId);

  EXPECT_FALSE(future_.IsReady());
}

TEST_F(ClassToolsSessionEventsObserverTest,
       ReenablingDuringActiveSessionReportsItOnce) {
  EnableReportingAndMakeReady();
  observer_->SetReportingEnabled(false);
  ::boca::Session session = CreateSession(kSessionId, ::boca::Session::ACTIVE);
  ON_CALL(*boca_session_manager_, GetCurrentSession())
      .WillByDefault(Return(&session));

  observer_->SetReportingEnabled(true);

  ExpectSessionEvent(future_.Take(),
                     MetricEventType::CLASS_TOOLS_SESSION_STARTED, kSessionId);
  // Class Tools is only looked up once.
  EXPECT_THAT(delegate_->get_boca_session_manager_calls(), Eq(1));
}

TEST_F(ClassToolsSessionEventsObserverTest,
       DoesNothingWhenClassToolsIsNotAvailable) {
  observer_->SetReportingEnabled(true);
  delegate_->MakeReady(nullptr);

  observer_->SetReportingEnabled(false);
  observer_->SetReportingEnabled(true);

  EXPECT_FALSE(future_.IsReady());
}

TEST_F(ClassToolsSessionEventsObserverTest,
       DoesNotObserveWhenDisabledBeforeClassToolsIsReady) {
  ::boca::Session session = CreateSession(kSessionId, ::boca::Session::ACTIVE);
  ON_CALL(*boca_session_manager_, GetCurrentSession())
      .WillByDefault(Return(&session));
  observer_->SetReportingEnabled(true);
  observer_->SetReportingEnabled(false);

  delegate_->MakeReady(boca_session_manager_.get());
  boca_session_manager_->NotifySessionStarted(kSessionId);

  EXPECT_FALSE(future_.IsReady());
}

TEST_F(ClassToolsSessionEventsObserverTest,
       StopsObservingWhenProfileWillBeDestroyed) {
  EnableReportingAndMakeReady();
  ::boca::Session session = CreateSession(kSessionId, ::boca::Session::ACTIVE);
  ON_CALL(*boca_session_manager_, GetCurrentSession())
      .WillByDefault(Return(&session));

  delegate_->DestroyProfile();
  boca_session_manager_->NotifySessionStarted(kSessionId);

  EXPECT_FALSE(future_.IsReady());
}

TEST_F(ClassToolsSessionEventsObserverTest,
       ReportsActiveSessionEndedOnSignOut) {
  EnableReportingAndMakeReady();
  ::boca::Session session = CreateSession(kSessionId, ::boca::Session::ACTIVE);
  ON_CALL(*boca_session_manager_, GetCurrentSession())
      .WillByDefault(Return(&session));
  boca_session_manager_->NotifySessionStarted(kSessionId);
  ExpectSessionEvent(future_.Take(),
                     MetricEventType::CLASS_TOOLS_SESSION_STARTED, kSessionId);

  delegate_->SignOut();

  ExpectSessionEvent(future_.Take(), MetricEventType::CLASS_TOOLS_SESSION_ENDED,
                     kSessionId,
                     ClassToolsSessionData::END_REASON_USER_SIGNED_OUT);
  // Nothing is reported after sign-out.
  boca_session_manager_->NotifySessionEnded(kSessionId);
  EXPECT_FALSE(future_.IsReady());
}

TEST_F(ClassToolsSessionEventsObserverTest,
       DoesNotReportOnSignOutWithoutActiveSession) {
  EnableReportingAndMakeReady();

  delegate_->SignOut();

  EXPECT_FALSE(future_.IsReady());
}

TEST_F(ClassToolsSessionEventsObserverTest,
       DoesNotReportOnSignOutWhenDisabled) {
  EnableReportingAndMakeReady();
  observer_->SetReportingEnabled(false);
  ::boca::Session session = CreateSession(kSessionId, ::boca::Session::ACTIVE);
  ON_CALL(*boca_session_manager_, GetCurrentSession())
      .WillByDefault(Return(&session));

  delegate_->SignOut();

  EXPECT_FALSE(future_.IsReady());
}

TEST_F(ClassToolsSessionEventsObserverTest,
       DoesNotLookUpClassToolsWhenEnabledAfterSignOut) {
  delegate_->SignOut();

  observer_->SetReportingEnabled(true);

  EXPECT_THAT(delegate_->get_boca_session_manager_calls(), Eq(0));
}

TEST_F(ClassToolsSessionEventsObserverTest,
       DoesNotReportWhenReadyAfterSignOut) {
  observer_->SetReportingEnabled(true);
  ::boca::Session session = CreateSession(kSessionId, ::boca::Session::ACTIVE);
  ON_CALL(*boca_session_manager_, GetCurrentSession())
      .WillByDefault(Return(&session));

  delegate_->SignOut();
  delegate_->MakeReady(boca_session_manager_.get());
  boca_session_manager_->NotifySessionStarted(kSessionId);

  EXPECT_FALSE(future_.IsReady());
}

}  // namespace
}  // namespace reporting
