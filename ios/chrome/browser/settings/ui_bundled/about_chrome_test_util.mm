// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/ui_bundled/about_chrome_test_util.h"

#import <string>

#import "base/strings/sys_string_conversions.h"
#import "components/version_info/version_info.h"
#import "ios/chrome/common/channel_info.h"

NSString* ExpectedAboutChromeVersionString() {
  std::string version(version_info::GetVersionNumber());
  std::string modifier = GetChannelString();
  if (!modifier.empty()) {
    version = version + " " + modifier;
  }
  return base::SysUTF8ToNSString(version);
}
