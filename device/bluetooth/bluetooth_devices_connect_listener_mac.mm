// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "device/bluetooth/bluetooth_devices_connect_listener_mac.h"

#import <Foundation/Foundation.h>
#import <IOBluetooth/objc/IOBluetoothDevice.h>

#include "base/check.h"
#include "base/location.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/no_destructor.h"
#include "base/observer_list_threadsafe.h"
#include "base/strings/sys_string_conversions.h"
#include "components/device_event_log/device_event_log.h"

namespace {

using Observer = device::BluetoothDevicesConnectListenerObserver;
using ObserverList = base::ObserverListThreadSafe<
    Observer,
    base::RemoveObserverPolicy::kAddingSequenceOnly>;

}  // namespace

@interface BluetoothDevicesConnectListener () {
  // Initialized once and never changed: background callbacks only access this
  // thread-safe list, not the registration token or adapter state.
  scoped_refptr<ObserverList> _observers;
  IOBluetoothUserNotification* _connectNotification;
}

- (instancetype)initPrivate NS_DESIGNATED_INITIALIZER;
- (void)deviceConnected:(IOBluetoothUserNotification*)notification
                 device:(IOBluetoothDevice*)device;

@end

@implementation BluetoothDevicesConnectListener

+ (instancetype)sharedInstance {
  DCHECK([NSThread isMainThread]);
  static base::NoDestructor<BluetoothDevicesConnectListener*> listener(
      [[BluetoothDevicesConnectListener alloc] initPrivate]);
  return *listener;
}

- (instancetype)initPrivate {
  if ((self = [super init])) {
    _observers = base::MakeRefCounted<ObserverList>(
        base::ObserverListPolicy::EXISTING_ONLY);
  }
  return self;
}

- (void)addObserver:(Observer*)observer {
  DCHECK([NSThread isMainThread]);
  _observers->AddObserver(observer);
  if (!_connectNotification) {
    _connectNotification = [IOBluetoothDevice
        registerForConnectNotifications:self
                               selector:@selector(deviceConnected:device:)];
    if (!_connectNotification) {
      BLUETOOTH_LOG(ERROR) << "Failed to register for connect notification!";
    }
  }
}

- (void)removeObserver:(Observer*)observer {
  DCHECK([NSThread isMainThread]);
  if (_observers->RemoveObserver(observer) ==
      ObserverList::RemoveObserverResult::kWasOrBecameEmpty) {
    [_connectNotification unregister];
    _connectNotification = nil;
  }
}

- (void)deviceConnected:(IOBluetoothUserNotification*)notification
                 device:(IOBluetoothDevice*)device {
  // Do not send an IOBluetoothDevice across threads. The receiving adapter
  // resolves the address on its own sequence.
  _observers->Notify(FROM_HERE, &Observer::OnConnectNotification,
                     base::SysNSStringToUTF8([device addressString]));
}

@end
