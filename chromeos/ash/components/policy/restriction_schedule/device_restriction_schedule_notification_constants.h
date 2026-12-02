// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROMEOS_ASH_COMPONENTS_POLICY_RESTRICTION_SCHEDULE_DEVICE_RESTRICTION_SCHEDULE_NOTIFICATION_CONSTANTS_H_
#define CHROMEOS_ASH_COMPONENTS_POLICY_RESTRICTION_SCHEDULE_DEVICE_RESTRICTION_SCHEDULE_NOTIFICATION_CONSTANTS_H_

namespace policy {

// ID of the upcoming logout notification.
inline constexpr char kDeviceRestrictionScheduleUpcomingLogoutNotificationId[] =
    "policy.device_restriction_schedule.upcoming_logout";

// ID of the post-logout notification.
inline constexpr char kDeviceRestrictionSchedulePostLogoutNotificationId[] =
    "policy.device_restriction_schedule.post_logout";

}  // namespace policy

#endif  // CHROMEOS_ASH_COMPONENTS_POLICY_RESTRICTION_SCHEDULE_DEVICE_RESTRICTION_SCHEDULE_NOTIFICATION_CONSTANTS_H_
