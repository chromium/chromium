// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_WHATS_NEW_UI_WHATS_NEW_SCREENSHOT_VIEW_CONTROLLER_H_
#define IOS_CHROME_BROWSER_WHATS_NEW_UI_WHATS_NEW_SCREENSHOT_VIEW_CONTROLLER_H_

#import "ios/chrome/browser/shared/ui/animated_promo/animated_promo_with_bricks_view_controller.h"
#import "ios/chrome/browser/whats_new/ui/data_source/whats_new_item.h"

@protocol WhatsNewCommands;

// View controller for the screenshot view for What's New feature and chrome
// tip.
@interface WhatsNewScreenshotViewController
    : AnimatedPromoWithBricksViewController

// Initializes the view controller with `item` and `whatsNewHandler`.
- (instancetype)initWithWhatsNewItem:(WhatsNewItem*)item
                     whatsNewHandler:(id<WhatsNewCommands>)whatsNewHandler
    NS_DESIGNATED_INITIALIZER;

- (instancetype)initWithConfiguration:(AnimatedPromoConfiguration*)config
    NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_BROWSER_WHATS_NEW_UI_WHATS_NEW_SCREENSHOT_VIEW_CONTROLLER_H_
