// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/whats_new/coordinator/promo/whats_new_promo_display_handler.h"

#import "base/check.h"
#import "base/metrics/user_metrics.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/promos_manager/model/promo_config.h"
#import "ios/chrome/browser/shared/public/commands/whats_new_commands.h"

@implementation WhatsNewPromoDisplayHandler {
  // Handler used to show What's New.
  __weak id<WhatsNewCommands> _whatsNewHandler;
}

- (instancetype)initWithWhatsNewHandler:(id<WhatsNewCommands>)whatsNewHandler {
  self = [super init];
  if (self) {
    CHECK(whatsNewHandler);
    _whatsNewHandler = whatsNewHandler;
  }
  return self;
}

#pragma mark - StandardPromoDisplayHandler

- (void)handleDisplay {
  // The command dispatcher outlives `PromosManagerCoordinator`, which clears
  // its display handlers in `-stop`.
  CHECK(_whatsNewHandler);
  base::RecordAction(base::UserMetricsAction("WhatsNew.Promo.Displayed"));
  [_whatsNewHandler showWhatsNewPromo];
}

#pragma mark - PromoProtocol

- (PromoConfig)config {
  return PromoConfig(promos_manager::Promo::WhatsNew,
                     feature_engagement::kIPHiOSPromoWhatsNewFeature);
}

@end
