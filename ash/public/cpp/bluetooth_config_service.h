// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ASH_PUBLIC_CPP_BLUETOOTH_CONFIG_SERVICE_H_
#define ASH_PUBLIC_CPP_BLUETOOTH_CONFIG_SERVICE_H_

#include "ash/public/cpp/ash_public_export.h"
#include "chromeos/ash/services/bluetooth_config/public/cpp/modification_scope.h"
#include "chromeos/ash/services/bluetooth_config/public/mojom/cros_bluetooth_config.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"

namespace ash {

// Binds `pending_receiver` to `CrosBluetoothConfig`. Clients should use this
// function as the main entrypoint to the Mojo API. `modification_scope`
// restricts when mutating RPCs on `pending_receiver` are accepted.
//
// Internally, this function delegates to an implementation in the browser
// process. We declare this function in //ash to ensure that clients do not have
// any direct dependencies on the implementation.
ASH_PUBLIC_EXPORT void GetBluetoothConfigService(
    mojo::PendingReceiver<bluetooth_config::mojom::CrosBluetoothConfig>
        pending_receiver,
    bluetooth_config::ModificationScope modification_scope =
        bluetooth_config::ModificationScope::kCanModify);

}  // namespace ash

#endif  // ASH_PUBLIC_CPP_BLUETOOTH_CONFIG_SERVICE_H_
