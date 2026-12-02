// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROMEOS_ASH_EXPERIENCES_POLICY_RESTRICTION_SCHEDULE_NOTIFICATION_UTILS_H_
#define CHROMEOS_ASH_EXPERIENCES_POLICY_RESTRICTION_SCHEDULE_NOTIFICATION_UTILS_H_

#include <memory>
#include <string>
#include <string_view>

#include "ash/constants/notifier_catalogs.h"

namespace message_center {
class Notification;
}  // namespace message_center

namespace policy::restriction_schedule {

// Builds a system warning notification for the device restriction schedule
// policy.
std::unique_ptr<message_center::Notification> CreateNotification(
    std::string_view notification_id,
    const std::u16string& title,
    const std::u16string& body,
    ash::NotificationCatalogName catalog_name);

}  // namespace policy::restriction_schedule

#endif  // CHROMEOS_ASH_EXPERIENCES_POLICY_RESTRICTION_SCHEDULE_NOTIFICATION_UTILS_H_
