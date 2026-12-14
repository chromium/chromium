// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/app_store_rating/coordinator/app_store_rating_display_handler.h"

#import "base/check.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/promos_manager/model/promo_config.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/public/commands/promos_manager_commands.h"

@implementation AppStoreRatingDisplayHandler {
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
  if (GetApplicationContext()->GetLocalState()->GetBoolean(
          prefs::kAppStoreRatingPolicyEnabled)) {
    [_promosManagerHandler showAppStoreReviewPrompt];
  }
}

#pragma mark - PromoProtocol

- (PromoConfig)config {
  return PromoConfig(promos_manager::Promo::AppStoreRating,
                     feature_engagement::kIPHiOSPromoAppStoreFeature);
}

@end
