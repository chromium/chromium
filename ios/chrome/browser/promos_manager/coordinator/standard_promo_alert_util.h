// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_PROMOS_MANAGER_COORDINATOR_STANDARD_PROMO_ALERT_UTIL_H_
#define IOS_CHROME_BROWSER_PROMOS_MANAGER_COORDINATOR_STANDARD_PROMO_ALERT_UTIL_H_

#import <UIKit/UIKit.h>

@protocol StandardPromoAlertProvider;

// Block invoked when an action of a standard promo alert is tapped.
typedef void (^PromoAlertActionBlock)(UIAlertAction* action);

// Returns the alert displaying the promo described by `provider`. Tapping the
// default action runs `default_action_block` and tapping the cancel action runs
// `cancel_action_block`; either can be `nil`. The actions of `provider` are not
// invoked here, so that each caller decides what a tap does.
UIAlertController* CreateStandardPromoAlert(
    id<StandardPromoAlertProvider> provider,
    PromoAlertActionBlock default_action_block,
    PromoAlertActionBlock cancel_action_block);

#endif  // IOS_CHROME_BROWSER_PROMOS_MANAGER_COORDINATOR_STANDARD_PROMO_ALERT_UTIL_H_
