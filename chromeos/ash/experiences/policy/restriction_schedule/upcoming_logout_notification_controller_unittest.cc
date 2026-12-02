// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/experiences/policy/restriction_schedule/upcoming_logout_notification_controller.h"

#include <memory>
#include <string_view>

#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chromeos/ash/components/login/login_state/login_state.h"
#include "chromeos/ash/components/policy/restriction_schedule/device_restriction_schedule_controller.h"
#include "chromeos/ash/components/policy/restriction_schedule/device_restriction_schedule_notification_constants.h"
#include "chromeos/ash/components/policy/weekly_time/test_support.h"
#include "chromeos/ash/components/policy/weekly_time/weekly_time_checked.h"
#include "chromeos/ash/components/policy/weekly_time/weekly_time_interval_checked.h"
#include "chromeos/constants/pref_names.h"
#include "components/account_id/account_id.h"
#include "components/prefs/testing_pref_service.h"
#include "components/session_manager/test/user_session_test_environment.h"
#include "components/user_manager/user_manager.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/message_center/fake_message_center.h"

namespace policy::restriction_schedule {

namespace {

// Empty list.
constexpr std::string_view kPolicyJsonEmpty = "[]";

// Sample policy value. Times are 12:00, 21:00, 18:00, 06:00.
constexpr std::string_view kPolicyJson = R"([
  {
    "start": {
        "day_of_week": "WEDNESDAY",
        "milliseconds_since_midnight": 43200000
    },
    "end": {
        "day_of_week": "WEDNESDAY",
        "milliseconds_since_midnight": 75600000
    }
  },
  {
    "start": {
        "day_of_week": "FRIDAY",
        "milliseconds_since_midnight": 64800000
    },
    "end": {
        "day_of_week": "MONDAY",
        "milliseconds_since_midnight": 21600000
    }
  }
])";

constexpr char kUserEmail[] = "user@example.com";
constexpr char kGaiaId[] = "123456";

using Day = WeeklyTimeChecked::Day;

}  // namespace

class UpcomingLogoutNotificationControllerTest : public testing::Test {
 public:
  void SetUp() override {
    DeviceRestrictionScheduleController::RegisterLocalStatePrefs(
        local_state_.registry());
    ash::test::UserSessionTestEnvironment::RegisterLocalStatePrefs(
        local_state_.registry());

    // Needed for UpcomingLogoutNotificationController.
    ash::LoginState::Initialize();
    user_session_test_environment_ =
        std::make_unique<ash::test::UserSessionTestEnvironment>(&local_state_);
    ash::LoginState::Get()->OnUserManagerCreated(
        user_manager::UserManager::Get());
    ASSERT_TRUE(
        user_session_test_environment_->AddRegularUser(test_account_id_));

    controller_ = DeviceRestrictionScheduleController::Create(local_state_);
    notification_controller_ =
        std::make_unique<UpcomingLogoutNotificationController>(
            &message_center_, controller_.get());
  }

  void TearDown() override {
    notification_controller_.reset();
    controller_.reset();
    ash::LoginState::Get()->OnUserManagerWillBeDestroyed(
        user_manager::UserManager::Get());
    user_session_test_environment_.reset();
    ash::LoginState::Shutdown();
  }

  void UpdatePolicyPref(std::string_view policy_json) {
    local_state_.SetList(chromeos::prefs::kDeviceRestrictionSchedule,
                         weekly_time::BuildList(policy_json));
  }

  void AdvanceTime(base::TimeDelta delta) {
    task_environment_.FastForwardBy(delta);
  }

  void SetTime(Day day, int hours, int minutes) {
    const WeeklyTimeChecked target_time(
        day, (base::Hours(hours) + base::Minutes(minutes)).InMilliseconds());
    const WeeklyTimeChecked current_time =
        WeeklyTimeChecked::FromTimeAsLocalTime(base::Time::Now());
    AdvanceTime(
        WeeklyTimeIntervalChecked(current_time, target_time).Duration());
  }

 protected:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  const AccountId test_account_id_ =
      AccountId::FromUserEmailGaiaId(kUserEmail, GaiaId(kGaiaId));
  TestingPrefServiceSimple local_state_;
  message_center::FakeMessageCenter message_center_;
  std::unique_ptr<ash::test::UserSessionTestEnvironment>
      user_session_test_environment_;
  std::unique_ptr<DeviceRestrictionScheduleController> controller_;
  std::unique_ptr<UpcomingLogoutNotificationController>
      notification_controller_;
};

// Verify that upcoming logout notification is shown immediately if there's
// less than 30 minutes until restricted schedule begins and a user session is
// active.
TEST_F(UpcomingLogoutNotificationControllerTest,
       ShowUpcomingLogoutNotification_CalledImmediately) {
  // Set time 20 minutes before restricted schedule.
  SetTime(Day::kWednesday, 11, 40);
  user_session_test_environment_->LogIn(test_account_id_);

  UpdatePolicyPref(kPolicyJson);
  AdvanceTime(base::TimeDelta());

  EXPECT_TRUE(message_center_.FindVisibleNotificationById(
      kDeviceRestrictionScheduleUpcomingLogoutNotificationId));
}

// Verify that upcoming logout notification isn't shown if a user session
// isn't in progress.
TEST_F(UpcomingLogoutNotificationControllerTest,
       ShowUpcomingLogoutNotification_NotCalled) {
  // Set time 20 minutes before restricted schedule.
  SetTime(Day::kWednesday, 11, 40);

  UpdatePolicyPref(kPolicyJson);
  AdvanceTime(base::TimeDelta());

  EXPECT_FALSE(message_center_.FindVisibleNotificationById(
      kDeviceRestrictionScheduleUpcomingLogoutNotificationId));
}

// Verify that upcoming logout notification is shown after login if there's
// less than 30 minutes until restricted schedule begins.
TEST_F(UpcomingLogoutNotificationControllerTest,
       ShowUpcomingLogoutNotification_CalledAfterLogin) {
  // Set time 20 minutes before restricted schedule.
  SetTime(Day::kWednesday, 11, 40);

  // Not logged in, notification doesn't show.
  UpdatePolicyPref(kPolicyJson);
  AdvanceTime(base::TimeDelta());
  EXPECT_FALSE(message_center_.FindVisibleNotificationById(
      kDeviceRestrictionScheduleUpcomingLogoutNotificationId));

  // Perform login; notification shows.
  user_session_test_environment_->LogIn(test_account_id_);
  AdvanceTime(base::TimeDelta());
  EXPECT_TRUE(message_center_.FindVisibleNotificationById(
      kDeviceRestrictionScheduleUpcomingLogoutNotificationId));
}

// Verify that no upcoming-logout notification is shown when the policy is not
// set and a login event happens.
TEST_F(UpcomingLogoutNotificationControllerTest,
       LoginEventDoesntTriggerNotification) {
  UpdatePolicyPref(kPolicyJsonEmpty);

  user_session_test_environment_->LogIn(test_account_id_);
  AdvanceTime(base::TimeDelta());

  EXPECT_FALSE(message_center_.FindVisibleNotificationById(
      kDeviceRestrictionScheduleUpcomingLogoutNotificationId));
}

}  // namespace policy::restriction_schedule
