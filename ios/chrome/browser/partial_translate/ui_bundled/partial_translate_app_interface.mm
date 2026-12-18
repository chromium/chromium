// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/partial_translate/ui_bundled/partial_translate_app_interface.h"

#import "ios/chrome/browser/partial_translate/ui_bundled/partial_translate_mediator.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/test/app/chrome_test_util.h"
#import "ios/chrome/test/app/tab_test_util.h"
#import "ios/testing/earl_grey/earl_grey_app.h"

@implementation PartialTranslateAppInterface

+ (BOOL)installedPartialTranslate {
  ProfileIOS* profile = chrome_test_util::GetOriginalProfile();
  bool incognito = chrome_test_util::IsIncognitoMode();
  if (incognito) {
    profile = chrome_test_util::GetCurrentIncognitoProfile();
  }
  PrefService* prefService = profile->GetPrefs();
  UIViewController* viewController =
      chrome_test_util::GetActiveViewController();

  PartialTranslateMediator* partialTranslateMediator =
      [[PartialTranslateMediator alloc]
          initWithBaseViewController:viewController
                         prefService:prefService
              fullscreenBrowserAgent:nullptr
                           incognito:incognito];
  BOOL shouldInstallPartialTranslate =
      [partialTranslateMediator shouldInstallPartialTranslate];
  [partialTranslateMediator shutdown];
  return shouldInstallPartialTranslate;
}

@end
