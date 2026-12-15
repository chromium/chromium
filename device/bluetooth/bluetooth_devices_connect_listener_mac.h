// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef DEVICE_BLUETOOTH_BLUETOOTH_DEVICES_CONNECT_LISTENER_MAC_H_
#define DEVICE_BLUETOOTH_BLUETOOTH_DEVICES_CONNECT_LISTENER_MAC_H_

#import <Foundation/Foundation.h>

#include <string>

#include "device/bluetooth/bluetooth_export.h"

namespace device {

class DEVICE_BLUETOOTH_EXPORT BluetoothDevicesConnectListenerObserver {
 public:
  virtual void OnConnectNotification(const std::string& device_address) = 0;

 protected:
  virtual ~BluetoothDevicesConnectListenerObserver() = default;
};

}  // namespace device

// Process-lifetime receiver for IOBluetooth's potentially late background
// callbacks. Observers must be added and removed on the main thread, and
// removed before destruction. Notifications are posted to their registration
// sequence; removing an observer cancels its queued notifications.
DEVICE_BLUETOOTH_EXPORT
@interface BluetoothDevicesConnectListener : NSObject

+ (instancetype)sharedInstance;
- (instancetype)init NS_UNAVAILABLE;
- (void)addObserver:(device::BluetoothDevicesConnectListenerObserver*)observer;
- (void)removeObserver:
    (device::BluetoothDevicesConnectListenerObserver*)observer;

@end

#endif  // DEVICE_BLUETOOTH_BLUETOOTH_DEVICES_CONNECT_LISTENER_MAC_H_
