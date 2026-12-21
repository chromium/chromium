// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/default_browser/promo/generic/coordinator/default_browser_generic_promo_mediator.h"

#import "base/check.h"
#import "base/memory/raw_ptr.h"
#import "ios/chrome/browser/default_browser/model/utils.h"
#import "ios/chrome/browser/ntp/model/set_up_list_item_type.h"
#import "ios/chrome/browser/ntp/model/set_up_list_prefs.h"
#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"

@implementation DefaultBrowserGenericPromoMediator {
  // Promos Manager used to report the dismissal of the promo.
  raw_ptr<PromosManager> _promosManager;
}

- (instancetype)initWithPromosManager:(PromosManager*)promosManager {
  self = [super init];
  if (self) {
    CHECK(promosManager);
    _promosManager = promosManager;
  }
  return self;
}

#pragma mark - Public

- (void)disconnect {
  if (_promosManager) {
    // `DefaultBrowser` and `DefaultBrowserOffCycle` both display this promo.
    // The dismissal is only reported if the matching promo is still the current
    // one, as a newer promo may have replaced it.
    std::optional<promos_manager::Promo> currentPromo =
        _promosManager->CurrentPromo();
    if (currentPromo == promos_manager::Promo::DefaultBrowser ||
        currentPromo == promos_manager::Promo::DefaultBrowserOffCycle) {
      _promosManager->PromoWasDismissed();
    }
    _promosManager = nullptr;
  }
}

- (void)didTapPrimaryActionButton:(BOOL)useDefaultAppsDestination {
  PrefService* localState = GetApplicationContext()->GetLocalState();
  if (localState) {
    // Mark the Set Up List Item as complete. This is a no-op if the item is
    // already complete.
    set_up_list_prefs::MarkItemComplete(localState,
                                        SetUpListItemType::kDefaultBrowser);
  }

  OpenIOSDefaultBrowserSettingsPage(useDefaultAppsDestination);
}

@end
