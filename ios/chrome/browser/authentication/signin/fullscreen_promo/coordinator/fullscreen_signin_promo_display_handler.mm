// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/authentication/signin/fullscreen_promo/coordinator/fullscreen_signin_promo_display_handler.h"

#import "base/check.h"
#import "base/metrics/histogram_functions.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_constants.h"
#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/promos_manager/model/promo_config.h"
#import "ios/chrome/browser/shared/public/commands/promos_manager_commands.h"

@implementation FullscreenSigninPromoDisplayHandler {
  // Handler for `PromosManagerCommands`.
  __weak id<PromosManagerCommands> _promosManagerHandler;
}

- (instancetype)initWithPromosManagerHandler:
    (id<PromosManagerCommands>)promosManagerHandler {
  self = [super init];
  if (self) {
    CHECK(promosManagerHandler);
    _promosManagerHandler = promosManagerHandler;
  }
  return self;
}

#pragma mark - StandardPromoDisplayHandler

- (void)handleDisplay {
  base::UmaHistogramEnumeration(
      "IOS.SignInpromo.Fullscreen.PromoEvents",
      SigninFullscreenPromoEvents::kPromoManagerTriggered);
  [_promosManagerHandler showFullscreenSigninPromo];
}

#pragma mark - PromoProtocol

- (PromoConfig)config {
  return PromoConfig(promos_manager::Promo::FullscreenSignin,
                     feature_engagement::kIPHiOSPromoSigninFullscreenFeature);
}

@end
