// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTHENTICATION_SIGNIN_FULLSCREEN_PROMO_COORDINATOR_FULLSCREEN_SIGNIN_PROMO_DISPLAY_HANDLER_H_
#define IOS_CHROME_BROWSER_AUTHENTICATION_SIGNIN_FULLSCREEN_PROMO_COORDINATOR_FULLSCREEN_SIGNIN_PROMO_DISPLAY_HANDLER_H_

#import <Foundation/Foundation.h>

#import "ios/chrome/browser/promos_manager/coordinator/standard_promo_display_handler.h"

@protocol PromosManagerCommands;

// Handler for displaying the fullscreen sign-in promo.
@interface FullscreenSigninPromoDisplayHandler
    : NSObject <StandardPromoDisplayHandler>

// Initializes the handler with `promosManagerHandler`.
- (instancetype)initWithPromosManagerHandler:
    (id<PromosManagerCommands>)promosManagerHandler NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_BROWSER_AUTHENTICATION_SIGNIN_FULLSCREEN_PROMO_COORDINATOR_FULLSCREEN_SIGNIN_PROMO_DISPLAY_HANDLER_H_
