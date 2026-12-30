// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROMEOS_ASH_SERVICES_BLUETOOTH_CONFIG_PUBLIC_CPP_MODIFICATION_SCOPE_H_
#define CHROMEOS_ASH_SERVICES_BLUETOOTH_CONFIG_PUBLIC_CPP_MODIFICATION_SCOPE_H_

namespace ash::bluetooth_config {

// Controls when a bound `CrosBluetoothConfig` receiver may invoke mutating
// RPCs. `kPreSessionOnly` allows mutations only before any user session is
// created, and `kCanModify` allows mutations whenever the active session may
// modify Bluetooth.
enum class ModificationScope {
  kReadOnly,
  kPreSessionOnly,
  kCanModify,
};

}  // namespace ash::bluetooth_config

#endif  // CHROMEOS_ASH_SERVICES_BLUETOOTH_CONFIG_PUBLIC_CPP_MODIFICATION_SCOPE_H_
