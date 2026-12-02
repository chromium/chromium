// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROMEOS_ASH_EXPERIENCES_POLICY_RESTRICTION_SCHEDULE_POST_LOGOUT_NOTIFICATION_CONTROLLER_H_
#define CHROMEOS_ASH_EXPERIENCES_POLICY_RESTRICTION_SCHEDULE_POST_LOGOUT_NOTIFICATION_CONTROLLER_H_

#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "chromeos/ash/components/policy/restriction_schedule/device_restriction_schedule_controller.h"
#include "components/session_manager/core/session_manager_observer.h"

class AccountId;
class PrefRegistrySimple;
class PrefService;

namespace message_center {
class MessageCenter;
}  // namespace message_center

namespace session_manager {
class SessionManager;
}  // namespace session_manager

namespace policy::restriction_schedule {

// Shows post-logout login-screen notifications for the device restriction
// schedule policy, and persists the pending notification flag in local state
// when a restriction schedule is active during a user session.
class PostLogoutNotificationController
    : public session_manager::SessionManagerObserver,
      public DeviceRestrictionScheduleController::Observer {
 public:
  // `local_state`, `session_manager`, `message_center`, and
  // `device_restriction_schedule_controller` must not be null and must outlive
  // `this`. Must be constructed before any user session is created in
  // `session_manager`.
  PostLogoutNotificationController(
      PrefService* local_state,
      session_manager::SessionManager* session_manager,
      message_center::MessageCenter* message_center,
      DeviceRestrictionScheduleController*
          device_restriction_schedule_controller);
  PostLogoutNotificationController(const PostLogoutNotificationController&) =
      delete;
  PostLogoutNotificationController& operator=(
      const PostLogoutNotificationController&) = delete;
  ~PostLogoutNotificationController() override;

  static void RegisterLocalStatePrefs(PrefRegistrySimple* registry);

 private:
  // session_manager::SessionManagerObserver:
  void OnSessionCreated(const AccountId& account_id) override;

  // DeviceRestrictionScheduleController::Observer:
  void OnRestrictionScheduleStateChanged(bool enabled) override;

  void MaybeShowPostLogoutNotification();
  void MaybeSchedulePostLogoutNotification();

  const raw_ref<PrefService> local_state_;
  const raw_ref<message_center::MessageCenter> message_center_;
  base::ScopedObservation<session_manager::SessionManager,
                          session_manager::SessionManagerObserver>
      session_manager_observation_{this};
  base::ScopedObservation<DeviceRestrictionScheduleController,
                          DeviceRestrictionScheduleController::Observer>
      device_restriction_schedule_controller_observation_{this};
};

}  // namespace policy::restriction_schedule

#endif  // CHROMEOS_ASH_EXPERIENCES_POLICY_RESTRICTION_SCHEDULE_POST_LOGOUT_NOTIFICATION_CONTROLLER_H_
