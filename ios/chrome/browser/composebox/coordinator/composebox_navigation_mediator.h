// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_COMPOSEBOX_COORDINATOR_COMPOSEBOX_NAVIGATION_MEDIATOR_H_
#define IOS_CHROME_BROWSER_COMPOSEBOX_COORDINATOR_COMPOSEBOX_NAVIGATION_MEDIATOR_H_

#import <Foundation/Foundation.h>

#import "ios/chrome/browser/composebox/coordinator/composebox_url_loader.h"

@protocol BrowserCoordinatorCommands;
class UrlLoadingBrowserAgent;

// A mediator for the composebox's navigation.
@interface ComposeboxNavigationMediator : NSObject <ComposeboxURLLoader>

// Initializes the mediator and captures the active page as the target for
// `javascript:` URLs accepted while the composebox is open.
- (instancetype)initWithUrlLoadingBrowserAgent:
                    (UrlLoadingBrowserAgent*)urlLoadingBrowserAgent
                     browserCoordinatorHandler:(id<BrowserCoordinatorCommands>)
                                                   browserCoordinatorHandler
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

// Disconnects the mediator.
- (void)disconnect;

@end

#endif  // IOS_CHROME_BROWSER_COMPOSEBOX_COORDINATOR_COMPOSEBOX_NAVIGATION_MEDIATOR_H_
