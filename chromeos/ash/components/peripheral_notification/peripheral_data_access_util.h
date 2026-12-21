// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROMEOS_ASH_COMPONENTS_PERIPHERAL_NOTIFICATION_PERIPHERAL_DATA_ACCESS_UTIL_H_
#define CHROMEOS_ASH_COMPONENTS_PERIPHERAL_NOTIFICATION_PERIPHERAL_DATA_ACCESS_UTIL_H_

#include "base/component_export.h"

namespace user_manager {
class User;
}  // namespace user_manager

namespace ash {

// Returns whether `user` may write the device-global Local State pref
// `kLocalStateDevicePeripheralDataAccessEnabled`. The Local State pref is only
// authoritative on enterprise-enrolled devices (consumer devices use the
// owner-signed CrosSetting), and only the primary regular user may change it —
// rejecting Guest, Managed Guest, Kiosk, Child, and secondary users. Callers
// with a `Profile` must still reject off-the-record and non-user profiles
// before resolving `user`.
COMPONENT_EXPORT(CHROMEOS_ASH_COMPONENTS_PERIPHERAL_NOTIFICATION)
bool CanUserWriteDevicePeripheralDataAccessPref(const user_manager::User& user);

}  // namespace ash

#endif  // CHROMEOS_ASH_COMPONENTS_PERIPHERAL_NOTIFICATION_PERIPHERAL_DATA_ACCESS_UTIL_H_
