// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROMEOS_ASH_EXPERIENCES_POLICY_RESTRICTION_SCHEDULE_UPCOMING_LOGOUT_NOTIFICATION_CONTROLLER_H_
#define CHROMEOS_ASH_EXPERIENCES_POLICY_RESTRICTION_SCHEDULE_UPCOMING_LOGOUT_NOTIFICATION_CONTROLLER_H_

#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/timer/wall_clock_timer.h"
#include "chromeos/ash/components/policy/restriction_schedule/device_restriction_schedule_controller.h"
#include "components/session_manager/core/session_manager_observer.h"

class AccountId;

namespace message_center {
class MessageCenter;
}  // namespace message_center

namespace session_manager {
class SessionManager;
}  // namespace session_manager

namespace policy::restriction_schedule {

// Shows upcoming-logout system notifications for the device restriction
// schedule policy.
class UpcomingLogoutNotificationController
    : public session_manager::SessionManagerObserver,
      public DeviceRestrictionScheduleController::Observer {
 public:
  // `session_manager`, `message_center`, and
  // `device_restriction_schedule_controller` must not be null and must outlive
  // `this`. Must be constructed before any user session is created in
  // `session_manager`.
  UpcomingLogoutNotificationController(
      session_manager::SessionManager* session_manager,
      message_center::MessageCenter* message_center,
      DeviceRestrictionScheduleController*
          device_restriction_schedule_controller);
  UpcomingLogoutNotificationController(
      const UpcomingLogoutNotificationController&) = delete;
  UpcomingLogoutNotificationController& operator=(
      const UpcomingLogoutNotificationController&) = delete;
  ~UpcomingLogoutNotificationController() override;

 private:
  // session_manager::SessionManagerObserver:
  void OnSessionCreated(const AccountId& account_id) override;

  // DeviceRestrictionScheduleController::Observer:
  void OnRestrictionScheduleStateChanged(bool enabled) override;

  void Update();
  void StartNotificationTimer(base::Time logout_time);
  void MaybeShowUpcomingLogoutNotification(base::Time logout_time);

  const raw_ref<message_center::MessageCenter> message_center_;
  base::ScopedObservation<session_manager::SessionManager,
                          session_manager::SessionManagerObserver>
      session_manager_observation_{this};
  base::ScopedObservation<DeviceRestrictionScheduleController,
                          DeviceRestrictionScheduleController::Observer>
      device_restriction_schedule_controller_observation_{this};
  base::WallClockTimer notification_timer_;
};

}  // namespace policy::restriction_schedule

#endif  // CHROMEOS_ASH_EXPERIENCES_POLICY_RESTRICTION_SCHEDULE_UPCOMING_LOGOUT_NOTIFICATION_CONTROLLER_H_
