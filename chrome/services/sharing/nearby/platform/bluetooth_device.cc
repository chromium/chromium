// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/services/sharing/nearby/platform/bluetooth_device.h"

#include <utility>

#include "base/check_op.h"

namespace nearby::chrome {

BluetoothDevice::BluetoothDevice(
    bluetooth::mojom::DeviceInfoPtr device_info,
    std::optional<base::TimeTicks> last_discovered_time)
    : address_(std::move(device_info->address)),
      name_for_display_(std::move(device_info->name_for_display)),
      last_discovered_time_(last_discovered_time) {}

BluetoothDevice::~BluetoothDevice() = default;

std::string BluetoothDevice::GetName() const {
  base::AutoLock lock(lock_);
  return name_for_display_;
}

std::string BluetoothDevice::GetMacAddress() const {
  return address_;
}

std::optional<base::TimeTicks> BluetoothDevice::GetLastDiscoveredTime() const {
  base::AutoLock lock(lock_);
  return last_discovered_time_;
}

void BluetoothDevice::ClearLastDiscoveredTime() {
  base::AutoLock lock(lock_);
  last_discovered_time_.reset();
}

void BluetoothDevice::UpdateDevice(
    bluetooth::mojom::DeviceInfoPtr device_info,
    std::optional<base::TimeTicks> last_discovered_time) {
  DCHECK_EQ(address_, device_info->address);
  base::AutoLock lock(lock_);
  name_for_display_ = std::move(device_info->name_for_display);
  last_discovered_time_ = last_discovered_time;
}

}  // namespace nearby::chrome
