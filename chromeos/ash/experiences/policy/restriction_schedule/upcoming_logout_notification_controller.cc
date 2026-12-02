// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/experiences/policy/restriction_schedule/upcoming_logout_notification_controller.h"

#include <algorithm>
#include <optional>

#include "ash/constants/notifier_catalogs.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/i18n/time_formatting.h"
#include "base/location.h"
#include "chromeos/ash/components/policy/restriction_schedule/device_restriction_schedule_notification_constants.h"
#include "chromeos/ash/experiences/policy/restriction_schedule/notification_utils.h"
#include "chromeos/resources/grit/chromeos_strings.h"
#include "components/session_manager/core/session_manager.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/message_center/message_center.h"

namespace policy::restriction_schedule {

namespace {

// Display a notification about approaching session end this long in advance.
constexpr base::TimeDelta kNotificationLeadTime = base::Minutes(30);

}  // namespace

UpcomingLogoutNotificationController::UpcomingLogoutNotificationController(
    session_manager::SessionManager* session_manager,
    message_center::MessageCenter* message_center,
    DeviceRestrictionScheduleController* device_restriction_schedule_controller)
    : message_center_(CHECK_DEREF(message_center)) {
  CHECK(session_manager);
  CHECK(session_manager->sessions().empty());
  session_manager_observation_.Observe(session_manager);
  CHECK(device_restriction_schedule_controller);
  device_restriction_schedule_controller_observation_.Observe(
      device_restriction_schedule_controller);
}

UpcomingLogoutNotificationController::~UpcomingLogoutNotificationController() =
    default;

void UpcomingLogoutNotificationController::OnSessionCreated(
    const AccountId& /*account_id*/) {
  const auto& sessions =
      CHECK_DEREF(session_manager_observation_.GetSource()).sessions();
  CHECK(!sessions.empty());
  // Only react to the primary user session. Secondary user sign-in or
  // multi-profile crash recovery must not restart `notification_timer_` or
  // re-show a dismissed upcoming-logout notification.
  if (sessions.size() > 1) {
    return;
  }
  Update();
}

void UpcomingLogoutNotificationController::OnRestrictionScheduleStateChanged(
    bool /*enabled*/) {
  Update();
}

void UpcomingLogoutNotificationController::Update() {
  notification_timer_.Stop();

  const DeviceRestrictionScheduleController& controller = CHECK_DEREF(
      device_restriction_schedule_controller_observation_.GetSource());
  std::optional<base::Time> next_restriction_start_time =
      controller.NextRestrictionScheduleStartTime();
  if (!next_restriction_start_time.has_value()) {
    return;
  }
  StartNotificationTimer(*next_restriction_start_time);
}

void UpcomingLogoutNotificationController::StartNotificationTimer(
    base::Time logout_time) {
  // Clamp past times to current time.
  const base::Time notification_time =
      std::max(logout_time - kNotificationLeadTime, base::Time::Now());

  // `this` outlives `notification_timer_`.
  notification_timer_.Start(
      FROM_HERE, notification_time,
      base::BindOnce(&UpcomingLogoutNotificationController::
                         MaybeShowUpcomingLogoutNotification,
                     base::Unretained(this), logout_time));
}

void UpcomingLogoutNotificationController::MaybeShowUpcomingLogoutNotification(
    base::Time logout_time) {
  const bool is_user_logged_in =
      !CHECK_DEREF(session_manager_observation_.GetSource()).sessions().empty();
  if (!is_user_logged_in) {
    return;
  }

  message_center_->AddNotification(CreateNotification(
      kDeviceRestrictionScheduleUpcomingLogoutNotificationId,
      l10n_util::GetStringFUTF16(
          IDS_DEVICE_RESTRICTION_SCHEDULE_UPCOMING_LOGOUT_NOTIFICATION_TITLE,
          base::TimeFormatTimeOfDay(logout_time)),
      l10n_util::GetStringUTF16(
          IDS_DEVICE_RESTRICTION_SCHEDULE_UPCOMING_LOGOUT_NOTIFICATION_BODY),
      ash::NotificationCatalogName::kDeviceRestrictionScheduleUpcomingLogout));
}

}  // namespace policy::restriction_schedule
