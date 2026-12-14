// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/components/login/session/session_termination_manager.h"

#include "base/memory/raw_ptr.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chromeos/ash/components/dbus/session_manager/fake_session_manager_client.h"
#include "chromeos/ash/components/dbus/session_manager/session_manager_client.h"
#include "chromeos/ash/components/dbus/userdataauth/cryptohome_misc_client.h"
#include "chromeos/dbus/power/fake_power_manager_client.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/cros_system_api/dbus/power_manager/dbus-constants.h"

namespace ash {

namespace {

constexpr base::TimeDelta kRemotePowerwashDeferralTimeout = base::Seconds(15);

class TestSessionTerminationObserver
    : public SessionTerminationManager::Observer {
 public:
  void OnSessionWillBeTerminated() override {
    ++on_session_will_be_terminated_count_;
  }
  int on_session_will_be_terminated_count() const {
    return on_session_will_be_terminated_count_;
  }

 private:
  int on_session_will_be_terminated_count_ = 0;
};

}  // namespace

class SessionTerminationManagerTest : public testing::Test {
 public:
  SessionTerminationManagerTest() {
    chromeos::PowerManagerClient::InitializeFake();
    power_client_ = chromeos::FakePowerManagerClient::Get();
    CryptohomeMiscClient::InitializeFake();
    SessionManagerClient::InitializeFake();
  }

  SessionTerminationManagerTest(const SessionTerminationManagerTest&) = delete;
  SessionTerminationManagerTest& operator=(
      const SessionTerminationManagerTest&) = delete;

  ~SessionTerminationManagerTest() override {
    CryptohomeMiscClient::Shutdown();
    chromeos::PowerManagerClient::Shutdown();
    SessionManagerClient::Shutdown();
  }

 protected:
  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  raw_ptr<chromeos::FakePowerManagerClient, DanglingUntriaged> power_client_;
  SessionTerminationManager session_termination_manager_;
};

// The device is not locked to single user. Check that no reboot is triggered
// on sign out.
TEST_F(SessionTerminationManagerTest, NoRebootTest) {
  session_termination_manager_.StopSession(
      login_manager::SessionStopReason::OWNER_REQUIRED);
  EXPECT_EQ(0, power_client_->num_request_restart_calls());
}

// The device is locked to single user. Check that reboot is triggered on user
// sign out.
TEST_F(SessionTerminationManagerTest, RebootLockedToSingleUserTest) {
  session_termination_manager_.SetDeviceLockedToSingleUser();
  session_termination_manager_.StopSession(
      login_manager::SessionStopReason::REQUEST_FROM_SESSION_MANAGER);
  EXPECT_EQ(1, power_client_->num_request_restart_calls());
}

// The reboot command asked to reboot on sign out. Check that reboot is
// triggered on user sign out.
TEST_F(SessionTerminationManagerTest, RebootForRemoteCommandTest) {
  bool callback_called = false;
  session_termination_manager_.SetDeviceRebootOnSignoutForRemoteCommand(
      base::BindLambdaForTesting(
          [&callback_called]() { callback_called = true; }));
  session_termination_manager_.StopSession(
      login_manager::SessionStopReason::REQUEST_FROM_SESSION_MANAGER);
  EXPECT_TRUE(callback_called);
  EXPECT_EQ(1, power_client_->num_request_restart_calls());
}

TEST_F(SessionTerminationManagerTest, IsAppTerminatingTest) {
  class TestObserver : public SessionTerminationManager::Observer {
   public:
    explicit TestObserver(SessionTerminationManager* manager)
        : manager_(manager) {}
    ~TestObserver() override = default;

    void OnAppTerminating() override {
      was_terminating_in_observer_ = manager_->IsAppTerminating();
    }

    bool was_terminating_in_observer() const {
      return was_terminating_in_observer_;
    }

   private:
    raw_ptr<SessionTerminationManager> manager_;
    bool was_terminating_in_observer_ = false;
  };

  TestObserver observer(&session_termination_manager_);
  session_termination_manager_.AddObserver(&observer);

  EXPECT_FALSE(session_termination_manager_.IsAppTerminating());
  session_termination_manager_.GetClosureNotifyingAppTerminating().Run();
  EXPECT_TRUE(observer.was_terminating_in_observer());
  EXPECT_TRUE(session_termination_manager_.IsAppTerminating());

  session_termination_manager_.RemoveObserver(&observer);
}

TEST_F(SessionTerminationManagerTest, StopSessionSetsIsSessionStoppingTest) {
  bool stop_session_called = false;
  FakeSessionManagerClient::Get()->set_stop_session_callback(
      base::BindLambdaForTesting(
          [&stop_session_called]() { stop_session_called = true; }));

  EXPECT_FALSE(session_termination_manager_.IsSessionStopping());
  session_termination_manager_.StopSession(
      login_manager::SessionStopReason::REQUEST_FROM_SESSION_MANAGER);
  EXPECT_TRUE(session_termination_manager_.IsSessionStopping());
  EXPECT_TRUE(stop_session_called);
}

TEST_F(SessionTerminationManagerTest,
       DefersStopSessionForPendingRemotePowerwashTest) {
  TestSessionTerminationObserver observer;
  session_termination_manager_.AddObserver(&observer);

  bool stop_session_called = false;
  FakeSessionManagerClient::Get()->set_stop_session_callback(
      base::BindLambdaForTesting(
          [&stop_session_called]() { stop_session_called = true; }));

  session_termination_manager_.SetDevicePowerwashPendingForRemoteCommand(
      kRemotePowerwashDeferralTimeout);
  session_termination_manager_.StopSession(
      login_manager::SessionStopReason::REQUEST_FROM_SESSION_MANAGER);

  EXPECT_FALSE(session_termination_manager_.IsSessionStopping());
  EXPECT_EQ(0, observer.on_session_will_be_terminated_count());
  EXPECT_FALSE(stop_session_called);
  EXPECT_EQ(0, power_client_->num_request_restart_calls());

  session_termination_manager_.RemoveObserver(&observer);
}

TEST_F(SessionTerminationManagerTest,
       PendingRemotePowerwashPreemptsRebootOnSignoutTest) {
  bool reboot_callback_called = false;
  bool stop_session_called = false;
  FakeSessionManagerClient::Get()->set_stop_session_callback(
      base::BindLambdaForTesting(
          [&stop_session_called]() { stop_session_called = true; }));

  session_termination_manager_.SetDeviceLockedToSingleUser();
  session_termination_manager_.SetDeviceRebootOnSignoutForRemoteCommand(
      base::BindLambdaForTesting(
          [&reboot_callback_called]() { reboot_callback_called = true; }));
  session_termination_manager_.SetDevicePowerwashPendingForRemoteCommand(
      kRemotePowerwashDeferralTimeout);

  session_termination_manager_.StopSession(
      login_manager::SessionStopReason::REQUEST_FROM_SESSION_MANAGER);

  EXPECT_FALSE(session_termination_manager_.IsSessionStopping());
  EXPECT_FALSE(reboot_callback_called);
  EXPECT_FALSE(stop_session_called);
  EXPECT_EQ(0, power_client_->num_request_restart_calls());
}

TEST_F(SessionTerminationManagerTest,
       ResumesDeferredStopSessionAfterPowerwashTimeoutTest) {
  TestSessionTerminationObserver observer;
  session_termination_manager_.AddObserver(&observer);

  bool stop_session_called = false;
  FakeSessionManagerClient::Get()->set_stop_session_callback(
      base::BindLambdaForTesting(
          [&stop_session_called]() { stop_session_called = true; }));

  session_termination_manager_.SetDevicePowerwashPendingForRemoteCommand(
      kRemotePowerwashDeferralTimeout);
  session_termination_manager_.StopSession(
      login_manager::SessionStopReason::REQUEST_FROM_SESSION_MANAGER);
  session_termination_manager_.StopSession(
      login_manager::SessionStopReason::OWNER_REQUIRED);

  task_environment_.FastForwardBy(kRemotePowerwashDeferralTimeout -
                                  base::Seconds(1));
  EXPECT_FALSE(session_termination_manager_.IsSessionStopping());
  EXPECT_EQ(0, observer.on_session_will_be_terminated_count());
  EXPECT_FALSE(stop_session_called);

  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_TRUE(session_termination_manager_.IsSessionStopping());
  EXPECT_EQ(1, observer.on_session_will_be_terminated_count());
  EXPECT_TRUE(stop_session_called);

  session_termination_manager_.RemoveObserver(&observer);
}

TEST_F(SessionTerminationManagerTest,
       ResumesDeferredRebootAfterPowerwashTimeoutTest) {
  bool reboot_callback_called = false;
  session_termination_manager_.SetDeviceRebootOnSignoutForRemoteCommand(
      base::BindLambdaForTesting(
          [&reboot_callback_called]() { reboot_callback_called = true; }));
  session_termination_manager_.SetDevicePowerwashPendingForRemoteCommand(
      kRemotePowerwashDeferralTimeout);

  session_termination_manager_.StopSession(
      login_manager::SessionStopReason::REQUEST_FROM_SESSION_MANAGER);
  EXPECT_FALSE(reboot_callback_called);
  EXPECT_EQ(0, power_client_->num_request_restart_calls());

  task_environment_.FastForwardBy(kRemotePowerwashDeferralTimeout);
  EXPECT_TRUE(session_termination_manager_.IsSessionStopping());
  EXPECT_TRUE(reboot_callback_called);
  EXPECT_EQ(1, power_client_->num_request_restart_calls());
}

TEST_F(SessionTerminationManagerTest,
       AllowsStopSessionAfterPowerwashTimeoutWithNoDeferredStopTest) {
  bool stop_session_called = false;
  FakeSessionManagerClient::Get()->set_stop_session_callback(
      base::BindLambdaForTesting(
          [&stop_session_called]() { stop_session_called = true; }));

  session_termination_manager_.SetDevicePowerwashPendingForRemoteCommand(
      kRemotePowerwashDeferralTimeout);
  task_environment_.FastForwardBy(kRemotePowerwashDeferralTimeout);
  EXPECT_FALSE(session_termination_manager_.IsSessionStopping());
  EXPECT_FALSE(stop_session_called);

  session_termination_manager_.StopSession(
      login_manager::SessionStopReason::REQUEST_FROM_SESSION_MANAGER);
  EXPECT_TRUE(session_termination_manager_.IsSessionStopping());
  EXPECT_TRUE(stop_session_called);
}

TEST_F(SessionTerminationManagerTest, RebootSetsIsSessionStoppingTest) {
  EXPECT_FALSE(session_termination_manager_.IsSessionStopping());
  session_termination_manager_.Reboot(power_manager::REQUEST_RESTART_OTHER,
                                      "test reboot");
  EXPECT_TRUE(session_termination_manager_.IsSessionStopping());
  EXPECT_EQ(1, power_client_->num_request_restart_calls());
}

TEST_F(SessionTerminationManagerTest,
       DefersAndResumesDirectRebootForPendingRemotePowerwashTest) {
  session_termination_manager_.SetDevicePowerwashPendingForRemoteCommand(
      kRemotePowerwashDeferralTimeout);
  session_termination_manager_.Reboot(power_manager::REQUEST_RESTART_OTHER,
                                      "automatic reboot manager");
  session_termination_manager_.Reboot(power_manager::REQUEST_RESTART_OTHER,
                                      "second reboot");

  task_environment_.FastForwardBy(kRemotePowerwashDeferralTimeout -
                                  base::Seconds(1));
  EXPECT_FALSE(session_termination_manager_.IsSessionStopping());
  EXPECT_EQ(0, power_client_->num_request_restart_calls());

  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_TRUE(session_termination_manager_.IsSessionStopping());
  EXPECT_EQ(1, power_client_->num_request_restart_calls());
}

TEST_F(SessionTerminationManagerTest,
       DeferredRebootTakesPrecedenceOverDeferredStopSessionTest) {
  bool stop_session_called = false;
  FakeSessionManagerClient::Get()->set_stop_session_callback(
      base::BindLambdaForTesting(
          [&stop_session_called]() { stop_session_called = true; }));

  session_termination_manager_.SetDevicePowerwashPendingForRemoteCommand(
      kRemotePowerwashDeferralTimeout);
  // Simulate AttemptUserExit() where AutomaticRebootManager calls Reboot()
  // during OnAppTerminating() before StopSession() runs.
  session_termination_manager_.Reboot(power_manager::REQUEST_RESTART_OTHER,
                                      "automatic reboot manager");
  session_termination_manager_.StopSession(
      login_manager::SessionStopReason::REQUEST_FROM_SESSION_MANAGER);

  EXPECT_FALSE(session_termination_manager_.IsSessionStopping());
  EXPECT_FALSE(stop_session_called);
  EXPECT_EQ(0, power_client_->num_request_restart_calls());

  task_environment_.FastForwardBy(kRemotePowerwashDeferralTimeout);
  EXPECT_TRUE(session_termination_manager_.IsSessionStopping());
  EXPECT_FALSE(stop_session_called);
  EXPECT_EQ(1, power_client_->num_request_restart_calls());
}

}  // namespace ash
