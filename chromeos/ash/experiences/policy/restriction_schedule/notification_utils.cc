// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/experiences/policy/restriction_schedule/notification_utils.h"

#include <memory>
#include <string>
#include <string_view>

#include "ash/constants/notifier_catalogs.h"
#include "ash/public/cpp/notification_utils.h"
#include "components/vector_icons/vector_icons.h"
#include "ui/base/ui_base_features.h"
#include "ui/message_center/public/cpp/notification.h"
#include "ui/message_center/public/cpp/notification_types.h"
#include "ui/message_center/public/cpp/notifier_id.h"

namespace policy::restriction_schedule {

namespace {

constexpr char kDeviceRestrictionScheduleNotifierId[] =
    "device_restriction_schedule";

}  // namespace

std::unique_ptr<message_center::Notification> CreateNotification(
    std::string_view notification_id,
    const std::u16string& title,
    const std::u16string& body,
    ash::NotificationCatalogName catalog_name) {
  message_center::RichNotificationData data;
  data.never_timeout = true;
  data.fullscreen_visibility = message_center::FullscreenVisibility::OVER_USER;
  data.priority = message_center::NotificationPriority::SYSTEM_PRIORITY;

  return ash::CreateSystemNotificationPtr(
      message_center::NOTIFICATION_TYPE_SIMPLE, std::string(notification_id),
      title, body, /*display_source=*/std::u16string(),
      message_center::NotifierId(message_center::NotifierType::SYSTEM_COMPONENT,
                                 kDeviceRestrictionScheduleNotifierId,
                                 catalog_name),
      data, /*delegate=*/nullptr,
      features::IsRoundedIconsEnabled() ? vector_icons::kDomainIcon
                                        : vector_icons::kBusinessOldIcon,
      message_center::SystemNotificationWarningLevel::WARNING);
}

}  // namespace policy::restriction_schedule
