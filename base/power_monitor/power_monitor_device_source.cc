// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/power_monitor/power_monitor_device_source.h"

#include "build/build_config.h"

namespace base {

// Because iOS-not-tvOS uses the pimpl pattern to hold Objective-C members, on
// that platform, the ctor/dtor must live in a .mm file.
#if !(BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_IOS_TVOS))

PowerMonitorDeviceSource::PowerMonitorDeviceSource() {
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  PlatformInit();
#endif
}

PowerMonitorDeviceSource::~PowerMonitorDeviceSource() {
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  PlatformDestroy();
#endif
}

#endif  // !(BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_IOS_TVOS))

}  // namespace base
