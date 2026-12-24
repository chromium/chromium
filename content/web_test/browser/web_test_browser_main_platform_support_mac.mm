// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/web_test/browser/web_test_browser_main_platform_support.h"

#import <Foundation/Foundation.h>

#include "build/build_config.h"
#include "content/browser/sandbox_parameters_mac.h"
#include "content/public/browser/popup_menu.h"
#include "net/test/test_data_directory.h"

namespace content {

namespace {

void SetDefaultsToWebTestValues() {
  // So we can match the Blink web tests, we want to force a bunch of
  // preferences that control appearance to match.
  // (We want to do this as early as possible in application startup so
  // the settings are in before any higher layers could cache values.)
  //
  // Write to the in-process `NSArgumentDomain` volatile domain rather than the
  // persistent standard defaults domain so parallel web test processes do not
  // race via `cfprefsd` and settings are not persisted on disk.
  NSUserDefaults* defaults = NSUserDefaults.standardUserDefaults;
  NSDictionary<NSString*, id>* current =
      [defaults volatileDomainForName:NSArgumentDomain];
  NSMutableDictionary<NSString*, id>* domain = [(current ?: @{}) mutableCopy];

  // Do not set text-rendering prefs (AppleFontSmoothing,
  // AppleAntiAliasingThreshold) here: Skia picks the right settings for this
  // in web test mode, see FontSkia.cpp in WebKit and
  // SkFontHost_mac_coretext.cpp in skia.
  const NSInteger kBlueTintedAppearance = 1;
  [domain addEntriesFromDictionary:@{
    @"AppleAquaColorVariant" : @(kBlueTintedAppearance),
    @"AppleHighlightColor" : @"0.709800 0.835300 1.000000",
    @"AppleOtherHighlightColor" : @"0.500000 0.500000 0.500000",
    @"AppleLanguages" : @[ @"en" ],
    @"NSScrollAnimationEnabled" : @NO,

    // Disable AppNap since web tests do not always meet the requirements to
    // avoid "napping" which will cause test timeouts. http://crbug.com/811525.
    @"NSAppSleepDisabled" : @YES,
  }];
  [defaults setVolatileDomain:domain forName:NSArgumentDomain];
}

}  // namespace

void WebTestBrowserPlatformInitialize() {
  SetDefaultsToWebTestValues();

  DontShowPopupMenus();

#if BUILDFLAG(IS_MAC)
  // Expand the network service sandbox to allow reading the test TLS
  // certificates.
  SetNetworkTestCertsDirectoryForTesting(net::GetTestCertsDirectory());
#endif
}

}  // namespace content
