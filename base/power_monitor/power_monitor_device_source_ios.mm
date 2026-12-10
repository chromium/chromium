// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/power_monitor/power_monitor_device_source.h"

#import <UIKit/UIKit.h>

#include <memory>

namespace base {

struct PowerMonitorDeviceSource::ObjCStorage {
  NSMutableArray<id>* notification_observers = [NSMutableArray array];
};

PowerMonitorDeviceSource::PowerMonitorDeviceSource()
    : objc_storage_(std::make_unique<ObjCStorage>()) {
  PlatformInit();
}

PowerMonitorDeviceSource::~PowerMonitorDeviceSource() {
  PlatformDestroy();
}

PowerStateObserver::BatteryPowerStatus
PowerMonitorDeviceSource::GetBatteryPowerStatus() const {
#if TARGET_OS_SIMULATOR
  return PowerStateObserver::BatteryPowerStatus::kExternalPower;
#else
  UIDevice* currentDevice = [UIDevice currentDevice];
  BOOL isCurrentAppMonitoringBattery = currentDevice.isBatteryMonitoringEnabled;
  [UIDevice currentDevice].batteryMonitoringEnabled = YES;
  UIDeviceBatteryState batteryState = [UIDevice currentDevice].batteryState;
  currentDevice.batteryMonitoringEnabled = isCurrentAppMonitoringBattery;
  DCHECK(batteryState != UIDeviceBatteryStateUnknown);
  return batteryState == UIDeviceBatteryStateUnplugged
             ? PowerStateObserver::BatteryPowerStatus::kBatteryPower
             : PowerStateObserver::BatteryPowerStatus::kExternalPower;
#endif
}

void PowerMonitorDeviceSource::PlatformInit() {
  NSNotificationCenter* nc = NSNotificationCenter.defaultCenter;
  id foreground =
      [nc addObserverForName:UIApplicationWillEnterForegroundNotification
                      object:nil
                       queue:nil
                  usingBlock:^(NSNotification* notification) {
                    ProcessPowerEvent(RESUME_EVENT);
                  }];
  id background =
      [nc addObserverForName:UIApplicationDidEnterBackgroundNotification
                      object:nil
                       queue:nil
                  usingBlock:^(NSNotification* notification) {
                    ProcessPowerEvent(SUSPEND_EVENT);
                  }];
  [objc_storage_->notification_observers addObject:foreground];
  [objc_storage_->notification_observers addObject:background];
}

void PowerMonitorDeviceSource::PlatformDestroy() {
  NSNotificationCenter* nc = NSNotificationCenter.defaultCenter;
  for (id observer in objc_storage_->notification_observers) {
    [nc removeObserver:observer];
  }
  [objc_storage_->notification_observers removeAllObjects];
}

}  // namespace base
