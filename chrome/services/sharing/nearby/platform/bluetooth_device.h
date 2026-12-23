// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_SERVICES_SHARING_NEARBY_PLATFORM_BLUETOOTH_DEVICE_H_
#define CHROME_SERVICES_SHARING_NEARBY_PLATFORM_BLUETOOTH_DEVICE_H_

#include <optional>
#include <string>

#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "device/bluetooth/public/mojom/adapter.mojom.h"
#include "third_party/nearby/src/internal/platform/implementation/bluetooth_classic.h"

namespace nearby::chrome {

// Concrete BluetoothDevice implementation.
//
// Thread-safe: BluetoothClassicMedium updates instances on the AdapterObserver
// sequence while Nearby Connections callers (e.g., BwuManager and
// BluetoothSocket) read them from other threads.
class BluetoothDevice : public api::BluetoothDevice {
 public:
  BluetoothDevice(
      bluetooth::mojom::DeviceInfoPtr device_info,
      std::optional<base::TimeTicks> last_discovered_time = std::nullopt);
  ~BluetoothDevice() override;

  BluetoothDevice(const BluetoothDevice&) = delete;
  BluetoothDevice& operator=(const BluetoothDevice&) = delete;

  // api::BluetoothDevice:
  std::string GetName() const override;
  std::string GetMacAddress() const override;

  std::optional<base::TimeTicks> GetLastDiscoveredTime() const;

  void ClearLastDiscoveredTime();

  void UpdateDevice(bluetooth::mojom::DeviceInfoPtr device_info,
                    std::optional<base::TimeTicks> last_discovered_time);

 private:
  // Immutable for the lifetime of this device (enforced in UpdateDevice()).
  const std::string address_;

  mutable base::Lock lock_;

  std::string name_for_display_ GUARDED_BY(lock_);

  // Time when last the Bluetooth device was added/changed by the adapter.
  // Used by BluetoothClassicMedium to remove stale devices during discovery.
  std::optional<base::TimeTicks> last_discovered_time_ GUARDED_BY(lock_);
};

}  // namespace nearby::chrome

#endif  // CHROME_SERVICES_SHARING_NEARBY_PLATFORM_BLUETOOTH_DEVICE_H_
