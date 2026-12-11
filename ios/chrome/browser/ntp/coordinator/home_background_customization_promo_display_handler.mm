// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/ntp/coordinator/home_background_customization_promo_display_handler.h"

#import "base/check.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/promos_manager/model/promo_config.h"
#import "ios/chrome/browser/promos_manager/model/promo_display_context.h"
#import "ios/chrome/browser/shared/public/commands/new_tab_page_commands.h"

@implementation HomeBackgroundCustomizationPromoDisplayHandler {
  // Handler used to show the promo.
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
  return PromoConfig(
      promos_manager::Promo::HomeBackgroundCustomization,
      feature_engagement::kIPHiOSPromoBackgroundCustomizationFeature,
      PromoDisplayTime::kFreshNtp);
}

@end
