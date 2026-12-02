// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/experiences/policy/restriction_schedule/post_logout_notification_controller.h"

#include <memory>
#include <string_view>

#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chromeos/ash/components/install_attributes/stub_install_attributes.h"
#include "chromeos/ash/components/policy/restriction_schedule/device_restriction_schedule_controller.h"
#include "chromeos/ash/components/policy/restriction_schedule/device_restriction_schedule_notification_constants.h"
#include "chromeos/ash/components/policy/weekly_time/test_support.h"
#include "chromeos/ash/components/policy/weekly_time/weekly_time_checked.h"
#include "chromeos/ash/components/policy/weekly_time/weekly_time_interval_checked.h"
#include "chromeos/constants/pref_names.h"
#include "components/account_id/account_id.h"
#include "components/prefs/testing_pref_service.h"
#include "components/session_manager/core/session_manager.h"
#include "components/session_manager/test/user_session_test_environment.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/message_center/fake_message_center.h"

namespace policy::restriction_schedule {

namespace {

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

constexpr char kDomain[] = "example.com";
constexpr char kDeviceId[] = "device_id";
constexpr char kUserEmail[] = "user@example.com";
constexpr char kGaiaId[] = "123456";

using Day = WeeklyTimeChecked::Day;

}  // namespace

class PostLogoutNotificationControllerTest : public testing::Test {
 public:
  void SetUp() override {
    DeviceRestrictionScheduleController::RegisterLocalStatePrefs(
        local_state_.registry());
    PostLogoutNotificationController::RegisterLocalStatePrefs(
        local_state_.registry());
    ash::test::UserSessionTestEnvironment::RegisterLocalStatePrefs(
        local_state_.registry());

    user_session_test_environment_ =
        std::make_unique<ash::test::UserSessionTestEnvironment>(&local_state_);
    ASSERT_TRUE(
        user_session_test_environment_->AddRegularUser(test_account_id_));

    controller_ =
        std::make_unique<DeviceRestrictionScheduleController>(&local_state_);
  }

  void TearDown() override {
    notification_controller_.reset();
    controller_.reset();
    user_session_test_environment_.reset();
  }

  void CreateNotificationController() {
    notification_controller_ =
        std::make_unique<PostLogoutNotificationController>(
            &local_state_, session_manager::SessionManager::Get(),
            &message_center_, controller_.get());
  }

  void UpdatePolicyPref(std::string_view policy_json) {
    local_state_.SetList(chromeos::prefs::kDeviceRestrictionSchedule,
                         weekly_time::BuildList(policy_json));
  }

  void SetTime(Day day, int hours, int minutes) {
    const WeeklyTimeChecked target_time(
        day, (base::Hours(hours) + base::Minutes(minutes)).InMilliseconds());
    const WeeklyTimeChecked current_time =
        WeeklyTimeChecked::FromTimeAsLocalTime(base::Time::Now());
    task_environment_.FastForwardBy(
        WeeklyTimeIntervalChecked(current_time, target_time).Duration());
  }

 protected:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  const AccountId test_account_id_ =
      AccountId::FromUserEmailGaiaId(kUserEmail, GaiaId(kGaiaId));
  ash::ScopedStubInstallAttributes scoped_stub_install_attributes_{
      ash::StubInstallAttributes::CreateCloudManaged(kDomain, kDeviceId)};
  TestingPrefServiceSimple local_state_;
  message_center::FakeMessageCenter message_center_;
  std::unique_ptr<ash::test::UserSessionTestEnvironment>
      user_session_test_environment_;
  std::unique_ptr<DeviceRestrictionScheduleController> controller_;
  std::unique_ptr<PostLogoutNotificationController> notification_controller_;
};

// Verify that entering restricted schedule inside a user session enables the
// `chromeos::prefs::kDeviceRestrictionScheduleShowPostLogoutNotification` pref.
TEST_F(PostLogoutNotificationControllerTest,
       ShowPostLogoutNotification_PrefIsSet) {
  CreateNotificationController();
  // Set time inside restricted schedule.
  SetTime(Day::kSunday, 0, 0);
  user_session_test_environment_->LogIn(test_account_id_);

  UpdatePolicyPref(kPolicyJson);

  EXPECT_TRUE(local_state_.GetBoolean(
      chromeos::prefs::kDeviceRestrictionScheduleShowPostLogoutNotification));
}

// Verify that entering restricted schedule outside a user session does not set
// the `chromeos::prefs::kDeviceRestrictionScheduleShowPostLogoutNotification`
// pref.
TEST_F(PostLogoutNotificationControllerTest,
       ShowPostLogoutNotification_PrefIsNotSet) {
  CreateNotificationController();
  // Set time inside restricted schedule.
  SetTime(Day::kSunday, 0, 0);

  UpdatePolicyPref(kPolicyJson);

  EXPECT_FALSE(local_state_.HasPrefPath(
      chromeos::prefs::kDeviceRestrictionScheduleShowPostLogoutNotification));
}

// Verify that the post-logout notification is shown during startup if the
// `chromeos::prefs::kDeviceRestrictionScheduleShowPostLogoutNotification` pref
// was set to true.
TEST_F(PostLogoutNotificationControllerTest, PrefTrue_Shown) {
  local_state_.SetBoolean(
      chromeos::prefs::kDeviceRestrictionScheduleShowPostLogoutNotification,
      true);

  // Creates the notification controller, which runs startup-time logic.
  CreateNotificationController();

  // Notification is shown and pref was reset.
  EXPECT_TRUE(message_center_.FindVisibleNotificationById(
      kDeviceRestrictionSchedulePostLogoutNotificationId));
  EXPECT_FALSE(local_state_.GetBoolean(
      chromeos::prefs::kDeviceRestrictionScheduleShowPostLogoutNotification));
}

// Verify that the post-logout notification is not shown during startup if the
// `chromeos::prefs::kDeviceRestrictionScheduleShowPostLogoutNotification` pref
// was set to false.
TEST_F(PostLogoutNotificationControllerTest, PrefFalse_NotShown) {
  local_state_.SetBoolean(
      chromeos::prefs::kDeviceRestrictionScheduleShowPostLogoutNotification,
      false);

  // Creates the notification controller, which runs startup-time logic.
  CreateNotificationController();

  // Notification is not shown.
  EXPECT_FALSE(message_center_.FindVisibleNotificationById(
      kDeviceRestrictionSchedulePostLogoutNotificationId));
  EXPECT_FALSE(local_state_.GetBoolean(
      chromeos::prefs::kDeviceRestrictionScheduleShowPostLogoutNotification));
}

// Verify that the post-logout notification is not shown during startup if the
// `chromeos::prefs::kDeviceRestrictionScheduleShowPostLogoutNotification` pref
// was not set.
TEST_F(PostLogoutNotificationControllerTest, PrefUnset_NotShown) {
  // Creates the notification controller, which runs startup-time logic.
  CreateNotificationController();

  // Notification is not shown and pref remains unset.
  EXPECT_FALSE(message_center_.FindVisibleNotificationById(
      kDeviceRestrictionSchedulePostLogoutNotificationId));
  EXPECT_FALSE(local_state_.HasPrefPath(
      chromeos::prefs::kDeviceRestrictionScheduleShowPostLogoutNotification));
}

}  // namespace policy::restriction_schedule
