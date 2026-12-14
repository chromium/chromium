// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_DEFAULT_BROWSER_PROMO_MODEL_DEFAULT_BROWSER_OFF_CYCLE_PROMO_DISPLAY_HANDLER_H_
#define IOS_CHROME_BROWSER_DEFAULT_BROWSER_PROMO_MODEL_DEFAULT_BROWSER_OFF_CYCLE_PROMO_DISPLAY_HANDLER_H_

#import <Foundation/Foundation.h>

#import "ios/chrome/browser/promos_manager/coordinator/standard_promo_display_handler.h"

@protocol PromosManagerCommands;

// Handler for displaying Default Browser off-cycle Promos. This handler
// is called by the Promos Manager when the user becomes eligible for the
// off-cycle promo.
@interface DefaultBrowserOffCyclePromoDisplayHandler
    : NSObject <StandardPromoDisplayHandler>

// Initializes the handler with `promosManagerHandler`.
- (instancetype)initWithPromosManagerHandler:
    (id<PromosManagerCommands>)promosManagerHandler NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_BROWSER_DEFAULT_BROWSER_PROMO_MODEL_DEFAULT_BROWSER_OFF_CYCLE_PROMO_DISPLAY_HANDLER_H_
