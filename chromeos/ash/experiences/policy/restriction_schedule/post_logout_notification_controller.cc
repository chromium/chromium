// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/experiences/policy/restriction_schedule/post_logout_notification_controller.h"

#include "ash/constants/notifier_catalogs.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/strings/utf_string_conversions.h"
#include "chromeos/ash/components/install_attributes/install_attributes.h"
#include "chromeos/ash/components/policy/restriction_schedule/device_restriction_schedule_notification_constants.h"
#include "chromeos/ash/experiences/policy/restriction_schedule/notification_utils.h"
#include "chromeos/constants/pref_names.h"
#include "chromeos/resources/grit/chromeos_strings.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/session_manager/core/session_manager.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/chromeos/devicetype_utils.h"
#include "ui/message_center/message_center.h"

namespace policy::restriction_schedule {

PostLogoutNotificationController::PostLogoutNotificationController(
    PrefService* local_state,
    session_manager::SessionManager* session_manager,
    message_center::MessageCenter* message_center,
    DeviceRestrictionScheduleController* device_restriction_schedule_controller)
    : local_state_(CHECK_DEREF(local_state)),
      message_center_(CHECK_DEREF(message_center)) {
  CHECK(session_manager);
  session_manager_observation_.Observe(session_manager);
  CHECK(device_restriction_schedule_controller);
  device_restriction_schedule_controller_observation_.Observe(
      device_restriction_schedule_controller);

  // Must run before `MaybeSchedulePostLogoutNotification()` so any pending
  // post-logout notification from a previous run is shown and cleared before
  // re-setting `kDeviceRestrictionScheduleShowPostLogoutNotification` if a
  // session already exists during an active restriction schedule.
  MaybeShowPostLogoutNotification();
  MaybeSchedulePostLogoutNotification();
}

PostLogoutNotificationController::~PostLogoutNotificationController() = default;

// static
void PostLogoutNotificationController::RegisterLocalStatePrefs(
    PrefRegistrySimple* registry) {
  registry->RegisterBooleanPref(
      chromeos::prefs::kDeviceRestrictionScheduleShowPostLogoutNotification,
      false);
}

void PostLogoutNotificationController::OnSessionCreated(
    const AccountId& /*account_id*/) {
  MaybeSchedulePostLogoutNotification();
}

void PostLogoutNotificationController::OnRestrictionScheduleStateChanged(
    bool /*enabled*/) {
  MaybeSchedulePostLogoutNotification();
}

void PostLogoutNotificationController::MaybeShowPostLogoutNotification() {
  if (!local_state_->GetBoolean(
          chromeos::prefs::
              kDeviceRestrictionScheduleShowPostLogoutNotification)) {
    return;
  }
  local_state_->SetBoolean(
      chromeos::prefs::kDeviceRestrictionScheduleShowPostLogoutNotification,
      false);

  message_center_->AddNotification(CreateNotification(
      kDeviceRestrictionSchedulePostLogoutNotificationId,
      l10n_util::GetStringUTF16(
          IDS_DEVICE_RESTRICTION_SCHEDULE_POST_LOGOUT_NOTIFICATION_TITLE),
      l10n_util::GetStringFUTF16(
          IDS_DEVICE_RESTRICTION_SCHEDULE_POST_LOGOUT_NOTIFICATION_BODY,
          base::UTF8ToUTF16(ash::InstallAttributes::Get()->GetDomain()),
          ui::GetChromeOSDeviceName()),
      ash::NotificationCatalogName::kDeviceRestrictionSchedulePostLogout));
}

void PostLogoutNotificationController::MaybeSchedulePostLogoutNotification() {
  if (!CHECK_DEREF(
           device_restriction_schedule_controller_observation_.GetSource())
           .RestrictionScheduleEnabled() ||
      CHECK_DEREF(session_manager_observation_.GetSource())
          .sessions()
          .empty()) {
    return;
  }
  local_state_->SetBoolean(
      chromeos::prefs::kDeviceRestrictionScheduleShowPostLogoutNotification,
      true);
}

}  // namespace policy::restriction_schedule
