// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/first_run/coordinator/deferred_first_run_promo_display_handler.h"

#import "base/check.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "ios/chrome/browser/promos_manager/model/promo_config.h"
#import "ios/chrome/browser/shared/public/commands/promos_manager_commands.h"

@implementation DeferredFirstRunPromoDisplayHandler {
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
  [_promosManagerHandler showDeferredFirstRunPromo];
}

#pragma mark - PromoProtocol

- (PromoConfig)config {
  return PromoConfig(promos_manager::Promo::DeferredFirstRun,
                     feature_engagement::kIPHiOSDeferredFirstRunFeature);
}

@end
