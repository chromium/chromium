// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_DEVICE_TIME_ZONE_MONITOR_TIME_ZONE_MONITOR_ANDROID_H_
#define SERVICES_DEVICE_TIME_ZONE_MONITOR_TIME_ZONE_MONITOR_ANDROID_H_

#include <jni.h>

#include <string>

#include "services/device/time_zone_monitor/time_zone_monitor.h"
#include "services/device/time_zone_monitor/time_zone_monitor_jni_headers/TimeZoneMonitor_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace device {

class TimeZoneMonitorAndroid : public TimeZoneMonitor {
 public:
  TimeZoneMonitorAndroid();

  TimeZoneMonitorAndroid(const TimeZoneMonitorAndroid&) = delete;
  TimeZoneMonitorAndroid& operator=(const TimeZoneMonitorAndroid&) = delete;

  ~TimeZoneMonitorAndroid() override;

  // Called by the Java implementation when the system time zone changes.
  void TimeZoneChangedFromJava(JNIEnv* env, const std::u16string& newTimeZone);

 private:
  // Java provider of system time zone change notifications.
  jni_zero::ScopedJavaGlobalRef<JTimeZoneMonitor> impl_;
};

}  // namespace device

#endif  // SERVICES_DEVICE_TIME_ZONE_MONITOR_TIME_ZONE_MONITOR_ANDROID_H_
