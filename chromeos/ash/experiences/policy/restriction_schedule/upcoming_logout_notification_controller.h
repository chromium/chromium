// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROMEOS_ASH_EXPERIENCES_POLICY_RESTRICTION_SCHEDULE_UPCOMING_LOGOUT_NOTIFICATION_CONTROLLER_H_
#define CHROMEOS_ASH_EXPERIENCES_POLICY_RESTRICTION_SCHEDULE_UPCOMING_LOGOUT_NOTIFICATION_CONTROLLER_H_

#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/timer/wall_clock_timer.h"
#include "chromeos/ash/components/login/login_state/login_state.h"
#include "chromeos/ash/components/policy/restriction_schedule/device_restriction_schedule_controller.h"

namespace message_center {
class MessageCenter;
}  // namespace message_center

namespace policy::restriction_schedule {

// Shows upcoming-logout system notifications for the device restriction
// schedule policy.
// TODO(crbug.com/587664639): Migrate from `ash::LoginState` and
// `user_manager::UserManager` to `session_manager::SessionManager`.
class UpcomingLogoutNotificationController
    : public DeviceRestrictionScheduleController::Observer,
      public ash::LoginState::Observer {
 public:
  // `message_center` and `device_restriction_schedule_controller` must not
  // be null and must outlive `this`.
  UpcomingLogoutNotificationController(
      message_center::MessageCenter* message_center,
      DeviceRestrictionScheduleController*
          device_restriction_schedule_controller);
  UpcomingLogoutNotificationController(
      const UpcomingLogoutNotificationController&) = delete;
  UpcomingLogoutNotificationController& operator=(
      const UpcomingLogoutNotificationController&) = delete;
  ~UpcomingLogoutNotificationController() override;

 private:
  // DeviceRestrictionScheduleController::Observer:
  void OnRestrictionScheduleStateChanged(bool enabled) override;

  // ash::LoginState::Observer:
  void LoggedInStateChanged() override;

  void Update();
  void StartNotificationTimer(base::Time logout_time);
  void MaybeShowUpcomingLogoutNotification(base::Time logout_time);

  const raw_ref<message_center::MessageCenter> message_center_;
  base::ScopedObservation<DeviceRestrictionScheduleController,
                          DeviceRestrictionScheduleController::Observer>
      device_restriction_schedule_controller_observation_{this};
  base::ScopedObservation<ash::LoginState, ash::LoginState::Observer>
      login_state_observation_{this};
  base::WallClockTimer notification_timer_;
};

}  // namespace policy::restriction_schedule

#endif  // CHROMEOS_ASH_EXPERIENCES_POLICY_RESTRICTION_SCHEDULE_UPCOMING_LOGOUT_NOTIFICATION_CONTROLLER_H_
