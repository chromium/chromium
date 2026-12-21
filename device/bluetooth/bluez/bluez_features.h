// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef DEVICE_BLUETOOTH_BLUEZ_BLUEZ_FEATURES_H_
#define DEVICE_BLUETOOTH_BLUEZ_BLUEZ_FEATURES_H_

#include "base/feature_list.h"
#include "device/bluetooth/bluetooth_export.h"

namespace bluez::features {

DEVICE_BLUETOOTH_EXPORT BASE_DECLARE_FEATURE(kLinkLayerPrivacy);

// Tears down BlueZ discovery sessions and advertisements on system suspend so
// bonded BLE devices can reconnect on resume.
DEVICE_BLUETOOTH_EXPORT BASE_DECLARE_FEATURE(kBluezStopActivityOnSystemSuspend);

}  // namespace bluez::features

#endif  // DEVICE_BLUETOOTH_BLUEZ_BLUEZ_FEATURES_H_
