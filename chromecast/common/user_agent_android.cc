// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
#include "chromecast/common/user_agent.h"

#include <optional>
#include <string>

#include "base/android/device_info.h"
#include "components/embedder_support/user_agent_utils.h"

namespace chromecast {

std::string GetDeviceUserAgentSuffix() {
  if (base::android::device_info::is_tv()) {
    return "DeviceType/AndroidTV";
  } else {
    return "DeviceType/Android";
  }
}

std::string GetChromiumUserAgent() {
  std::optional<std::string> custom_ua =
      embedder_support::GetUserAgentFromCommandLine();
  if (custom_ua.has_value()) {
    return custom_ua.value();
  }

  // Build the non-mobile reduced Chromium User-Agent directly without checking
  // kUseMobileUserAgent. On Android TV (1920x1080 at 320 dpi = 960x540 dp),
  // BrowserStartupControllerImpl / DeviceUtilsImpl classifies the 540dp
  // smallest screen width as sub-600dp and appends --use-mobile-user-agent,
  // which would cause embedder_support::GetUserAgent() to inject "Mobile" into
  // the Cast receiver User-Agent string.
  return embedder_support::BuildUnifiedPlatformUserAgentFromProduct(
      embedder_support::GetProductAndVersion());
}

}  // namespace chromecast
