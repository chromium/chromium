// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/home_customization/coordinator/home_customization_ephemeral_theme_promo_display_handler.h"

#import "base/check.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/promos_manager/model/promo_config.h"
#import "ios/chrome/browser/promos_manager/model/promo_display_context.h"
#import "ios/chrome/browser/shared/public/commands/new_tab_page_commands.h"

@implementation HomeCustomizationEphemeralThemePromoDisplayHandler {
  // Handler for ephemeral theme promo commands.
  __weak id<NewTabPageCommands> _newTabPageHandler;
}

- (instancetype)initWithNewTabPageHandler:
    (id<NewTabPageCommands>)newTabPageHandler {
  self = [super init];
  if (self) {
    CHECK(newTabPageHandler);
    _newTabPageHandler = newTabPageHandler;
  }
  return self;
}

#pragma mark - StandardPromoDisplayHandler

- (void)handleDisplay {
  // The command dispatcher outlives `PromosManagerCoordinator`, which clears
  // its display handlers in `-stop`.
  CHECK(_newTabPageHandler);
  [_newTabPageHandler showHomeBackgroundCustomizationPromo];
}

#pragma mark - PromoProtocol

- (PromoConfig)config {
  return PromoConfig(promos_manager::Promo::EphemeralTheme,
                     feature_engagement::kIPHiOSPromoEphemeralThemeFeature,
                     PromoDisplayTime::kFreshNtp);
}

@end
