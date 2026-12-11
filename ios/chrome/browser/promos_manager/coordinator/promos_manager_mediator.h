// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_PROMOS_MANAGER_COORDINATOR_PROMOS_MANAGER_MEDIATOR_H_
#define IOS_CHROME_BROWSER_PROMOS_MANAGER_COORDINATOR_PROMOS_MANAGER_MEDIATOR_H_

#import <Foundation/Foundation.h>

#import <map>
#import <optional>

#import "base/containers/small_map.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager.h"

class WebStateList;

// Data used and cached to know what promo to show.
struct PromoDisplayData {
  promos_manager::Promo promo;
  bool was_forced;
};

// A mediator that (1) communicates with the PromosManager to find the next
// promo (promos_manager::Promo), if any, to display, and (2) records the
// display impression of said promo.
@interface PromosManagerMediator : NSObject

// Whether a promo is currently displayed, in any window of the profile.
@property(nonatomic, readonly, getter=isPromoDisplayed) BOOL promoDisplayed;

// Designated initializer.
- (instancetype)initWithPromosManager:(PromosManager*)promosManager
                         promoConfigs:(PromoConfigsSet)promoConfigs
                         webStateList:(WebStateList*)webStateList
    NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

// Deregisters `promo` (stopping `promo` from being displayed).
- (void)deregisterPromo:(promos_manager::Promo)promo;

// Deregisters `promo` after display.
- (void)deregisterAfterDisplay:(promos_manager::Promo)promo;

// Queries the PromosManager for the next promo (promos_manager::Promo) to
// display, if any. Non-forced promos are recorded on the PromosManager as
// displayed.
- (std::optional<PromoDisplayData>)nextPromoForDisplay;

// Records that the promo in `promoData` is about to be displayed. Only forced
// promos are recorded on the PromosManager here, as non-forced promos are
// already recorded when `-nextPromoForDisplay` returns them.
- (void)promoWillBeDisplayed:(PromoDisplayData)promoData;

// Reports to the PromosManager that the currently displayed promo, if any, was
// dismissed.
- (void)promoWasDismissed;

// Disconnects the mediator.
- (void)disconnect;

@end

#endif  // IOS_CHROME_BROWSER_PROMOS_MANAGER_COORDINATOR_PROMOS_MANAGER_MEDIATOR_H_
